#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Body/Body.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Graphics/Scene.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Options/Options.hpp"
#include "Orbit/Orbit.hpp"
#include "RLCaller/RLCaller.hpp"
#include "Render/HdrRenderer.hpp"
#include "SFML/Graphics.hpp"


// What orbits what: the orbits of the scene's named bodies, of a selected one and of any other,
// and their lines in the window
class Orbits {
public:
    // `body_data`: the entries of the Bodies section, for their poles
    Orbits(const Bodies& bodies, std::span<const Config::IndexedBodyData> body_data,
            const NamedBodies& named_bodies, const Scene& scene, const Options& options);

    // The frame's: the orbit of the body selected alone, if one is
    void update(std::optional<uint32_t> selected, double time_s);
    const std::optional<Orbit::BodyOrbit>& selected() const;
    // The orbit of a body whose velocity the scene has this frame, with its satellites
    std::optional<Orbit::BodyOrbit> of(uint32_t body);
    // The named bodies' primaries now, by rank (Orbit::find_primaries())
    const std::vector<int32_t>& find_primaries();
    // The named bodies' orbits, under the selected one's, with its apsides
    void draw(sf::RenderTarget& target, HdrRenderer& renderer);

private:
    const Bodies& bodies;
    const NamedBodies& named_bodies;
    const Scene& scene;
    const Options& options;
    std::vector<Orbit::Vec> poles;   // by rank, zero without one
    std::vector<int32_t> primaries;  // by rank, as last found: none until an orbit needs them
    RateLimiter primaries_rate_limiter{Constants::Graphics::PRIMARIES_UPDATE_TIMER};
    double time_s = 0.0;  // the frame's
    std::optional<uint32_t> selected_body{};
    std::optional<Orbit::BodyOrbit> selected_orbit{};
    // Segments and dashes, reused every frame
    std::vector<Orbit::Segment> segments;
    sf::VertexArray lines{sf::PrimitiveType::Lines};
    sf::CircleShape apsis_marker{Constants::Graphics::APSIS_MARKER_RADIUS_PX};
    sf::Text apsis_label;

    bool append(const Orbit::BodyOrbit& orbit, sf::Color color);
    void draw_apsis(sf::RenderTarget& target, double true_anomaly, const char* name);
};
