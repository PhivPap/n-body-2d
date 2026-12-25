#include "Graphics/Marks.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string_view>

#include "Constants/Constants.hpp"
#include "Panel/InspectorPanel.hpp"
#include "Render/Colors.hpp"
#include "Ui/Ui.hpp"
#include "Ui/Widgets.hpp"
#include "imgui_internal.h"


namespace {
// Named bodies' markers: points as wide as their texture coordinate's x, drawn as circles
constexpr std::string_view marker_vertex_shader = R"glsl(
#version 130
void main() {
    gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
    gl_PointSize = gl_MultiTexCoord0.x;  // the marker's diameter in pixels
    gl_FrontColor = gl_Color;
}
)glsl";
constexpr std::string_view marker_fragment_shader = R"glsl(
#version 130
void main() {
    if (length(gl_PointCoord - vec2(0.5, 0.5)) > 0.5) discard;  // circle
    gl_FragColor = gl_Color;
}
)glsl";
}  // namespace


Marks::Marks(const Bodies& bodies, const Scene& scene, const RenderGroups& groups,
        NamedBodies& named_bodies, const Options& options)
        : bodies(bodies), scene(scene), groups(groups), named_bodies(named_bodies),
          options(options) {
    if (!marker_shader.loadFromMemory(marker_vertex_shader, marker_fragment_shader)) {
        throw std::runtime_error("Failed to load shaders");
    }
}

// The named bodies hidden behind discs, or with the eye inside them, and how far right of their
// centres their own discs reach: their markers give way to discs as wide, their labels go right
// of them, and hidden ones have neither (NamedBodies::set_discs())
void Marks::hide_behind_discs() {
    const std::vector<uint32_t>& named = named_bodies.indices();
    const std::span<const Disc::Disc> discs = scene.discs();
    hidden.assign(named.size(), 0);
    disc_reach.assign(named.size(), 0.f);
    for (const Disc::Disc& disc : discs) {
        if (const std::optional<uint32_t> rank = named_bodies.rank(disc.index)) {
            disc_reach[*rank] =
                    static_cast<float>(disc.hi.x - scene.vertices()[disc.index].position.x);
        }
    }
    for (size_t rank = 0; rank < named.size() && !discs.empty(); rank++) {
        const Vec c = scene.projection().to_camera(scene.positions()[named[rank]]);
        hidden[rank] = std::any_of(discs.begin(), discs.end(), [&](const Disc::Disc& disc) {
            return disc.index != named[rank] && Disc::hides(disc, scene.projection(), c);
        });
    }
    for (size_t k = 0; k < scene.sized().size(); k++) {
        if (scene.look(k) == Disc::Look::INSIDE) {
            if (const std::optional<uint32_t> rank = named_bodies.rank(scene.sized()[k].index)) {
                hidden[*rank] = 1;
            }
        }
    }
    named_bodies.set_discs(hidden, disc_reach);
}

// Markers wear their bodies' colours at full brightness: their group's, the ramp's at their speed
// or their velocity along the line of sight (read with their positions), or white
void Marks::update_colors(const VelocityColors& velocity_colors) {
    using namespace Constants::Graphics;
    using ColorMode = Config::Graphics::ColorMode;
    const std::vector<uint32_t>& named = named_bodies.indices();
    colors.assign(named.size(), NAMED_BODY_COLOR);
    colored = options.color_mode;
    for (size_t rank = 0; rank < named.size(); rank++) {
        const uint32_t index = named[rank];
        const Vec v = scene.velocities()[index] - velocity_colors.reference();
        if (colored == ColorMode::GROUPS) {
            const RenderGroup& group = groups.groups()[groups.of_body()[index]];
            colors[rank] = Colors::display_hue(Colors::to_linear(group.color));
        }
        else if (colored == ColorMode::SPEED) {
            const auto t = static_cast<float>(v.length() / velocity_colors.scale());
            colors[rank] = Colors::display_hue(Colors::ramp_linear(SPEED_STOPS, t));
        }
        else if (colored == ColorMode::DOPPLER) {
            const double receding =
                    v.dot(scene.projection().line_of_sight(scene.positions()[index]));
            const auto t = static_cast<float>(0.5 + 0.5 * receding / velocity_colors.scale());
            colors[rank] = Colors::display_hue(Colors::ramp_linear(DOPPLER_STOPS, t));
        }
    }
}

// Nearer markers over farther ones
void Marks::draw_named(sf::RenderTarget& target, const Selector& selector,
        const VelocityColors& velocity_colors) {
    using ColorMode = Config::Graphics::ColorMode;
    if (colored != options.color_mode || colored == ColorMode::SPEED
            || colored == ColorMode::DOPPLER) {
        update_colors(velocity_colors);
    }
    const float base_px = options.body_diameter_px;
    const std::vector<uint32_t>& named = named_bodies.indices();
    depths.resize(named.size());
    for (size_t rank = 0; rank < named.size(); rank++) {
        depths[rank] = scene.projection().to_camera(scene.positions()[named[rank]]).z;
    }
    named_bodies.draw_markers(target, marker_shader, scene.vertices(), base_px,
            options.mass_sizes, colors, depths, selector.selection_mask(),
            options.selection_highlight);
    if (options.labels) {
        // A selected body that isn't named has a label too, unless a body hides it
        std::optional<uint32_t> selected = selector.selected_body();
        if (selected && !named_bodies.rank(*selected)
                && scene.hides(scene.positions()[*selected], selected)) {
            selected = std::nullopt;
        }
        named_bodies.draw_labels(target, scene.vertices(), base_px, options.mass_sizes, selected,
                selector.selection_mask(), options.selection_highlight);
    }
}

void Marks::draw_box(sf::RenderTarget& target, sf::FloatRect box) const {
    sf::RectangleShape shape(box.size);
    shape.setPosition(box.position);
    shape.setFillColor(sf::Color(255, 0, 0, 64));
    shape.setOutlineColor(Constants::Graphics::SELECT_COLOR);
    shape.setOutlineThickness(1.f);
    target.draw(shape);
}

// In front of the near plane, hidden by no body, and on screen
void Marks::draw_centre_of_mass(sf::RenderTarget& target, Vec position) const {
    if (!scene.projection().in_front(position) || scene.hides(position)) {
        return;
    }
    const Vec at = scene.projection().to_window(position);
    const float radius = options.body_diameter_px / 2.0f + 2.0f;
    const sf::Vector2<double> window_size = scene.window_size();
    if (at.x >= -radius && at.x <= window_size.x + radius && at.y >= -radius
            && at.y <= window_size.y + radius) {
        sf::CircleShape marker(radius);
        marker.setOrigin({radius, radius});
        marker.setPosition({static_cast<float>(at.x), static_cast<float>(at.y)});
        marker.setFillColor(sf::Color(0, 255, 0, 255));
        target.draw(marker);
    }
}

// Around a disc's silhouette's bounds' circle
void Marks::draw_ring(sf::RenderTarget& target, uint32_t body) const {
    using namespace Constants::Graphics;
    const std::span<const Disc::Disc> discs = scene.discs();
    const auto disc = std::find_if(discs.begin(), discs.end(),
            [body](const Disc::Disc& disc) { return disc.index == body; });
    sf::Vector2f centre = scene.vertices()[body].position;
    float diameter = named_bodies.rank(body)
                             ? named_bodies.marker_diameter(body, options.body_diameter_px,
                                       options.mass_sizes)
                             : options.body_diameter_px;
    if (disc != discs.end()) {
        const sf::Vector2<double> half = 0.5 * (disc->hi - disc->lo);
        if (!std::isfinite(half.x + half.y)) {
            return;  // it reaches the eye's plane: no ring would go round it
        }
        centre = sf::Vector2f(0.5 * (disc->lo + disc->hi));
        diameter = std::max(diameter, 2.f * static_cast<float>(std::max(half.x, half.y)));
    }
    const float radius = diameter / 2.f + HOVER_MARGIN_PX;
    // A polygon of n corners is r (1 - cos(pi / n)), about r pi^2 / (2 n^2), from its circle
    const float corners = std::numbers::pi_v<float>
            * std::sqrt(radius / (2.f * HOVER_RING_ERROR_PX));
    sf::CircleShape ring(radius, static_cast<size_t>(std::clamp(corners, HOVER_RING_CORNERS.first,
            HOVER_RING_CORNERS.second)));
    ring.setOrigin({radius, radius});
    ring.setPosition(centre);
    ring.setFillColor(sf::Color::Transparent);
    ring.setOutlineColor(HOVER_COLOR);
    ring.setOutlineThickness(1.5f);
    target.draw(ring);
}

// Below right of the cursor, or left of it or above it if it doesn't fit there, by its size when
// it was last drawn
void Marks::draw_tooltip(uint32_t body, const std::optional<Orbit::BodyOrbit>& orbit,
        sf::Vector2f cursor, sf::Vector2f window_size) {
    using Constants::Graphics::TOOLTIP_OFFSET_PX;
    sf::Vector2f pos = cursor + sf::Vector2f(TOOLTIP_OFFSET_PX, TOOLTIP_OFFSET_PX);
    if (pos.x + tooltip_size.x > window_size.x) {
        pos.x = cursor.x - TOOLTIP_OFFSET_PX - tooltip_size.x;
    }
    if (pos.y + tooltip_size.y > window_size.y) {
        pos.y = cursor.y - TOOLTIP_OFFSET_PX - tooltip_size.y;
    }
    ImGui::SetNextWindowPos({std::round(pos.x), std::round(pos.y)});
    if (ImGui::Begin("##tooltip", nullptr, Ui::OVERLAY_FLAGS | ImGuiWindowFlags_AlwaysAutoResize)) {
        // Over the panels, also those first shown after it
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        Ui::text(bodies.id(body), Ui::fonts().title, Constants::Ui::TEXT);
        if (Ui::begin_rows("##tooltip")) {
            Ui::row("Mass", InspectorFormat::mass(bodies.mass(body)));
            if (orbit) {
                Ui::row("Orbits", InspectorFormat::attractor(bodies.id(orbit->attractor.primary),
                                          orbit->attractor.inner_count));
                Ui::row("Distance", InspectorFormat::distance(orbit->elements.distance));
                Ui::row("Rel. speed", InspectorFormat::speed(orbit->elements.speed));
            }
            else {
                Ui::row("Speed", InspectorFormat::speed(bodies.vel(body).length()));
            }
            Ui::end_rows();
        }
    }
    tooltip_size = ImGui::GetWindowSize();
    ImGui::End();
}
