#include "Graphics/Sunlight.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <utility>

#include "Render/BodyRadius.hpp"
#include "Render/BodyVertex.hpp"


Sunlight::Sunlight(const Bodies& bodies, std::span<const Cue::SizedBody> sized,
        std::span<const Config::IndexedBodyData> body_data, const RenderGroups& groups)
        : bodies(bodies), sized(sized), groups(groups) {
    classify(body_data);
    make_shadow_scene();
}

// What each body with a radius does with light: a star glows and lights the others, a black hole
// is dark, any other body reflects, at its albedo in the Bodies section or the default
void Sunlight::classify(std::span<const Config::IndexedBodyData> body_data) {
    std::unordered_map<uint32_t, double> albedos;
    for (const Config::IndexedBodyData& entry : body_data) {
        if (entry.data.albedo) {
            albedos[static_cast<uint32_t>(entry.index)] = *entry.data.albedo;
        }
    }
    for (size_t k = 0; k < sized.size(); k++) {
        const uint32_t index = sized[k].index;
        const double solar_masses = bodies.mass(index) / BodyRadius::SOLAR_MASS_KG;
        const bool star = solar_masses >= BodyRadius::STAR_MASS_MIN_SOLAR
                          && solar_masses <= BodyRadius::STAR_MASS_MAX_SOLAR;
        sized_light.push_back(BodyRadius::black_hole(bodies.mass(index)) ? Light::DARK
                              : star                                     ? Light::GLOWS
                                                                         : Light::REFLECTS);
        // Over its group's light, which every body of the group is drawn with
        // (RenderGroups::set_light())
        const std::optional<double> group_albedo = groups.groups()[groups.of_body()[index]].albedo;
        const auto albedo = albedos.find(index);
        sized_albedo.push_back(
                (albedo != albedos.end() ? albedo->second : Lighting::DEFAULT_ALBEDO)
                * (group_albedo && *group_albedo > 0.0 ? Lighting::DEFAULT_ALBEDO / *group_albedo
                                                       : 1.0));
        if (star) {
            star_ranks.push_back(k);
        }
    }
    std::sort(star_ranks.begin(), star_ranks.end(),
            [this](size_t a, size_t b) { return sized[a].radius_m > sized[b].radius_m; });
    const auto unlit = std::count_if(sized_light.begin(), sized_light.end(),
            [](Light light) { return light != Light::REFLECTS; });
    has_reflectors_ = bodies.n > static_cast<uint32_t>(unlit);
}

// What may cast shadows where stars light the scene (Shadow.hpp): the bodies with a radius, and
// as rings the particles of the groups whose style gives them one, each a sphere's cross-section
void Sunlight::make_shadow_scene() {
    if (star_ranks.empty()) {
        return;
    }
    std::vector<Shadow::Caster> casters;
    for (size_t k = 0; k < sized.size(); k++) {
        const Cue::SizedBody& body = sized[k];
        casters.push_back({.index = body.index, .radius_m = body.radius_m,
                .mass = bodies.mass(body.index), .star = glows(k)});
    }
    std::vector<double> cross_sections;
    for (const RenderGroup& group : groups.groups()) {
        const double radius_m = group.radius_m.value_or(0.0);
        cross_sections.push_back(std::numbers::pi * radius_m * radius_m);
    }
    shadow_scene.emplace(std::move(casters), groups.of_body(), std::move(cross_sections));
    shadow_scene->measure(bodies.pos_data(), bodies.mass_data());
    rings_measured = true;
}

const std::vector<size_t>& Sunlight::stars() const {
    return star_ranks;
}

bool Sunlight::glows(size_t rank) const {
    return sized_light[rank] == Light::GLOWS;
}

bool Sunlight::reflects(size_t rank) const {
    return sized_light[rank] == Light::REFLECTS;
}

bool Sunlight::has_reflectors() const {
    return has_reflectors_;
}

// In one pass, with the stars where they are this frame, and what shadows the bodies: the shadows'
// scene is kept up, the rings to upload again once they were measured anew. Out of line: inlined
// with the shadows into the projection's pass (Scene::project()), it made that one's loops 5%
// slower (galaxy-collision, no star: 0.99 -> 1.03 ms at 1M bodies) by where they then lay.
[[gnu::noinline]] void Sunlight::update(bool on, const std::vector<Vec>& positions,
        const Projection& projection, sf::VertexArray& vertices) {
    const bool was_on = !lights_.empty();
    lights_.clear();
    if (!on) {
        for (uint32_t i = 0; was_on && i < bodies.n; i++) {
            BodyVertex::set_size(vertices[i], Cue::SIZE_NEUTRAL);
        }
        return;
    }
    for (size_t s = 0; s < std::min<size_t>(star_ranks.size(), Lighting::LIGHTS_MAX); s++) {
        const Cue::SizedBody& star = sized[star_ranks[s]];
        lights_.push_back({.position = positions[star.index], .radius_m = star.radius_m});
    }
    if (shadow_scene->refresh(positions.data(), bodies.mass_data())) {
        rings_measured = true;
    }
    shadows_ = shadow_scene->frame(positions.data(), lights_, projection, groups.visibility());
    reflected_codes.resize(bodies.n);
    Lighting::reflected_codes(positions.data(), bodies.n, lights_, Lighting::DEFAULT_ALBEDO,
            projection, reflected_codes.data(), &shadows_);
    for (uint32_t i = 0; i < bodies.n; i++) {
        BodyVertex::set_size(vertices[i], reflected_codes[i]);
    }
}

// The size factor's light: as a point, what it reflects, less what its host's shadow takes, and as
// a disc its albedo, which the renderer shades and shadows
uint8_t Sunlight::size_code(size_t rank, Vec position, Disc::Look look,
        const Projection& projection) const {
    const Cue::SizedBody& body = sized[rank];
    if (look != Disc::Look::POINT) {
        return Cue::size_code(
                body.size_log2 + static_cast<float>(std::log2(sized_albedo[rank])));
    }
    std::array<double, Lighting::LIGHTS_MAX> seen;
    for (uint32_t s = 0; s < lights_.size(); s++) {
        seen[s] = shadows_.visible(body.index, s, position);
    }
    const double light = Lighting::reflected(position, lights_, sized_albedo[rank], projection,
            std::span(seen).first(lights_.size()));
    return Cue::size_code(body.size_log2
                          + (light > 0.0 ? static_cast<float>(std::log2(light))
                                         : -std::numeric_limits<float>::infinity()));
}

std::span<const Lighting::Star> Sunlight::lights() const {
    return lights_;
}

const Shadow::Frame& Sunlight::shadows() const {
    return shadows_;
}

std::optional<std::vector<float>> Sunlight::take_rings() {
    if (!std::exchange(rings_measured, false)) {
        return std::nullopt;
    }
    return shadow_scene->ring_texels();
}
