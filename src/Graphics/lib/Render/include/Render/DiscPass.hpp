#pragma once

#include <span>
#include <vector>

#include "Render/Disc.hpp"
#include "Render/HdrFrame.hpp"
#include "Render/LightShader.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/Shader.hpp"
#include "SFML/Graphics.hpp"


// The bodies at their real size (Disc.hpp), as opaque discs of light, ray cast by disc.frag: first
// the nearest disc of each pixel, which hides what is behind it from the passes that read it, then
// the discs' light, lit by the frame's stars and shadowed (Shadow.hpp), or glowing
class DiscPass {
public:
    DiscPass();
    void resize(sf::Vector2u size);  // the frames': their discs are gone until more are drawn
    void set_groups(std::span<const RenderGroup> groups);
    void set_rings(std::span<const float> covered);  // see HdrRenderer::set_rings()
    // Before the frame's first draw: uploads its discs' data and draws the nearest of each pixel
    void prepare(const Disc::Batch& discs, const HdrFrame& frame);
    // The prepared frame's discs, their light added to what `target` holds
    void draw(sf::RenderTarget& target, const Disc::Batch& discs) const;
    // The nearest disc of each pixel of the frame last prepared, if it had discs (shown()): its
    // depth's log2, its coverage and its index. The texture stays the same one.
    const sf::Texture& nearest() const;
    bool shown() const;
    std::vector<float> read_nearest(sf::IntRect rect);  // as read_pixels() gives it

private:
    // With a depth buffer: made with the first discs, in the frames' size
    sf::RenderTexture nearest_discs;
    sf::Vector2u size;
    bool discs_shown = false;            // the last frame had discs: nearest_discs is its
    sf::Texture disc_data;               // a row each (upload())
    sf::Texture ring_data;               // the rings' covered shares, a row each
    std::vector<sf::Glsl::Vec4> texels;  // disc_data's
    LightShader light_shader{{"deposit.vert", "disc.frag"}, nullptr, {"DISC"}};
    sf::Shader depth_shader = load_shader({"deposit.vert", "disc.frag"}, {"DISC", "DISC_DEPTH"});
    const sf::Shader* shader = nullptr;  // the prepared frame's, of `light_shader`

    void upload(const Disc::Batch& discs);
};
