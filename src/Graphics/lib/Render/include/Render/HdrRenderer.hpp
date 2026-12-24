#pragma once

#include <span>
#include <vector>

#include "Camera/Projection.hpp"
#include "Render/BloomPass.hpp"
#include "Render/BodyVertices.hpp"
#include "Render/Disc.hpp"
#include "Render/DiscPass.hpp"
#include "Render/ExposurePass.hpp"
#include "Render/HdrFrame.hpp"
#include "Render/LightShader.hpp"
#include "Render/LinePass.hpp"
#include "Render/PhosphorPass.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/TonemapPass.hpp"
#include "Render/WorldTrailPass.hpp"
#include "SFML/Graphics.hpp"


// The bodies as light, all on the GPU: added up in float buffers (a body is a 2x2 tent splat, or
// a disc when drawn bigger), measured for the auto exposure, kept as phosphor trails and tone
// mapped onto the window, with a glow (bloom) around the brightest light. The exposure is only
// read back when it is locked. While trails run, bodies that moved a pixel or more also sweep
// their light along the line from where they were (a geometry shader: OpenGL 3.2), so that their
// trails are as wide as they are and continuous at any speed. World trails (WorldTrails), the only
// ones of the bodies with a radius, whose light the phosphor leaves out, and which stand in for
// others' as the camera moves, are drawn anew every frame from their segments, at their ages'
// share of their light, and shown with the phosphor's, the brighter of each. Bodies at
// their real size (Disc.hpp) are opaque discs of light: the nearest of each pixel hides what is
// behind it (other discs, bodies, trail segments and world trails, by their depth codes) by as
// much as it covers the pixel, and so it hides what is drawn on the window under the light (the
// grid) and over it (draw_lines(): orbits), lit or not. Each of these steps is a pass, a class of
// its own with its shaders and buffers; this one orders them.
class HdrRenderer {
public:
    using Frame = HdrFrame;  // how a frame is drawn

    // Throws std::runtime_error without float render targets or geometry shaders
    explicit HdrRenderer(sf::Vector2u size);
    // Also clears the trails and snaps the exposure; ignores a zero size (minimized)
    void resize(sf::Vector2u size);
    void reset_trails();  // and the next frame draws no trail segments
    void set_groups(std::span<const RenderGroup> groups);  // the light shaders' style table
    // The rings whose shadows the lit discs take (Disc::Batch::shadows): their covered shares, as
    // Shadow::Scene::ring_texels() gives them
    void set_rings(std::span<const float> covered);
    // A frame's light, in the renderer's buffers. `bodies`: points at window positions, encoded
    // as BodyVertex describes (their depth codes this frame's view's, at `frame.depth_cue`'s k:
    // Cue.hpp), of which those flagged as having a radius (BodyVertex::SIZED) aren't drawn; with
    // trails, the world trails' `world_segments` too (WorldTrails::segments()); and `discs`, the
    // bodies with a radius, as points and at their real size (Disc::append(): with discs, every
    // depth code is this frame's).
    void render(const sf::VertexArray& bodies, const Frame& frame,
            const sf::VertexArray& world_segments, const Disc::Batch& discs);
    // The nearest disc of each pixel of the frame last rendered, for what is drawn behind the
    // discs on the window (the grid): its depth's log2, its coverage and its index, as the disc
    // shader writes them; none if the frame had no discs
    const sf::Texture* disc_cover() const;
    // The frame last rendered, as light over `window` (the grid), which it covers as much as it
    // is bright
    void present(sf::RenderTarget& window);
    // Both: a frame's light over `window`
    void draw(sf::RenderTarget& window, const sf::VertexArray& bodies, const Frame& frame,
            const sf::VertexArray& world_segments, const Disc::Batch& discs);
    void draw(sf::RenderTarget& window, const sf::VertexArray& bodies, const Frame& frame,
            const sf::VertexArray& world_segments);
    void draw(sf::RenderTarget& window, const sf::VertexArray& bodies, const Frame& frame);
    // Lines over the image, in their vertices' colours, hidden behind the discs of the frame last
    // rendered by as much as those cover their pixels. Each vertex's texture coordinate x holds
    // its depth's code, which varies linearly along a line on screen: in perspective d_t over its
    // depth along the view's axis, in orthographic its depth behind the discs' front plane over
    // d_t (Cue::Depth's; Orbit::DepthCode writes them). `projection`: the frame's.
    void draw_lines(sf::RenderTarget& window, const sf::VertexArray& lines,
            const Projection& projection);
    // Read back, which stalls: the auto white point (bodies/px), and a rectangle of the HDR image
    // the last frame showed, as read_pixels() gives it: the phosphor's trails (alpha: their age,
    // see the trail shader), or without trails the deposits (alpha: the selection's coverage)
    float read_white_point();
    std::vector<float> read_image(sf::IntRect rect);
    // The last frame's bloom at half resolution, read back likewise: what the tone curve adds,
    // times BLOOM_STRENGTH
    std::vector<float> read_bloom(sf::IntRect rect);
    // The last world trails drawn, read back likewise: their light as shown (alpha: the
    // selection's share of its level)
    std::vector<float> read_world_trails(sf::IntRect rect);
    // The last discs' nearest of each pixel, read back likewise: its depth's log2, its coverage
    // (0: none) and index
    std::vector<float> read_nearest_discs(sf::IntRect rect);

private:
    // The buffers that several passes draw onto; the others are their passes'
    sf::RenderTexture deposits;            // this frame's light
    // This frame's trail segments, then the light of the bodies with a radius
    sf::RenderTexture swept;
    sf::RenderTexture* image = &deposits;  // what the last frame showed
    DiscPass disc_pass;
    LightShader points{{"deposit.vert", "deposit.frag"}, &disc_pass.nearest()};
    ExposurePass exposure{disc_pass.nearest()};
    PhosphorPass phosphor{deposits.getTexture(), swept.getTexture(), disc_pass.nearest()};
    WorldTrailPass world_trails{disc_pass.nearest()};
    BloomPass bloom;
    TonemapPass tonemap{{.deposits = deposits.getTexture(), .sized = swept.getTexture(),
            .world_trails = world_trails.image().getTexture(),
            .nearest_discs = disc_pass.nearest(), .bloom = bloom.glow().getTexture()}};
    LinePass line_pass{disc_pass.nearest()};
};
