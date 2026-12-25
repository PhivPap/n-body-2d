#include "Graphics/Scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>

#include "BodyProjection.hpp"
#include "Constants/Constants.hpp"
#include "Render/BodyRadius.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/ToneMath.hpp"


namespace {
// The bodies with a radius, by index: those that the Bodies section gives one, and the named ones
// with a mass, from it, black holes their horizons' (BodyRadius.hpp). Each is drawn
// (radius / R_ref)^2 as bright, or not at all if it is a black hole. In a group with a radius,
// which gives every body of it that radius' light (RenderGroups::set_light()), its own radius
// against the group's makes that.
std::vector<Cue::SizedBody> find_sized_bodies(const Bodies& bodies,
        std::span<const Config::IndexedBodyData> body_data, const NamedBodies& named_bodies,
        const RenderGroups& groups, double reference_radius_m) {
    std::map<uint32_t, double> radii;
    for (const Config::IndexedBodyData& entry : body_data) {
        if (entry.data.radius_m) {
            radii[static_cast<uint32_t>(entry.index)] = *entry.data.radius_m;
        }
    }
    for (const uint32_t index : named_bodies.indices()) {
        if (bodies.mass(index) > 0.0) {
            radii.try_emplace(index, BodyRadius::from_mass_m(bodies.mass(index)));
        }
    }
    std::vector<Cue::SizedBody> sized;
    for (const auto& [index, radius_m] : radii) {
        const std::optional<double> group_radius_m =
                groups.groups()[groups.of_body()[index]].radius_m;
        const float size_log2 =
                BodyRadius::black_hole(bodies.mass(index))
                        ? -std::numeric_limits<float>::infinity()
                        : Cue::size_log2(radius_m, group_radius_m.value_or(reference_radius_m));
        sized.push_back({.index = index, .size_code = Cue::size_code(size_log2),
                .size_log2 = size_log2, .radius_m = radius_m});
    }
    return sized;
}
}  // namespace


Scene::Scene(const Bodies& bodies, std::span<const Config::IndexedBodyData> body_data,
        const NamedBodies& named_bodies, const RenderGroups& groups, const Config::Graphics& cfg,
        const Options& options)
        : bodies(bodies), groups(groups), options(options),
          start_distance_m(cfg.camera.distance_m),
          positions_(bodies.pos_data(), bodies.pos_data() + bodies.n), velocities_(bodies.n),
          vertices_(sf::PrimitiveType::Points, bodies.n),
          sized_(find_sized_bodies(bodies, body_data, named_bodies, groups,
                  cfg.reference_radius_m)),
          looks(sized_.size(), Disc::Look::POINT), sunlight(bodies, sized_, body_data, groups) {
    // A default vertex is white, which decodes as render group 255
    for (uint64_t i = 0; i < bodies.n; i++) {
        BodyVertex::set_group(vertices_[i], groups.of_body()[i]);
    }
}

// The velocities right after the positions: at a million steps a second, a moon's velocity read a
// few hundred microseconds later is some way further round its orbit, which then looks eccentric.
// While the simulation runs, velocities still lag positions by half a step, which the elements
// reflect slightly.
void Scene::copy(std::span<const uint32_t> needed) {
    if (bodies.n > 0) {  // an empty universe's data() may be null, which memcpy may not take
        std::memcpy(positions_.data(), bodies.pos_data(), bodies.n * sizeof(Vec));
    }
    for (const uint32_t body : needed) {
        copy_velocity(body);
    }
}

void Scene::copy_velocity(uint32_t body) {
    velocities_[body] = bodies.vel(body);
}

const std::vector<Scene::Vec>& Scene::positions() const {
    return positions_;
}

const std::vector<Scene::Vec>& Scene::velocities() const {
    return velocities_;
}

std::optional<uint32_t> Scene::project(const Camera& camera, std::optional<sf::Vector2f> cursor) {
    projection_ = camera.projection();
    window_size_ = camera.window_size();
    light_distance_m = Cue::light_distance(camera.view().distance_m, start_distance_m);
    update_discs();
    const std::optional<uint32_t> heaviest = project_vertices(cursor);
    sunlight.update(lit(), positions_, projection_, vertices_);
    update_sized_vertices();
    return heaviest;
}

// How far from a body's centre the cursor is on it: bodies drawn bigger give it more room
float Scene::hover_radius() const {
    using namespace Constants::Graphics;
    return std::max(HOVER_RADIUS_PX, options.body_diameter_px / 2.f + HOVER_MARGIN_PX);
}

// The bodies at their real size this frame (Disc.hpp), at most DISCS_MAX of them (the others stay
// points), and the depth codes the frame takes: in perspective always (the light's falloff), in
// orthographic while discs show, measured behind a plane two radii in front of the nearest
void Scene::update_discs() {
    const Disc::View view = disc_view();
    discs_.clear();
    disc_ranks.clear();
    for (size_t k = 0; k < sized_.size(); k++) {
        const Cue::SizedBody& body = sized_[k];
        const Vec centre = projection_.to_camera(positions_[body.index]);
        looks[k] = Disc::look(view, centre, body.radius_m);
        if (looks[k] != Disc::Look::DISC
                || !groups.visibility()[groups.of_body()[body.index]]) {
            continue;
        }
        if (discs_.size() == Constants::Graphics::DISCS_MAX) {
            looks[k] = Disc::Look::POINT;
        }
        else if (auto disc = Disc::make(view, body.index, centre, body.radius_m, window_size_)) {
            discs_.push_back(*disc);
            disc_ranks.push_back(k);
        }
    }
    if (projection_.kind == Projection::Kind::PERSPECTIVE) {
        depth_ = Cue::depth(light_distance_m, true);
    }
    else if (!discs_.empty()) {
        double front_m = std::numeric_limits<double>::infinity();
        for (const Disc::Disc& disc : discs_) {
            front_m = std::min(front_m, disc.centre.z - 2.0 * disc.radius_m);
        }
        depth_ = Cue::orthographic_depth(light_distance_m, front_m);
    }
    else {
        depth_ = {};
    }
}

// The bodies' window positions and depth codes, and the heaviest body near the cursor. The
// vectorized projection (BodyProjection.hpp) also tells whether chunks of bodies have one near it,
// with a pixel to spare for the rounding of the search's own sums, and only those chunks are
// searched: a search in the pass would keep it from vectorizing. It works out the depth codes only
// while the frame takes them (update_discs()), so that they cost nothing otherwise: the renderer's
// k is 0 then, and no disc reads them.
std::optional<uint32_t> Scene::project_vertices(std::optional<sf::Vector2f> at) {
    using Kind = Projection::Kind;
    if (bodies.n == 0) {
        return std::nullopt;
    }
    const Projection& projection = projection_;
    const Cue::Depth& depth = depth_;
    const float radius = hover_radius();
    const sf::Vector2f cursor = at.value_or(sf::Vector2f());
    const float radius_squared = at ? (radius + 1.f) * (radius + 1.f) : -1.f;
    const std::optional<DiscHit> hit = at ? disc_at(*at) : std::nullopt;
    HeaviestBody heaviest;
    const auto search = [&](uint64_t begin, uint64_t end) {
        find_bodies_near(heaviest, *at, radius, vertices_, bodies.mass_data(),
                groups.visibility(), begin, end,
                [&](uint32_t i) { return !eye_inside(i) && (!hit || !behind(*hit, i)); });
    };
    const Vec* positions = positions_.data();
    sf::Vertex* vertices = &vertices_[0];
    const bool from_origin = projection.origin != Vec();
    const bool perspective = projection.kind == Kind::PERSPECTIVE;
    if (depth.active && perspective && from_origin) {
        project_bodies<Kind::PERSPECTIVE, true, true>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (depth.active && perspective) {
        project_bodies<Kind::PERSPECTIVE, false, true>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (depth.active && from_origin) {
        project_bodies<Kind::ORTHOGRAPHIC, true, true>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (depth.active) {
        project_bodies<Kind::ORTHOGRAPHIC, false, true>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (perspective && from_origin) {
        project_bodies<Kind::PERSPECTIVE, true, false>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (perspective) {
        project_bodies<Kind::PERSPECTIVE, false, false>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (from_origin) {
        project_bodies<Kind::ORTHOGRAPHIC, true, false>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else {
        project_bodies<Kind::ORTHOGRAPHIC, false, false>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    return heaviest.index;
}

// The codes of the bodies with a radius, after the pass and the light gave every body its own:
// depths at least their radii away from the eye, flagged as drawn apart (BodyVertex::SIZED); their
// light (the size factor's, or a lit body's reflected light)
void Scene::update_sized_vertices() {
    const bool lighting = lit();
    for (size_t k = 0; k < sized_.size(); k++) {
        const Cue::SizedBody& body = sized_[k];
        const Vec position = positions_[body.index];
        uint16_t code = Cue::DEPTH_NEUTRAL;
        if (depth_.active) {
            code = depth_.code(projection_.to_camera(position), body.radius_m);
        }
        sf::Vertex& vertex = vertices_[body.index];
        BodyVertex::set_depth(vertex, code | BodyVertex::SIZED);
        BodyVertex::set_size(vertex,
                lighting && sunlight.reflects(k)
                        ? sunlight.size_code(k, position, looks[k], projection_)
                        : body.size_code);
    }
}

const Projection& Scene::projection() const {
    return projection_;
}

sf::Vector2<double> Scene::window_size() const {
    return window_size_;
}

const Cue::Depth& Scene::depth() const {
    return depth_;
}

std::span<const Disc::Disc> Scene::discs() const {
    return discs_;
}

Disc::View Scene::disc_view() const {
    return {.projection = projection_,
            .body_diameter_px = static_cast<double>(options.body_diameter_px)};
}

sf::VertexArray& Scene::vertices() {
    return vertices_;
}

const sf::VertexArray& Scene::vertices() const {
    return vertices_;
}

std::span<const Cue::SizedBody> Scene::sized() const {
    return sized_;
}

Disc::Look Scene::look(size_t rank) const {
    return looks[rank];
}

double Scene::radius(uint32_t body) const {
    const Cue::SizedBody* sized = Cue::find_sized(sized_, body);
    return sized ? sized->radius_m : 0.0;
}

double Scene::bounding_radius(std::span<const uint32_t> of, Vec centre) const {
    double radius_m = 0.0;
    for (const uint32_t body : of) {
        radius_m = std::max(radius_m,
                std::sqrt((positions_[body] - centre).lengthSquared()) + radius(body));
    }
    return radius_m;
}

std::optional<Scene::DiscHit> Scene::disc_at(sf::Vector2f point) const {
    std::optional<DiscHit> nearest;
    for (size_t k = 0; k < discs_.size(); k++) {
        const std::optional<double> distance =
                Disc::hit(discs_[k], projection_, sf::Vector2<double>(point));
        if (distance && (!nearest || *distance < nearest->distance)) {
            nearest = DiscHit{.disc = k, .distance = *distance};
        }
    }
    return nearest;
}

bool Scene::behind(const DiscHit& hit, uint32_t body) const {
    return body != discs_[hit.disc].index
           && Disc::distance(projection_, projection_.to_camera(positions_[body])) > hit.distance;
}

bool Scene::eye_inside(uint32_t body) const {
    const Cue::SizedBody* sized = Cue::find_sized(sized_, body);
    return sized && looks[sized - sized_.data()] == Disc::Look::INSIDE;
}

bool Scene::hides(Vec position, std::optional<uint32_t> except) const {
    const Vec c = projection_.to_camera(position);
    if (std::any_of(discs_.begin(), discs_.end(), [&](const Disc::Disc& disc) {
            return disc.index != except && Disc::hides(disc, projection_, c);
        })) {
        return true;
    }
    for (size_t k = 0; k < sized_.size(); k++) {
        const Cue::SizedBody& body = sized_[k];
        if (looks[k] == Disc::Look::INSIDE
                && (position - positions_[body.index]).lengthSquared()
                           < body.radius_m * body.radius_m) {
            return true;
        }
    }
    return false;
}

std::optional<uint32_t> Scene::heaviest_near(sf::Vector2f point) const {
    const std::optional<DiscHit> hit = disc_at(point);
    HeaviestBody heaviest;
    find_bodies_near(heaviest, point, hover_radius(), vertices_, bodies.mass_data(),
            groups.visibility(), 0, bodies.n,
            [&](uint32_t i) { return !eye_inside(i) && (!hit || !behind(*hit, i)); });
    return heaviest.index;
}

bool Scene::has_stars() const {
    return !sunlight.stars().empty();
}

bool Scene::lit() const {
    return options.sunlit && has_stars();
}

std::optional<std::vector<float>> Scene::take_rings() {
    return sunlight.take_rings();
}

// Those that look like points, and the discs, in a lit scene with the shadows on the lit ones, over
// d_t as the lights are. Their vertices' colours and velocities go with them.
const Disc::Batch& Scene::batch() {
    const double inverse_target = 1.0 / light_distance_m;
    batch_.clear();
    for (size_t k = 0; k < sized_.size(); k++) {
        if (looks[k] == Disc::Look::POINT) {
            sf::Vertex point = vertices_[sized_[k].index];
            BodyVertex::set_depth(point, BodyVertex::depth(point) & ~BodyVertex::SIZED);
            batch_.points.append(point);
        }
    }
    for (size_t k = 0; k < discs_.size(); k++) {
        const Disc::Disc& disc = discs_[k];
        const bool disc_lit = lit() && sunlight.reflects(disc_ranks[k]);
        Disc::append(batch_, disc, vertices_[disc.index], projection_, depth_, window_size_,
                disc_lit);
        if (disc_lit) {
            sunlight.shadows().append_disc(batch_.shadows, disc.index, positions_[disc.index],
                    disc.radius_m, projection_, inverse_target);
        }
        else if (lit()) {
            batch_.shadows.resize(batch_.shadows.size() + Shadow::DISC_TEXELS);
        }
    }
    return batch_;
}

void Scene::light(HdrFrame& frame) const {
    const double inverse_target = 1.0 / light_distance_m;
    // The stars, as lit discs take them: camera coordinates and radii over d_t
    for (const Lighting::Star& star : sunlight.lights()) {
        const Vec c = projection_.to_camera(star.position) * inverse_target;
        frame.lights[frame.light_count++] = sf::Glsl::Vec4(static_cast<float>(c.x),
                static_cast<float>(c.y), static_cast<float>(c.z),
                static_cast<float>(star.radius_m * inverse_target));
    }
    if (lit() && sunlight.has_reflectors()) {
        frame.reflected = true;
        leave_out_stars(frame);
    }
    // How far the white point goes to that of the light on discs, by the largest disc it meters:
    // not a lit scene's stars, which it leaves out, nor black holes, which give no light
    double largest_px = 0.0;
    for (size_t k = 0; k < discs_.size(); k++) {
        if (sunlight.reflects(disc_ranks[k])
                || (sunlight.glows(disc_ranks[k]) && !frame.reflected)) {
            largest_px = std::max(largest_px, discs_[k].radius_px);
        }
    }
    frame.disc_white_share = ToneMath::disc_white_share(largest_px);
}

// The stars a lit scene doesn't meter (HdrFrame::unmetered): their discs, or their points, two
// pixels wider, on screen
void Scene::leave_out_stars(HdrFrame& frame) const {
    using Constants::Graphics::OFF_SCREEN_PX;
    for (const size_t k : sunlight.stars()) {
        if (frame.unmetered_count == static_cast<int>(Lighting::UNMETERED_MAX)) {
            return;
        }
        const uint32_t index = sized_[k].index;
        const sf::Vector2f at = vertices_[index].position;
        if (!(std::abs(at.x) < OFF_SCREEN_PX && std::abs(at.y) < OFF_SCREEN_PX)) {
            continue;
        }
        double radius_px = options.body_diameter_px / 2.0;
        for (const Disc::Disc& disc : discs_) {
            if (disc.index == index) {
                radius_px = disc.radius_px;
            }
        }
        frame.unmetered[frame.unmetered_count++] = {at.x, at.y,
                static_cast<float>(std::min(radius_px, 1e7) + 2.0)};
    }
}
