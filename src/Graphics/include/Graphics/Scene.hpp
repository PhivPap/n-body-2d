#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Body/Body.hpp"
#include "Camera/Camera.hpp"
#include "Camera/Projection.hpp"
#include "Config/Config.hpp"
#include "Graphics/Sunlight.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Options/Options.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "Render/HdrFrame.hpp"
#include "Render/RenderGroups.hpp"
#include "SFML/Graphics/VertexArray.hpp"


// The bodies as a frame shows them: where they are, copied while the simulation goes on, and in
// the window, as the renderer's vertices (BodyVertex) and, those with a radius that are big enough
// on screen, as discs (Disc.hpp), with their light. So it also tells what is where in the window,
// and what hides what.
class Scene {
public:
    using Vec = Projection::Vec;

    // The bodies with a radius are those that the Bodies section (`body_data`) gives one, and the
    // named ones with a mass, from it (BodyRadius.hpp). `bodies`, `groups` and `options` must
    // outlive the scene.
    Scene(const Bodies& bodies, std::span<const Config::IndexedBodyData> body_data,
            const NamedBodies& named_bodies, const RenderGroups& groups,
            const Config::Graphics& cfg, const Options& options);
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // The frame's copies: every body's position, and right after them the velocities of `needed`;
    // and another body's velocity, which turned out to be needed too
    void copy(std::span<const uint32_t> needed);
    void copy_velocity(uint32_t body);
    const std::vector<Vec>& positions() const;
    const std::vector<Vec>& velocities() const;  // as of the frames that they were copied in

    // Where the bodies are in the window through `camera`, and how they show there, until the
    // next call. Returns the heaviest body near the `cursor`, if there is one, as heaviest_near()
    // finds it.
    std::optional<uint32_t> project(const Camera& camera, std::optional<sf::Vector2f> cursor);
    const Projection& projection() const;
    sf::Vector2<double> window_size() const;
    const Cue::Depth& depth() const;  // the depth codes of the vertices, and what goes with them
    std::span<const Disc::Disc> discs() const;
    // What decides which bodies are drawn at their real size: the projection and the splats
    Disc::View disc_view() const;
    // The Selector writes who is highlighted into them, and VelocityColors the velocities
    sf::VertexArray& vertices();
    const sf::VertexArray& vertices() const;

    // The bodies with a radius, by index, and how each looks; the radius of any body, 0 without
    std::span<const Cue::SizedBody> sized() const;
    Disc::Look look(size_t rank) const;
    double radius(uint32_t body) const;
    // Of the sphere around `centre` that holds the bodies `of`, with their own radii [m]
    double bounding_radius(std::span<const uint32_t> of, Vec centre) const;

    // What is where in the window, as last projected.
    // The disc nearest along the line of sight through `point`, and how far along it
    // (Disc::distance())
    struct DiscHit {
        size_t disc;
        double distance;
    };
    std::optional<DiscHit> disc_at(sf::Vector2f point) const;
    // Whether a body is farther along the line of sight than where it meets the disc it hit
    bool behind(const DiscHit& hit, uint32_t body) const;
    // Whether the eye is inside a body with a radius, which then shows nothing of itself: neither
    // its disc nor its point, its marker or its label, and nothing to hover or click
    bool eye_inside(uint32_t body) const;
    // Whether a body at its real size hides a position: behind its disc's sphere's near surface or
    // inside it (but the disc of the body `except`, whose own position it is), or inside a body
    // that the eye is inside too
    bool hides(Vec position, std::optional<uint32_t> except = std::nullopt) const;
    // The heaviest of the bodies drawn that are within the hover radius of `point`
    // (HOVER_RADIUS_PX, more around bodies drawn bigger) and not behind a disc there: every body
    // searched
    std::optional<uint32_t> heaviest_near(sf::Vector2f point) const;

    // For the renderer: the bodies with a radius, and the frame's light on them; and the rings
    // whose shadows discs take, once they were measured, and each time they are anew
    const Disc::Batch& batch();
    void light(HdrFrame& frame) const;
    std::optional<std::vector<float>> take_rings();
    bool lit() const;        // the stars light it
    bool has_stars() const;

private:
    const Bodies& bodies;
    const RenderGroups& groups;
    const Options& options;
    const double start_distance_m;  // the camera's, in the config
    std::vector<Vec> positions_, velocities_;
    sf::VertexArray vertices_;
    const std::vector<Cue::SizedBody> sized_;
    std::vector<Disc::Look> looks;
    Sunlight sunlight;
    // The frame's
    Projection projection_{};
    sf::Vector2<double> window_size_{};
    double light_distance_m = 0.0;  // which the light is relative to, d_t (Cue.hpp)
    Cue::Depth depth_{};
    std::vector<Disc::Disc> discs_;
    std::vector<size_t> disc_ranks;  // by disc: its body's rank in `sized_`
    Disc::Batch batch_;

    float hover_radius() const;
    void update_discs();
    std::optional<uint32_t> project_vertices(std::optional<sf::Vector2f> cursor);
    void update_sized_vertices();
    void leave_out_stars(HdrFrame& frame) const;
};
