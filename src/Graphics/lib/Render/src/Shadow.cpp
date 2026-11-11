#include "Render/Shadow.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>


namespace Shadow {
namespace {
using namespace Constants::Graphics;
constexpr double PI = std::numbers::pi;
constexpr uint16_t MIXED_GROUP = 0x100;  // a chunk's bodies are of several render groups
// A disc's casters are counted by star in one texel
static_assert(Lighting::LIGHTS_MAX == 4);

double length(Vec v) {
    return std::sqrt(v.dot(v));
}

// The cosine of the angle between a unit vector and another
double cosine(Vec unit, Vec other) {
    const double size = length(other);
    return size > 0.0 ? unit.dot(other) / size : 0.0;
}

// The bin of a ring that a point `from_centre` (from its host's centre) is in, by the square of
// its radius in the ring's plane; the first and last take what is beyond them, the first what
// isn't a number (the maximum's operands in this order: it gives its first unless the second is
// larger)
inline int32_t bin_of(Vec normal, double inner_sq, double bins_per_m2, Vec from_centre) {
    const double height = from_centre.dot(normal);
    const double bin =
            (from_centre.dot(from_centre) - height * height - inner_sq) * bins_per_m2;
    return static_cast<int32_t>(std::min(std::max(0.0, bin), RING_BINS - 1.0));
}

// Where among the MU_LEVELS the cosine of the angle between a line of sight along `to_eye` and a
// unit normal is: a level and how far towards the next; the first level for what isn't a number
// (the eye on a particle)
inline double mu_place(Vec to_eye, Vec normal) {
    const double height = to_eye.dot(normal);
    const double mu = std::sqrt(height * height / to_eye.dot(to_eye));
    return std::min(std::max(0.0, mu * (MU_LEVELS - 1)), MU_LEVELS - 1.0);
}

// A place's level, one that has a next
inline int32_t level_of(double place) {
    return std::min(static_cast<int32_t>(place), MU_LEVELS - 2);
}

// `values` times a table's entries, and times what is between each entry and the one a row of
// the table after it. The arrays are restrict parameters of functions of their own: the compiler
// vectorizes the lookups only if it knows that the table isn't written through `values` (and
// ignores restrict on local pointers).
[[gnu::noinline]] void scale_by_entries(double* __restrict values, const double* __restrict table,
        const int32_t* __restrict entries, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        values[i] *= table[entries[i]];
    }
}

[[gnu::noinline]] void scale_between_entries(double* __restrict values,
        const double* __restrict table, const int32_t* __restrict entries,
        const double* __restrict towards, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        const double low = table[entries[i]], high = table[entries[i] + RING_BINS];
        values[i] *= low + (high - low) * towards[i];
    }
}

// The unit eigenvector of the smallest eigenvalue of a symmetric matrix (xx, xy, xz, yy, yz, zz),
// by cyclic Jacobi rotations: the normal of the plane that points with those second moments lie
// nearest to
Vec smallest_axis(const std::array<double, 6>& moments) {
    double a[3][3] = {{moments[0], moments[1], moments[2]},
            {moments[1], moments[3], moments[4]},
            {moments[2], moments[4], moments[5]}};
    const double scale = std::max({std::abs(a[0][0]), std::abs(a[1][1]), std::abs(a[2][2])});
    if (!(scale > 0.0) || !std::isfinite(scale)) {
        return {0.0, 0.0, 1.0};
    }
    for (auto& row : a) {
        for (double& value : row) {
            value /= scale;
        }
    }
    double v[3][3] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    for (int sweep = 0; sweep < 32; sweep++) {
        if (a[0][1] * a[0][1] + a[0][2] * a[0][2] + a[1][2] * a[1][2] < 1e-40) {
            break;
        }
        for (const auto [p, q] : {std::pair(0, 1), std::pair(0, 2), std::pair(1, 2)}) {
            if (a[p][q] == 0.0) {
                continue;
            }
            const double theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
            const double t = (theta >= 0.0 ? 1.0 : -1.0)
                             / (std::abs(theta) + std::sqrt(theta * theta + 1.0));
            const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
            for (auto& row : a) {  // the columns p and q
                const double ap = row[p], aq = row[q];
                row[p] = c * ap - s * aq;
                row[q] = s * ap + c * aq;
            }
            for (int k = 0; k < 3; k++) {  // the rows p and q
                const double ap = a[p][k], aq = a[q][k];
                a[p][k] = c * ap - s * aq;
                a[q][k] = s * ap + c * aq;
            }
            for (auto& row : v) {
                const double vp = row[p], vq = row[q];
                row[p] = c * vp - s * vq;
                row[q] = s * vp + c * vq;
            }
        }
    }
    const int least = a[0][0] <= a[1][1] && a[0][0] <= a[2][2] ? 0 : a[1][1] <= a[2][2] ? 1 : 2;
    const Vec axis(v[0][least], v[1][least], v[2][least]);
    return axis / length(axis);
}
}  // namespace


double overlap(double a, double b, double d) {
    const double small = std::min(a, b), big = std::max(a, b);
    if (!(d < small + big)) {
        return 0.0;
    }
    if (d <= big - small) {
        return PI * small * small;
    }
    // The chord they share, from each centre: the small circle's segment by its half-angle's
    // cosine, the big one's by its sine, the chord's half over its radius, as a series where the
    // difference of the angle and its sine would cancel (the big circle a planet's limb across a
    // star's disc)
    const double c =
            std::clamp(((d - big) * (d + big) + small * small) / (2.0 * d * small), -1.0, 1.0);
    const double s = std::sqrt(1.0 - c * c);
    const double u = small * s / big, u_sq = u * u;
    const double segment =
            u < 0.3 ? u * u_sq
                              * (2.0 / 3.0
                                      + u_sq * (1.0 / 5.0 + u_sq * (3.0 / 28.0 + u_sq * (5.0 / 72.0))))
                    : std::asin(u) - u * std::sqrt(1.0 - u_sq);
    return small * small * (std::acos(c) - s * c) + big * big * segment;
}

double visible(Vec from_sphere, Vec axis, double distance_m, double star_radius_m,
        double radius_m) {
    const double depth = from_sphere.dot(axis);
    const double across = length(from_sphere - depth * axis);
    const double to_sphere_sq = from_sphere.dot(from_sphere);
    const double to_star = std::sqrt(across * across + (depth + distance_m) * (depth + distance_m));
    if (!(to_sphere_sq < to_star * to_star)) {  // the star is the nearer
        return 1.0;
    }
    if (to_sphere_sq <= radius_m * radius_m) {
        return 0.0;
    }
    // On the point's sky, the star's and the sphere's radii as sines, and how far the star's
    // centre is outside the sphere's limb: the sine of the angle between their centres less the
    // sphere's radius, from the triangle of the point and the two centres, and that angle's
    // cosine. Not as the difference of two angles: both may be a thousand times the star's
    // radius (a moon at the edge of its planet's shadow), and the shaders, which do the same,
    // have their arc sines and tangents to 1e-4 at best.
    const double root = std::sqrt(to_sphere_sq - radius_m * radius_m);
    const double along = to_sphere_sq + distance_m * depth, aside = distance_m * across;
    const double outside = (aside * root - along * radius_m) / (to_sphere_sq * to_star);
    const double star = std::min(star_radius_m / to_star, 1.0);
    if (!(along * root + aside * radius_m > 0.0) || !(outside < star) || !(star > 0.0)) {
        return 1.0;
    }
    const double sphere = radius_m / std::sqrt(to_sphere_sq);
    if (sphere >= star && !(outside > -star)) {  // all of it behind the sphere
        return 0.0;
    }
    return std::clamp(1.0 - overlap(star, sphere, sphere + outside) / (PI * star * star), 0.0,
            1.0);
}

double Cone::visible(Vec point) const {
    const Vec q = point - centre;
    const double depth = q.dot(axis);
    const double across_sq = q.dot(q) - depth * depth;
    const double outer = penumbra + depth * penumbra_slope;
    if (!casts() || !(depth > penumbra_from) || !(across_sq < outer * outer)) {
        return 1.0;
    }
    const double inner = std::max(umbra - depth * umbra_slope, 0.0);
    if (depth >= umbra_from && across_sq < inner * inner) {
        return 0.0;
    }
    return Shadow::visible(q, axis, distance_m, star_radius_m, radius_m);
}

Cone cone(const Lighting::Star& star, Vec centre, double radius_m) {
    Cone shadow{.centre = centre, .star_radius_m = star.radius_m, .radius_m = radius_m};
    const Vec offset = centre - star.position;
    const double distance = length(offset);
    if (!(distance > star.radius_m + radius_m) || !(radius_m > 0.0) || !std::isfinite(distance)) {
        return shadow;
    }
    shadow.axis = offset / distance;
    shadow.distance_m = distance;
    // The half-angles of the cones that touch both spheres from outside (the umbra's, towards the
    // smaller) and across (the penumbra's)
    const double umbra_sin = (star.radius_m - radius_m) / distance;
    const double penumbra_sin = (star.radius_m + radius_m) / distance;
    const double umbra_cos = std::sqrt(1.0 - umbra_sin * umbra_sin);
    const double penumbra_cos = std::sqrt(1.0 - penumbra_sin * penumbra_sin);
    shadow.umbra = radius_m / umbra_cos;
    shadow.umbra_slope = umbra_sin / umbra_cos;
    shadow.umbra_from = radius_m * umbra_sin;
    shadow.penumbra = radius_m / penumbra_cos;
    shadow.penumbra_slope = penumbra_sin / penumbra_cos;
    shadow.penumbra_from = -radius_m * penumbra_sin;
    return shadow;
}

void assign_hosts(const Vec* positions, const double* masses, std::span<const Caster> casters,
        std::span<const uint16_t> candidates, uint32_t first, uint32_t last, uint16_t* hosts) {
    for (uint32_t i = first; i < last; i++) {
        const Vec position = positions[i];
        const double mass = masses[i];
        double strongest = 0.0;  // (mass / distance^3)^2
        uint16_t host = NO_HOST;
        for (const uint16_t k : candidates) {
            const Caster& caster = casters[k];
            if (caster.index == i || !(caster.mass >= mass)) {
                continue;
            }
            const Vec offset = positions[caster.index] - position;
            const double d_sq = offset.dot(offset);
            const double pull = caster.mass * caster.mass / (d_sq * d_sq * d_sq);
            if (pull > strongest) {
                strongest = pull;
                host = caster.star ? NO_HOST : k;
            }
        }
        hosts[i] = host;
    }
}

double slab_share(double covered, double mu0, double mu, bool lit_side) {
    if (!(covered > 0.0)) {
        return 1.0;
    }
    const double tau = -std::log1p(-std::min(covered, static_cast<double>(RING_COVERED_MAX)));
    const double in = tau / mu0, out = tau / mu;
    if (lit_side) {
        return tau / covered * -std::expm1(-(in + out)) / (in + out);
    }
    // (e^-out - e^-in) / (in - out), which is e^-out where they are equal
    const double low = std::min(in, out), gap = std::abs(in - out);
    return tau / covered * std::exp(-low) * (gap > 0.0 ? -std::expm1(-gap) / gap : 1.0);
}

double Ring::covered_at(double radius_m) const {
    // In bins from the first's centre
    const double u = (radius_m - inner_m) * (radius_m + inner_m) * bins_per_m2() - 0.5;
    if (!(u > -1.0) || !(u < RING_BINS)) {
        return 0.0;
    }
    const double bin = std::floor(u);
    const auto k = static_cast<int>(bin);
    const double low = k < 0 ? 0.0 : covered[k];
    const double high = k + 1 >= static_cast<int>(RING_BINS) ? 0.0 : covered[k + 1];
    return low + (high - low) * (u - bin);
}

double Ring::passes(Vec from_centre, Vec direction, double reach_m) const {
    const double along = direction.dot(normal);
    const double height = from_centre.dot(normal);
    if (!(height * along < 0.0)) {  // away from the plane, or along it
        return 1.0;
    }
    const double way = -height / along;
    if (!(way < reach_m)) {
        return 1.0;
    }
    const double share = covered_at(length(from_centre + way * direction));
    return std::pow(1.0 - share, 1.0 / std::max(std::abs(along), RING_MU_MIN));
}

void Scene::Measure::add(Vec q) {
    count++;
    moments[0] += q.x * q.x;
    moments[1] += q.x * q.y;
    moments[2] += q.x * q.z;
    moments[3] += q.y * q.y;
    moments[4] += q.y * q.z;
    moments[5] += q.z * q.z;
    const double d_sq = q.dot(q);
    nearest_sq = count == 1 ? d_sq : std::min(nearest_sq, d_sq);
    farthest_sq = std::max(farthest_sq, d_sq);
    if (counting) {
        counts[bin_of(normal, inner_m * inner_m,
                RING_BINS / ((outer_m - inner_m) * (outer_m + inner_m)), q)]++;
    }
}

Scene::Scene(std::vector<Caster> casters, std::span<const uint8_t> groups,
        std::vector<double> cross_sections)
        : casters_(std::move(casters)),
          groups(groups),
          cross_sections(std::move(cross_sections)),
          hosts_(groups.size(), NO_HOST),
          chunks((groups.size() + Lighting::CHUNK - 1) / Lighting::CHUNK, {NO_HOST, 0}) {
    // A host is a 16-bit index
    if (casters_.size() > MIXED) {
        casters_.resize(MIXED);
    }
    ring_of_host.assign(casters_.size(), -1);
    this->cross_sections.resize(256, 0.0);
    // Hosts are found among the heaviest
    std::vector<uint16_t> order(casters_.size());
    std::iota(order.begin(), order.end(), uint16_t{0});
    std::stable_sort(order.begin(), order.end(), [this](uint16_t a, uint16_t b) {
        return casters_[a].mass > casters_[b].mass;
    });
    for (const uint16_t k : order) {
        if (candidates.size() < SHADOW_HOSTS_MAX && casters_[k].mass > 0.0) {
            candidates.push_back(k);
        }
    }
}

const std::vector<Caster>& Scene::casters() const {
    return casters_;
}

const std::vector<uint16_t>& Scene::hosts() const {
    return hosts_;
}

const std::vector<Ring>& Scene::rings() const {
    return rings_;
}

int Scene::caster_of(uint32_t body) const {
    const auto found = std::lower_bound(casters_.begin(), casters_.end(), body,
            [](const Caster& caster, uint32_t index) { return caster.index < index; });
    return found != casters_.end() && found->index == body
                   ? static_cast<int>(found - casters_.begin())
                   : -1;
}

void Scene::measure(const Vec* positions, const double* masses) {
    const auto n = static_cast<uint32_t>(hosts_.size());
    measures.clear();
    rings_.clear();
    tables.clear();
    cursor = 0;
    // The hosts and the rings' planes and spans, then their particles counted in those
    refresh_range(positions, masses, 0, n, true);
    finish_round();
    refresh_range(positions, masses, 0, n, false);
    finish_round();
}

bool Scene::refresh(const Vec* positions, const double* masses) {
    const auto n = static_cast<uint32_t>(hosts_.size());
    if (n == 0 || candidates.empty()) {
        return false;
    }
    const uint32_t last = std::min(n, cursor + SHADOW_REFRESH_BODIES);
    refresh_range(positions, masses, cursor, last, true);
    cursor = last;
    if (cursor < n) {
        return false;
    }
    cursor = 0;
    const bool had_rings = !rings_.empty();
    finish_round();
    return had_rings || !rings_.empty();
}

void Scene::refresh_range(const Vec* positions, const double* masses, uint32_t first,
        uint32_t last, bool search) {
    if (search) {
        assign_hosts(positions, masses, casters_, candidates, first, last, hosts_.data());
    }
    uint32_t key = std::numeric_limits<uint32_t>::max();
    Measure* measure = nullptr;
    for (uint32_t i = first; i < last; i++) {
        const uint16_t host = hosts_[i];
        // A ring particle: of a group whose bodies stand for a cross-section, around a host, and
        // no body with a radius of its own
        if (host == NO_HOST || !(cross_sections[groups[i]] > 0.0) || caster_of(i) >= 0) {
            continue;
        }
        const uint32_t its_key = static_cast<uint32_t>(host) << 8 | groups[i];
        if (its_key != key) {
            key = its_key;
            measure = &measures[key];
        }
        measure->add(positions[i] - positions[casters_[host].index]);
    }
    const auto n = static_cast<uint32_t>(hosts_.size());
    for (uint32_t c = first / Lighting::CHUNK; c * Lighting::CHUNK < last; c++) {
        const uint32_t begin = c * Lighting::CHUNK, end = std::min(n, begin + Lighting::CHUNK);
        Chunk chunk{hosts_[begin], groups[begin]};
        for (uint32_t i = begin + 1; i < end; i++) {
            if (hosts_[i] != chunk.host) {
                chunk.host = MIXED;
            }
            if (groups[i] != chunk.group) {
                chunk.group = MIXED_GROUP;
            }
        }
        chunks[c] = chunk;
    }
}

// The round's counts become the rings, and its moments the next round's planes and spans: of
// each host its largest group of particles, the RINGS_MAX largest of those
void Scene::finish_round() {
    std::unordered_map<uint16_t, uint32_t> largest;  // by host, its largest group's key
    for (const auto& [key, measure] : measures) {
        const auto host = static_cast<uint16_t>(key >> 8);
        const auto found = largest.find(host);
        if (measure.count >= RING_MEMBERS_MIN
                && (found == largest.end() || measure.count > measures.at(found->second).count
                        || (measure.count == measures.at(found->second).count
                                && key < found->second))) {
            largest[host] = key;
        }
    }
    std::vector<uint32_t> keys;
    for (const auto& [host, key] : largest) {
        keys.push_back(key);
    }
    std::sort(keys.begin(), keys.end(), [this](uint32_t a, uint32_t b) {
        const uint32_t count_a = measures.at(a).count, count_b = measures.at(b).count;
        return count_a != count_b ? count_a > count_b : a < b;
    });
    keys.resize(std::min<size_t>(keys.size(), RINGS_MAX));

    rings_.clear();
    tables.clear();
    std::fill(ring_of_host.begin(), ring_of_host.end(), int16_t{-1});
    std::unordered_map<uint32_t, Measure> next;
    for (const uint32_t key : keys) {
        const Measure& measure = measures.at(key);
        const auto host = static_cast<uint16_t>(key >> 8);
        const auto group = static_cast<uint8_t>(key & 0xff);
        if (measure.counting) {
            Ring ring{.host = host, .group = group, .normal = measure.normal,
                    .inner_m = measure.inner_m, .outer_m = measure.outer_m};
            const double bin_area = PI / ring.bins_per_m2();
            float most = 0.f;
            for (uint32_t b = 0; b < RING_BINS; b++) {
                ring.covered[b] = static_cast<float>(
                        std::min(measure.counts[b] * cross_sections[group] / bin_area,
                                static_cast<double>(RING_COVERED_MAX)));
                most = std::max(most, ring.covered[b]);
            }
            // A ring that covers next to nothing, as dust, casts no shadow worth its work
            if (most >= RING_COVERED_MIN) {
                ring_of_host[host] = static_cast<int16_t>(rings_.size());
                rings_.push_back(ring);
            }
        }
        Measure& following = next[key];
        following.inner_m = std::sqrt(measure.nearest_sq);
        following.outer_m = std::sqrt(measure.farthest_sq);
        following.normal = smallest_axis(measure.moments);
        following.counting = following.outer_m > following.inner_m
                             && std::isfinite(following.outer_m);
    }
    measures = std::move(next);
}

std::vector<float> Scene::ring_texels() const {
    std::vector<float> texels(4 * RING_BINS * std::max<size_t>(rings_.size(), 1), 0.f);
    for (size_t r = 0; r < rings_.size(); r++) {
        for (uint32_t b = 0; b < RING_BINS; b++) {
            texels[4 * (r * RING_BINS + b)] = rings_[r].covered[b];
        }
    }
    return texels;
}

Frame Scene::frame(const Vec* positions, std::span<const Lighting::Star> stars,
        const Projection& projection, std::span<const uint8_t> group_visible) {
    Frame frame;
    frame.scene = this;
    frame.stars = static_cast<uint32_t>(std::min<size_t>(stars.size(), Lighting::LIGHTS_MAX));
    frame.cones.resize(casters_.size() * frame.stars);
    for (size_t k = 0; k < casters_.size(); k++) {
        const Caster& caster = casters_[k];
        if (!group_visible[groups[caster.index]]) {
            continue;
        }
        for (uint32_t s = 0; s < frame.stars; s++) {
            frame.cones[k * frame.stars + s] =
                    cone(stars[s], positions[caster.index], caster.radius_m);
        }
    }
    frame.orthographic = projection.kind == Projection::Kind::ORTHOGRAPHIC;
    frame.eye = projection.origin + projection.eye;
    frame.towards_eye = -projection.forward;
    frame.rings.resize(rings_.size());
    tables.resize(rings_.size() * Lighting::LIGHTS_MAX);
    for (size_t r = 0; r < rings_.size(); r++) {
        const Ring& ring = rings_[r];
        Frame::RingLight& light = frame.rings[r];
        light.centre = positions[casters_[ring.host].index];
        light.shown = group_visible[ring.group];
        const Vec to_eye = frame.orthographic ? frame.towards_eye : frame.eye - light.centre;
        light.near = !frame.orthographic && length(to_eye) < RING_NEAR_RADII * ring.outer_m;
        const double eye_cos = cosine(ring.normal, to_eye);
        const double place = mu_place(to_eye, ring.normal);
        const int32_t level = level_of(place);
        for (uint32_t s = 0; s < frame.stars; s++) {
            const double star_cos = cosine(ring.normal, stars[s].position - light.centre);
            const double mu0 = std::max(std::abs(star_cos), RING_MU_MIN);
            const bool lit_side = star_cos * eye_cos >= 0.0;
            RingTable& table = tables[r * Lighting::LIGHTS_MAX + s];
            // Made again once the star's cosine is off by a thousandth
            if (table.share.empty() || table.lit_side != lit_side
                    || !(std::abs(mu0 - table.mu0) <= 0x1p-10 * table.mu0)) {
                table.mu0 = mu0;
                table.lit_side = lit_side;
                table.share.resize(MU_LEVELS * RING_BINS);
                for (int k = 0; k < MU_LEVELS; k++) {
                    const double mu =
                            std::max(static_cast<double>(k) / (MU_LEVELS - 1), RING_MU_MIN);
                    for (uint32_t b = 0; b < RING_BINS; b++) {
                        table.share[k * RING_BINS + b] =
                                slab_share(ring.covered[b], mu0, mu, lit_side);
                    }
                }
            }
            light.share[s] = table.share.data();
            const double* low = &table.share[level * RING_BINS];
            for (uint32_t b = 0; b < RING_BINS; b++) {
                light.row[s][b] = low[b] + (low[b + RING_BINS] - low[b]) * (place - level);
            }
        }
    }
    return frame;
}

uint32_t Frame::star_count() const {
    return stars;
}

const Cone& Frame::cone(uint32_t caster, uint32_t star) const {
    return cones[caster * stars + star];
}

int Frame::ring_of(uint16_t host, uint16_t group) const {
    const int ring = scene->ring_of_host[host];
    return ring >= 0 && rings[ring].shown && scene->rings_[ring].group == group ? ring : -1;
}

double Frame::visible(uint32_t body, uint32_t star, Vec position) const {
    const uint16_t host = scene->hosts_[body];
    return host == NO_HOST ? 1.0 : cone(host, star).visible(position);
}

double Frame::share(uint32_t body, uint32_t star, Vec position) const {
    const uint16_t host = scene->hosts_[body];
    if (host == NO_HOST) {
        return 1.0;
    }
    double share = cone(host, star).visible(position);
    const int r = ring_of(host, scene->groups[body]);
    if (r >= 0) {
        const Ring& ring = scene->rings_[r];
        const int32_t bin = bin_of(ring.normal, ring.inner_m * ring.inner_m, ring.bins_per_m2(),
                position - rings[r].centre);
        if (rings[r].near) {
            const double place = mu_place(eye - position, ring.normal);
            const double* low = rings[r].share[star] + level_of(place) * RING_BINS + bin;
            share *= low[0] + (low[RING_BINS] - low[0]) * (place - level_of(place));
        }
        else {
            share *= rings[r].row[star][bin];
        }
    }
    return share;
}

bool Frame::shares(uint32_t first, uint32_t count, uint32_t star, const Vec* positions,
        double* out) const {
    const Scene::Chunk chunk = scene->chunks[first / Lighting::CHUNK];
    if (chunk.host == NO_HOST) {
        return false;
    }
    if (chunk.host == MIXED) {
        for (uint32_t i = 0; i < count; i++) {
            out[i] = share(first + i, star, positions[i]);
        }
        return true;
    }
    const Cone& shadow = cone(chunk.host, star);
    const int r = ring_of(chunk.host, chunk.group);
    if (!shadow.casts() && r < 0) {
        return false;
    }
    if (shadow.casts()) {
        // In full light 1, in the umbra 0, and between them marked for the exact share: the
        // cones' test alone for most, in a loop that stays vectorized
        const Vec centre = shadow.centre, axis = shadow.axis;
        const double umbra = shadow.umbra, umbra_slope = shadow.umbra_slope;
        const double penumbra = shadow.penumbra, penumbra_slope = shadow.penumbra_slope;
        const double umbra_from = shadow.umbra_from, penumbra_from = shadow.penumbra_from;
        double partly = 0.0;
        for (uint32_t i = 0; i < count; i++) {
            const double x = positions[i].x - centre.x, y = positions[i].y - centre.y,
                         z = positions[i].z - centre.z;
            const double depth = x * axis.x + y * axis.y + z * axis.z;
            const double across_sq = (x * x + y * y + z * z) - depth * depth;
            const double outer = penumbra + depth * penumbra_slope;
            const double inner = std::max(umbra - depth * umbra_slope, 0.0);
            const bool shadowed = (depth > penumbra_from) & (across_sq < outer * outer);
            const bool dark = shadowed & (depth >= umbra_from) & (across_sq < inner * inner);
            out[i] = dark ? 0.0 : shadowed ? -1.0 : 1.0;
            partly += shadowed & !dark ? 1.0 : 0.0;
        }
        if (partly > 0.0) {
            for (uint32_t i = 0; i < count; i++) {
                if (out[i] < 0.0) {
                    out[i] = shadow.visible(positions[i]);
                }
            }
        }
    }
    else {
        std::fill(out, out + count, 1.0);
    }
    if (r >= 0) {
        const Ring& ring = scene->rings_[r];
        const Vec centre = rings[r].centre, normal = ring.normal;
        const double inner_sq = ring.inner_m * ring.inner_m, bins_per_m2 = ring.bins_per_m2();
        // Each particle's entry: its bin's, in the row the ring is seen at, or near the ring
        // between the rows of the two levels about its own line of sight's cosine
        int32_t entries[Lighting::CHUNK];
        if (!rings[r].near) {
            for (uint32_t i = 0; i < count; i++) {
                entries[i] = bin_of(normal, inner_sq, bins_per_m2, positions[i] - centre);
            }
            scale_by_entries(out, rings[r].row[star].data(), entries, count);
            return true;
        }
        const Vec from = eye;
        double towards[Lighting::CHUNK];
        for (uint32_t i = 0; i < count; i++) {
            const double place = mu_place(from - positions[i], normal);
            const int32_t level = level_of(place);
            towards[i] = place - level;
            entries[i] = level * static_cast<int32_t>(RING_BINS)
                         + bin_of(normal, inner_sq, bins_per_m2, positions[i] - centre);
        }
        scale_between_entries(out, rings[r].share[star], entries, towards, count);
    }
    return true;
}

void Frame::append_disc(std::vector<sf::Glsl::Vec4>& texels, uint32_t body, Vec centre,
        double radius_m, const Projection& projection, double inverse_target, float lost) const {
    const size_t base = texels.size();
    texels.resize(base + DISC_TEXELS);
    texels[base + 1].z = lost;
    const auto in_camera = [&](Vec v, double w) {
        const Vec c = projection.camera_offset(v);
        return sf::Glsl::Vec4(static_cast<float>(c.x), static_cast<float>(c.y),
                static_cast<float>(c.z), static_cast<float>(w));
    };
    const int self = scene->caster_of(body);
    if (self >= 0 && scene->ring_of_host[self] >= 0 && rings[scene->ring_of_host[self]].shown) {
        const int r = scene->ring_of_host[self];
        const Ring& ring = scene->rings_[r];
        texels[base] = in_camera(ring.normal, r + 1);
        texels[base + 1].x =
                static_cast<float>(ring.inner_m * inverse_target * ring.inner_m * inverse_target);
        texels[base + 1].y =
                static_cast<float>(ring.bins_per_m2() / (inverse_target * inverse_target));
    }
    // The casters whose shadows may reach the disc's sphere, by star: those that can hide the
    // most of the star from it first
    struct Reaching {
        double hides;
        uint32_t star;
        const Cone* shadow;
    };
    std::array<Reaching, SHADOW_CASTERS_MAX> reaching{};
    uint32_t found = 0;
    for (uint32_t k = 0; k < scene->casters_.size(); k++) {
        if (static_cast<int>(k) == self) {
            continue;
        }
        for (uint32_t s = 0; s < stars; s++) {
            const Cone& shadow = cone(k, s);
            if (!shadow.casts()) {
                continue;
            }
            const Vec q = centre - shadow.centre;
            const double depth = q.dot(shadow.axis);
            const double behind = depth + radius_m;  // the sphere's far side
            if (!(behind > shadow.penumbra_from)) {
                continue;
            }
            const double across = length(q - depth * shadow.axis);
            if (!(across - radius_m < shadow.penumbra + behind * shadow.penumbra_slope)) {
                continue;
            }
            // The caster's disc over the star's, from the sphere's centre
            const double ratio = shadow.radius_m * (shadow.distance_m + depth)
                                 / (shadow.star_radius_m * length(q));
            const Reaching candidate{std::min(ratio * ratio, 1.0), s, &shadow};
            if (found < reaching.size()) {
                reaching[found++] = candidate;
            }
            else {
                const auto least = std::min_element(reaching.begin(), reaching.end(),
                        [](const Reaching& a, const Reaching& b) { return a.hides < b.hides; });
                if (candidate.hides > least->hides) {
                    *least = candidate;
                }
            }
        }
    }
    std::stable_sort(reaching.begin(), reaching.begin() + found,
            [](const Reaching& a, const Reaching& b) { return a.star < b.star; });
    float counts[Lighting::LIGHTS_MAX] = {};
    for (uint32_t c = 0; c < found; c++) {
        const Cone& shadow = *reaching[c].shadow;
        counts[reaching[c].star] += 1.f;
        texels[base + 3 + 2 * c] =
                in_camera((shadow.centre - centre) * inverse_target, shadow.radius_m * inverse_target);
        texels[base + 4 + 2 * c] = in_camera(shadow.axis, shadow.distance_m * inverse_target);
    }
    texels[base + 2] = sf::Glsl::Vec4(counts[0], counts[1], counts[2], counts[3]);
}
}  // namespace Shadow
