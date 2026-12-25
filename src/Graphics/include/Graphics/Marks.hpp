#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "Body/Body.hpp"
#include "Config/Config.hpp"
#include "Graphics/Scene.hpp"
#include "Graphics/VelocityColors.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Options/Options.hpp"
#include "Orbit/Orbit.hpp"
#include "Render/RenderGroups.hpp"
#include "SFML/Graphics.hpp"
#include "Selector/Selector.hpp"


// What is drawn over the bodies' light to tell them apart: the named ones' markers and labels, the
// selection's box and centre of mass, and a ring and a tooltip for the body under the cursor
class Marks {
public:
    using Vec = Projection::Vec;

    // Throws std::runtime_error without its shader
    Marks(const Bodies& bodies, const Scene& scene, const RenderGroups& groups,
            NamedBodies& named_bodies, const Options& options);

    // Once the scene is projected: the named bodies that its discs hide have no marker and no
    // label, nor does Picker find them by one
    void hide_behind_discs();
    // Markers above the trails, so that big bodies don't paint wide trails, then labels
    void draw_named(sf::RenderTarget& target, const Selector& selector,
            const VelocityColors& velocity_colors);
    void draw_box(sf::RenderTarget& target, sf::FloatRect box) const;
    void draw_centre_of_mass(sf::RenderTarget& target, Vec position) const;  // unless it is hidden
    // Around a body's marker, or its splat, or its disc
    void draw_ring(sf::RenderTarget& target, uint32_t body) const;
    // A body's id, its mass, and what it orbits or else its speed, next to the cursor: a window
    // of Dear ImGui, over the panels
    void draw_tooltip(uint32_t body, const std::optional<Orbit::BodyOrbit>& orbit,
            sf::Vector2f cursor, sf::Vector2f window_size);

private:
    const Bodies& bodies;
    const Scene& scene;
    const RenderGroups& groups;
    NamedBodies& named_bodies;
    const Options& options;
    sf::Shader marker_shader;
    // Per named body
    std::vector<uint8_t> hidden;    // behind a disc
    std::vector<float> disc_reach;  // how far right of its centre its own disc reaches
    std::vector<double> depths;     // along the view's axis
    std::vector<sf::Color> colors;  // of the mode `colored`
    std::optional<Config::Graphics::ColorMode> colored{};
    sf::Vector2f tooltip_size{};  // when it was last drawn

    void update_colors(const VelocityColors& velocity_colors);
};
