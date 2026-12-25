#include "Graphics/Orbits.hpp"

#include <cmath>
#include <numbers>

#include "Text/Text.hpp"


Orbits::Orbits(const Bodies& bodies, std::span<const Config::IndexedBodyData> body_data,
        const NamedBodies& named_bodies, const Scene& scene, const Options& options)
        : bodies(bodies), named_bodies(named_bodies), scene(scene), options(options),
          poles(named_bodies.indices().size()), primaries(named_bodies.indices().size(), -1),
          apsis_label(Text::font(), "", Constants::Graphics::APSIS_CHARACTER_SIZE) {
    for (const Config::IndexedBodyData& entry : body_data) {
        const auto rank = named_bodies.rank(static_cast<uint32_t>(entry.index));
        if (entry.data.pole && rank) {
            poles[*rank] = *entry.data.pole;
        }
    }
    constexpr float radius = Constants::Graphics::APSIS_MARKER_RADIUS_PX;
    apsis_marker.setOrigin({radius, radius});
    apsis_marker.setFillColor(Constants::Graphics::ORBIT_COLOR);
    apsis_label.setFillColor(Constants::Graphics::ORBIT_COLOR);
}

// Only a single body's orbit: bodies selected together may be far apart
void Orbits::update(std::optional<uint32_t> selected, double time_s) {
    this->time_s = time_s;
    selected_body = selected;
    selected_orbit = selected ? of(*selected) : std::nullopt;
}

const std::optional<Orbit::BodyOrbit>& Orbits::selected() const {
    return selected_orbit;
}

// Primaries change slowly, and are only found again while orbits are worked out
std::optional<Orbit::BodyOrbit> Orbits::of(uint32_t body) {
    if (primaries_rate_limiter.due(time_s)) {
        find_primaries();
    }
    return Orbit::body_orbit(body, named_bodies.rank(body), named_bodies.indices(), primaries,
            bodies.mass_data(), scene.positions().data(), scene.velocities().data(), poles);
}

const std::vector<int32_t>& Orbits::find_primaries() {
    primaries = Orbit::find_primaries(named_bodies.indices(), bodies.mass_data(),
            scene.positions().data());
    return primaries;
}

void Orbits::draw(sf::RenderTarget& target, HdrRenderer& renderer) {
    using namespace Constants::Graphics;
    const bool selection = options.selection_orbit && selected_orbit;
    if (options.named_orbits) {
        lines.clear();
        for (const uint32_t body : named_bodies.indices()) {
            if (selection && body == selected_body) {
                continue;  // in its own colour instead
            }
            if (const auto orbit = of(body)) {
                append(*orbit, NAMED_ORBIT_COLOR);
            }
        }
        renderer.draw_lines(target, lines, scene.projection());
    }
    if (!selection) {
        return;
    }
    lines.clear();
    if (append(*selected_orbit, ORBIT_COLOR)) {
        renderer.draw_lines(target, lines, scene.projection());
        draw_apsis(target, 0.0, "Pe");
        if (selected_orbit->elements.closed()) {
            draw_apsis(target, std::numbers::pi, "Ap");
        }
    }
}

// Appends an osculating orbit around its attractor's barycentre to the lines, dashed, unless it is
// too small to see at its focus's depth. It is traced in double precision and clipped to the
// window, so it stays exact at any zoom. Its dashes carry their depths as the frame's depth codes
// measure them, for the discs they pass behind (HdrRenderer::draw_lines()).
bool Orbits::append(const Orbit::BodyOrbit& orbit, sf::Color color) {
    using namespace Constants::Graphics;
    const Orbit::Elements& el = orbit.elements;
    const Projection& projection = scene.projection();
    if (Orbit::extent(el) * projection.scale_at(orbit.attractor.pos) < ORBIT_MIN_SIZE_PX) {
        return false;
    }
    segments.clear();
    Orbit::trace(el, orbit.attractor.pos, projection, sf::Vector2f(scene.window_size()), segments,
            ORBIT_TOLERANCE_PX, ORBIT_CLIP_MARGIN_PX);
    const Cue::Depth& codes = scene.depth();
    const Orbit::DepthCode depth{.perspective = !codes.orthographic,
            .scale = !codes.active        ? 0.0
                     : codes.orthographic ? codes.inverse_target
                                          : 1.0 / codes.inverse_target,
            .front_m = codes.front_m};
    Orbit::append_dashes(segments, ORBIT_DASH_PX, ORBIT_GAP_PX, color, lines, depth);
    return true;
}

// Unless a body hides it
void Orbits::draw_apsis(sf::RenderTarget& target, double true_anomaly, const char* name) {
    const Projection& projection = scene.projection();
    const Orbit::Vec apsis = selected_orbit->attractor.pos
                             + selected_orbit->elements.position_at(true_anomaly);
    const Orbit::Vec at = projection.to_window(apsis);
    const sf::Vector2<double> window_size = scene.window_size();
    if (projection.in_front(apsis) && at.x >= 0.0 && at.x <= window_size.x && at.y >= 0.0
            && at.y <= window_size.y && !scene.hides(apsis)) {
        const sf::Vector2f pos(static_cast<float>(at.x), static_cast<float>(at.y));
        apsis_marker.setPosition(pos);
        target.draw(apsis_marker);
        const sf::Vector2f label_pos = pos + Constants::Graphics::APSIS_LABEL_OFFSET_PX;
        apsis_label.setString(name);
        apsis_label.setPosition({std::round(label_pos.x), std::round(label_pos.y)});
        target.draw(apsis_label);
    }
}
