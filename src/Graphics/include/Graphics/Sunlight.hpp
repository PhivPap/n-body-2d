#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Body/Body.hpp"
#include "Camera/Projection.hpp"
#include "Config/Config.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "Render/Lighting.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/Shadow.hpp"
#include "SFML/Graphics/VertexArray.hpp"


// The stars' light on the other bodies (Sunlit: Lighting.hpp): what each body with a radius does
// with light, and each frame, how much of it every body reflects, less what shadows it
// (Shadow.hpp). In a universe without a star it does nothing.
class Sunlight {
public:
    using Vec = Projection::Vec;

    // `sized`: the bodies with a radius, by index, which must outlive it, as `groups` must.
    // `body_data`: the entries of the Bodies section, for their albedos.
    Sunlight(const Bodies& bodies, std::span<const Cue::SizedBody> sized,
            std::span<const Config::IndexedBodyData> body_data, const RenderGroups& groups);

    // The stars, by their ranks in `sized`, the biggest first: the first LIGHTS_MAX of them light
    // the others
    const std::vector<size_t>& stars() const;
    bool glows(size_t rank) const;
    bool reflects(size_t rank) const;  // neither a star nor dark, as a black hole is
    bool has_reflectors() const;       // some body does, with a radius or without

    // A frame's light, `on` or not: every body's size code (BodyVertex) from the light it
    // reflects, as one without a radius; off again, they glow as they did before
    void update(bool on, const std::vector<Vec>& positions, const Projection& projection,
            sf::VertexArray& vertices);
    // The size code of a body with a radius that reflects, as it looks
    uint8_t size_code(size_t rank, Vec position, Disc::Look look,
            const Projection& projection) const;
    std::span<const Lighting::Star> lights() const;  // the frame's stars, none while it is off
    const Shadow::Frame& shadows() const;
    // For HdrRenderer::set_rings(), once they were measured, and each time they are anew
    std::optional<std::vector<float>> take_rings();

private:
    enum class Light : uint8_t { GLOWS, REFLECTS, DARK };

    const Bodies& bodies;
    std::span<const Cue::SizedBody> sized;
    const RenderGroups& groups;
    std::vector<Light> sized_light;
    std::vector<double> sized_albedo;
    std::vector<size_t> star_ranks;
    bool has_reflectors_ = false;
    std::vector<Lighting::Star> lights_;
    std::vector<uint8_t> reflected_codes;
    // What may cast shadows, kept up a few bodies a frame, and this frame's
    std::optional<Shadow::Scene> shadow_scene;
    Shadow::Frame shadows_;
    bool rings_measured = false;

    void classify(std::span<const Config::IndexedBodyData> body_data);
    void make_shadow_scene();
};
