#pragma once

#include <array>
#include <cstdint>

#include "Render/HdrFrame.hpp"
#include "Render/Shader.hpp"
#include "SFML/Graphics.hpp"


// The auto exposure: the white point of a frame's light, all on the GPU, from the brightest light
// of its blocks (reduce.frag) by way of their histogram (histogram.vert), followed from the
// previous one (white.frag). It is only read back when it is locked.
class ExposurePass {
public:
    // `nearest_discs`: DiscPass::nearest(), which frames with discs read
    explicit ExposurePass(const sf::Texture& nearest_discs);
    void resize(sf::Vector2u size);  // the light's; the white point snaps to the next one measured
    // The white point of a frame's light (smooth: it is sampled between pixels), with `discs` or
    // without
    void measure(const sf::RenderTexture& light, const HdrFrame& frame, bool discs);
    // What a shader takes to know the frame's white point: the last one measured or the locked one,
    // under the frame's EV
    void set_white_point(sf::Shader& shader, const HdrFrame& frame) const;
    float read_white_point();  // bodies/px, which stalls

private:
    static constexpr size_t DISCS = 1, UNMETERED = 2;  // the shaders' options

    sf::RenderTexture blocks;     // the light's brightest per block
    sf::RenderTexture histogram;  // of the blocks' light, in log2 bins
    std::array<sf::RenderTexture, 2> white_points;  // 1x1, ping-pong
    uint32_t current = 0;         // the white point last measured
    bool snap = true;             // the white point jumps to the measured one
    double exposure_gain = 1.0;   // the last frame's
    float quantile = 0.f;         // the white point's last set
    float disc_share = -1.f;      // its share of the way to the discs' last set
    sf::VertexArray block_points{sf::PrimitiveType::Points};  // one per block, for the histogram
    // The blocks' light, with the light on discs (DISCS), but for the stars of a lit scene
    // (UNMETERED); its histogram and the white point, of all the light and with the discs' own
    // (DISCS)
    ShaderVariants reduce_shaders{{"reduce.frag"}, {"DISCS", "UNMETERED"}};
    ShaderVariants histogram_shaders{
            {"histogram_window.glsl", "histogram.vert", "histogram.frag"}, {"DISCS"}};
    ShaderVariants white_shaders{{"histogram_window.glsl", "white.frag"}, {"DISCS"}};

    void set_rescale(double rescale);
};
