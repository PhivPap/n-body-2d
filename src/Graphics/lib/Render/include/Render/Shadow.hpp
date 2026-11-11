#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include "Camera/Projection.hpp"
#include "Constants/Constants.hpp"
#include "Render/Lighting.hpp"
#include "SFML/Graphics/Glsl.hpp"


// Shadows where stars light the scene (Lighting.hpp), worked out, not traced.
// A body with a radius hides a star's disc, wholly or partly, from what is behind it; the share of
// the disc left in view (visible(): two circles' overlap, as an eclipse's magnitude by area)
// scales that star's light there, so shadows have their penumbrae. A body drawn as a point takes
// the shadow of its host alone (assign_hosts(): the body whose tides pull on it hardest, as a
// moon's or a ring particle's planet), by the cones that touch the star and the host, without a
// square root where it is in full light or in the umbra. A disc takes the shadows of up to
// SHADOW_CASTERS_MAX bodies pixel by pixel in its shader (Frame::append_disc()).
// A ring is the particles of a render group with a radius (the cross-section each stands for)
// around one host, measured as they are: their plane, and in RING_BINS annuli of equal areas the
// share of the area that their cross-sections cover. Light crossing it at the cosine mu to its
// plane's normal passes by (1 - covered)^(1 / mu): its shadow on its host's disc, and its host's
// disc seen through it. Its particles shadow and hide each other, as those of a slab of the
// optical depth tau = -ln(1 - covered) do: each gives slab_share() of the light it would give
// alone, by where it is in the ring and how obliquely it is seen (tabulated: MU_LEVELS).
// Pure, in double precision; the shaders' arithmetic is in HdrRenderer.cpp.
namespace Shadow {
using Vec = Projection::Vec;
using Constants::Graphics::RING_BINS;

// A ring particle's share of its light is tabulated by its bin and by the cosine mu of the angle
// between its line of sight and the ring's normal, at MU_LEVELS of it evenly from 0 to 1, and
// taken between the two nearest
constexpr int MU_LEVELS = 33;

constexpr uint16_t NO_HOST = 0xffff;
constexpr uint16_t MIXED = 0xfffe;  // a chunk's bodies have several
// A lit disc's shadows for its shaders (Frame::append_disc())
constexpr uint32_t DISC_TEXELS = 3 + 2 * Constants::Graphics::SHADOW_CASTERS_MAX;

// The area that two circles of the radii `a` and `b` share, their centres `d` apart
double overlap(double a, double b, double d);

// The share of a star's disc that a sphere leaves in view from a point `from_sphere` from the
// sphere's centre: `axis` the unit vector from the star's centre to the sphere's, `distance_m`
// between them. 0 inside the sphere.
double visible(Vec from_sphere, Vec axis, double distance_m, double star_radius_m,
        double radius_m);

// The shadow of a sphere in a star's light: the cones that touch both, around the axis from the
// star through the sphere. `depth` behind the sphere's centre along it, the umbra's radius is
// umbra - depth umbra_slope (none once that is negative: the star shows around the sphere) and
// the penumbra's penumbra + depth penumbra_slope, each from where its cone touches the sphere:
// the umbra from the depth `umbra_from`, the penumbra from `penumbra_from` (before the centre).
struct Cone {
    Vec centre{};  // the sphere's (world)
    Vec axis{};
    double distance_m = 0.0;
    double star_radius_m = 0.0, radius_m = 0.0;
    double umbra = 0.0, umbra_slope = 0.0, umbra_from = 0.0;
    double penumbra = -1.0, penumbra_slope = 0.0, penumbra_from = 0.0;

    // Not of a star itself, or of a sphere that touches the star
    bool casts() const {
        return penumbra >= 0.0;
    }
    // The star's share in view from `point` (world), outside the sphere
    double visible(Vec point) const;
};

Cone cone(const Lighting::Star& star, Vec centre, double radius_m);

// A body that may come between a star and others: every body with a radius
struct Caster {
    uint32_t index;  // the body's
    double radius_m;
    double mass;
    bool star;  // it lights the scene, and may still eclipse another star
};

// The host of each of the bodies `first` to `last` - 1 into `hosts`: of the `candidates` (indices
// of `casters`) at least as heavy as the body, the one with the largest mass / distance^3; none
// (NO_HOST) if that is a star, whose light nothing of its own is shadowed from
void assign_hosts(const Vec* positions, const double* masses, std::span<const Caster> casters,
        std::span<const uint16_t> candidates, uint32_t first, uint32_t last, uint16_t* hosts);

// What a particle of a ring gives of the light it would give alone, on average over the ring's
// thickness: the ring a slab of the optical depth tau = -ln(1 - covered), lit at the cosine `mu0`
// to its normal and seen at `mu`, from the side the light falls on (`lit_side`) or through it.
// Its particles' cross-sections add up to `covered` of its area, so each stands for tau / covered
// of the slab's: (tau / covered) (1 - e^-x) / x, x = tau (1 / mu0 + 1 / mu), which makes the
// slab's single scattering mu0 / (mu0 + mu) (1 - e^-x) of the particles' summed light; through it,
// (tau / covered) (e^(-tau / mu) - e^(-tau / mu0)) / (tau / mu0 - tau / mu). 1 for a thin ring.
double slab_share(double covered, double mu0, double mu, bool lit_side);

struct Ring {
    uint16_t host = NO_HOST;  // the caster it goes round
    uint8_t group = 0;        // its particles' render group
    Vec normal{};             // its plane's, unit
    double inner_m = 0.0, outer_m = 0.0;  // what the bins span, from the host's centre in the plane
    // The share of each bin's annulus that the particles in it cover, RING_COVERED_MAX at most:
    // annuli of equal areas, so a bin goes by the square of the radius, without its root
    std::array<float, RING_BINS> covered{};

    double bins_per_m2() const {
        return RING_BINS / ((outer_m - inner_m) * (outer_m + inner_m));
    }
    // At a radius in the plane: between the bins' centres, none beyond the first and last bins
    double covered_at(double radius_m) const;
    // The share of the light that passes from the point `from_centre` (from the host's centre)
    // along the unit `direction`, as far as `reach_m`: 1 unless it crosses the plane
    double passes(Vec from_centre, Vec direction, double reach_m) const;
};

class Frame;

// What may cast shadows in a universe, kept up as its bodies move: the casters, every body's
// host and the rings
class Scene {
public:
    // `casters` by ascending body index; `groups`: every body's render group, which must outlive
    // the scene; `cross_sections`: by group, the area a particle of it covers [m^2], 0 for none
    Scene(std::vector<Caster> casters, std::span<const uint8_t> groups,
            std::vector<double> cross_sections);
    // Every body's host and the rings, from scratch
    void measure(const Vec* positions, const double* masses);
    // The hosts of the next SHADOW_REFRESH_BODIES bodies anew, their ring particles counted; true
    // once every body was seen again and the rings are as those counts have them
    bool refresh(const Vec* positions, const double* masses);
    const std::vector<Caster>& casters() const;
    const std::vector<uint16_t>& hosts() const;
    const std::vector<Ring>& rings() const;
    // The rings' covered shares for the disc shaders: RGBA floats, RING_BINS a row, a row a ring
    // (one of zeros without rings), covered in the first channel
    std::vector<float> ring_texels() const;
    // What shadows a frame's bodies: `stars` as the frame's lights, `group_visible` by render
    // group (hidden bodies cast no shadows). It holds until the next refresh() or frame().
    Frame frame(const Vec* positions, std::span<const Lighting::Star> stars,
            const Projection& projection, std::span<const uint8_t> group_visible);

private:
    friend class Frame;
    // A chunk of Lighting::CHUNK bodies: their host and render group, where they share one
    struct Chunk {
        uint16_t host;
        uint16_t group;
    };
    // A ring being measured, through a round of refresh(): its particles' second moments about
    // the host's centre and their nearest and farthest, which give the next round its plane and
    // span, and their counts in the bins of this round's
    struct Measure {
        uint32_t count = 0;
        std::array<double, 6> moments{};  // xx, xy, xz, yy, yz, zz
        double nearest_sq = 0.0, farthest_sq = 0.0;
        bool counting = false;
        Vec normal{};
        double inner_m = 0.0, outer_m = 0.0;
        std::array<uint32_t, RING_BINS> counts{};

        void add(Vec from_host);
    };

    std::vector<Caster> casters_;
    std::vector<uint16_t> candidates;  // the casters that hosts are found among
    std::span<const uint8_t> groups;
    std::vector<double> cross_sections;
    std::vector<uint16_t> hosts_;
    std::vector<Chunk> chunks;
    std::vector<Ring> rings_;
    std::vector<int16_t> ring_of_host;  // by caster, -1 for none
    // By ring and star, what a ring's particles give of their light, by mu level, then bin
    // (slab_share()): made again when the star's cosine to the ring's normal or the side it is
    // seen from changes. Doubles: the compiler vectorizes their lookup, not floats'.
    struct RingTable {
        double mu0 = -1.0;
        bool lit_side = false;
        std::vector<double> share;
    };
    std::vector<RingTable> tables;
    std::unordered_map<uint32_t, Measure> measures;  // by host and group
    uint32_t cursor = 0;

    int caster_of(uint32_t body) const;  // -1 for none
    void refresh_range(const Vec* positions, const double* masses, uint32_t first, uint32_t last,
            bool search);
    void finish_round();
};

// What shadows a frame's bodies (Scene::frame())
class Frame {
public:
    Frame() = default;
    // Into `out`, what the `count` bodies from `first` (a chunk of Lighting::CHUNK) at
    // `positions` take of the light of star `star`: its share in view from their host's shadow,
    // and a ring particle's share of its own light (slab_share(), at its bin and its line of
    // sight's cosine to the ring's normal; the ring's as seen from its host, for all of them, in
    // orthographic or from beyond RING_NEAR_RADII). False, and nothing written, where every one
    // takes all of it.
    bool shares(uint32_t first, uint32_t count, uint32_t star, const Vec* positions,
            double* out) const;
    // One body's, as shares() has it
    double share(uint32_t body, uint32_t star, Vec position) const;
    // The share of star `star` in view from body `body` at `position`: its host's shadow
    double visible(uint32_t body, uint32_t star, Vec position) const;
    // A lit disc's shadows as its shaders take them, DISC_TEXELS appended to `texels`, in camera
    // axes over the frame's light distance (`inverse_target`: 1 / d_t): its ring's plane (the
    // normal, and the ring's row + 1, 0 for none), its span (the inner radius squared, bins per
    // d_t squared) with `lost` (the share of its light that its trail segment loses to shadows),
    // how many casters each star has, and per caster, by star, its centre from the disc's with
    // its radius, then the unit axis from the star to it with their distance. `body` at `centre`
    // (world).
    void append_disc(std::vector<sf::Glsl::Vec4>& texels, uint32_t body, Vec centre,
            double radius_m, const Projection& projection, double inverse_target,
            float lost) const;
    uint32_t star_count() const;

private:
    friend class Scene;
    // A ring this frame: where its host is, whether its group is drawn, whether the eye is near
    // it, and by star its table (Scene::RingTable::share) and the table's row, by bin, at the
    // cosine the ring is seen at from its host
    struct RingLight {
        Vec centre{};
        bool shown = false;
        bool near = false;
        std::array<const double*, Lighting::LIGHTS_MAX> share{};
        std::array<std::array<double, RING_BINS>, Lighting::LIGHTS_MAX> row{};
    };

    const Scene* scene = nullptr;
    uint32_t stars = 0;
    // The eye, and in orthographic the direction every body is seen from
    Vec eye{};
    Vec towards_eye{};
    bool orthographic = false;
    std::vector<Cone> cones;  // by caster, then star
    std::vector<RingLight> rings;

    const Cone& cone(uint32_t caster, uint32_t star) const;
    // The ring whose particle a body of render group `group` around `host` is, or -1
    int ring_of(uint16_t host, uint16_t group) const;
};
}  // namespace Shadow
