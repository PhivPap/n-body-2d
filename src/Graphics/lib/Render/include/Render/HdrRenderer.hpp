#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Camera/Projection.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Render/Disc.hpp"
#include "Render/Lighting.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/Shadow.hpp"
#include "SFML/Graphics.hpp"


// Speed and Doppler: each body's velocity relative to `reference` into its vertex's texture
// coordinates (m/s), as the deposit shader reads them: its speed into x, or with `line_of_sight`
// its velocity along the line of sight at its position (Projection::line_of_sight()) into y,
// positive receding. Each in a vectorized loop that reads only what it needs: `positions` only
// for the line of sight in perspective (at 1M bodies, writing both took 0.71 ms, the speed alone
// 0.38 and the line of sight 0.59).
void write_velocities(sf::VertexArray& bodies, const Projection& projection,
        const sf::Vector3<double>* positions, const sf::Vector3<double>* velocities,
        sf::Vector3<double> reference, bool line_of_sight);

// Trail segments for the bodies of drawn groups (`group_visible`, by group index) that moved
// SEGMENT_MIN_PX to SEGMENT_MAX_PX since their `previous` positions, both ends within
// SEGMENT_GUARD_PX of the window's origin, and not drawn at their real size (BodyVertex::DISC: the
// phosphor keeps their discs): lines appended to `segments`, both ends with the body's colour and
// texture coordinates. `previous` then holds every body's position, hidden ones included, so a
// group shown again draws no line across where it went meanwhile.
void append_trail_segments(const sf::VertexArray& bodies,
        const std::array<uint8_t, 256>& group_visible, std::vector<sf::Vector2f>& previous,
        sf::VertexArray& segments);

// The VELOCITY_SCALE_QUANTILE of the speeds (with `line_of_sight`, of the line-of-sight speeds) in
// the texture coordinates of up to VELOCITY_SCALE_SAMPLES bodies spread evenly over the indices,
// of those drawn (`group_visible`, by group) inside the window; nullopt with fewer than
// VELOCITY_SCALE_MIN_SAMPLES, or than all of the bodies if there are fewer. `samples`: scratch
// space.
std::optional<float> velocity_quantile(const sf::VertexArray& bodies,
        const std::vector<uint8_t>& group_visible, sf::Vector2f window_size, bool line_of_sight,
        std::vector<float>& samples);

// The bodies as light, all on the GPU: added up in float buffers (a body is a 2x2 tent splat, or
// a disc when drawn bigger), measured for the auto exposure, kept as phosphor trails and tone
// mapped onto the window, with a glow (bloom) around the brightest light. The exposure is only
// read back when it is locked. While trails run, bodies that moved a pixel or more also sweep
// their light along the line from where they were (a geometry shader: OpenGL 3.2), so that their
// trails are as wide as they are and continuous at any speed. World trails (WorldTrails), which
// survive the camera's moves, are drawn anew every frame from their segments, as wide, at their
// ages' share of their light, and shown with the phosphor's, the brighter of each. Bodies at
// their real size (Disc.hpp) are opaque discs of light: the nearest of each pixel hides what is
// behind it (other discs, bodies, trail segments and world trails, by their depth codes) by as
// much as it covers the pixel, and so it hides what is drawn on the window under the light (the
// grid) and over it (draw_lines(): orbits), lit or not.
class HdrRenderer {
public:
    // How a frame is drawn
    struct Frame {
        Config::Graphics::ColorMode color_mode;
        uint8_t body_diameter_px;
        double trails_fade_s;               // 0: no trails
        bool paused;                        // trails freeze, no segments
        double frame_time_s;                // wall time since the previous frame, capped
        float velocity_scale;               // m/s, Speed and Doppler
        double exposure_ev;
        std::optional<float> locked_white;  // bodies/px while the exposure is locked
        float stretch;                      // faint light lifted: the curve's softening over it
        bool bloom;
        float depth_cue = 0.f;              // k: CUE_DEPTH_EXPONENT, 0 in orthographic
        // The light in absolute terms over this frame's, relative to the camera's target (Cue.hpp):
        // the auto exposure's memory and floor, and a locked white point given in absolute terms,
        // are in absolute terms, so that zooming alone changes no body's light
        double exposure_gain = 1.0;
        // The stars that light the lit discs (Disc::append()): their camera coordinates and radii
        // over d_t (Lighting.hpp)
        int light_count = 0;
        std::array<sf::Glsl::Vec4, Lighting::LIGHTS_MAX> lights{};
        // A scene lit by stars, whose light is reflected (the exposure reaches as far down as
        // with discs), and its stars, which it doesn't meter: circles in window pixels (y down)
        bool reflected = false;
        int unmetered_count = 0;
        std::array<sf::Glsl::Vec3, Lighting::UNMETERED_MAX> unmetered{};
        // How far the white point goes, in log space, from that of all the light up to that of
        // the light on discs (ToneMath::disc_white_share() of the largest one it meters): 0, not
        // at all
        float disc_white_share = 0.f;
    };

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
    // Cue.hpp); with trails, the world trails' `world_segments` too (WorldTrails::segments());
    // and `discs`, the bodies at their real size (Disc::append(): with them, every depth code is
    // this frame's).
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
    // the last frame showed, as read_pixels() gives it: the trails (alpha: their age, see the trail
    // shader), or without them the deposits (alpha: the selection's coverage)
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
    sf::RenderTexture deposits;                 // this frame's light
    sf::RenderTexture swept;                    // this frame's trail segments, which read it
    std::array<sf::RenderTexture, 2> trails;    // ping-pong: the previous frame's, this frame's
    sf::RenderTexture world_trails;             // with a depth buffer, see the segment shader
    // The nearest disc of each pixel, with a depth buffer: made with the first discs, see the disc
    // shader. Their data, a row each: Disc::Batch::data's and their sweeps (upload_discs()).
    sf::RenderTexture nearest_discs;
    sf::Texture disc_data;
    sf::Texture ring_data;                      // the rings' covered shares, a row each
    std::vector<sf::Glsl::Vec4> disc_texels;
    sf::RenderTexture blocks;                   // the deposits' brightest light per block
    sf::RenderTexture histogram;                // of the blocks' light, in log2 bins
    std::array<sf::RenderTexture, 2> exposure;  // 1x1, ping-pong: the auto white point
    // Bloom: the light above the threshold, at 1/2 to 1/2^BLOOM_LEVELS of the size, then each
    // level with the blurred smaller ones added
    std::array<sf::RenderTexture, Constants::Graphics::BLOOM_LEVELS> bloom_levels;
    uint32_t trail_index = 0;                   // the trail buffer last drawn
    uint32_t exposure_index = 0;
    sf::RenderTexture* image = &deposits;       // what the last frame showed
    sf::Shader* tonemap = nullptr;              // and the tonemap that shows it, see present()
    bool discs_shown = false;                   // the last frame had discs: nearest_discs is its
    bool trails_shown = false;                  // last frame
    bool trails_cleared = true;                 // the trails start anew
    bool snap_exposure = true;                  // the white point jumps to the measured one
    double exposure_gain = 1.0;                 // the last frame's
    float min_white = 0.f;                      // the auto white point's floor last set
    float white_quantile = 0.f;                 // the auto white point's quantile last set
    float disc_share = -1.f;                    // its share of the way to the discs' last set
    uint32_t frame_count = 0;                   // moves the dither
    std::array<uint8_t, 256> group_drawn{};     // per group index (any 8-bit one)
    std::vector<sf::Vector2f> previous;         // the bodies' positions last frame
    bool previous_valid = false;                // in this view, while trails run
    sf::VertexArray segments{sf::PrimitiveType::Lines};
    sf::VertexArray block_points{sf::PrimitiveType::Points};  // one per block, for the histogram
    // The light shaders: for bodies, as points; for Speed and Doppler; behind discs (DISCS);
    // likewise for trail segments, as lines, and world trails' segments; for discs, their trail
    // segments (sweeps), and the nearest disc's depth
    sf::Shader deposit_shader;
    sf::Shader velocity_deposit_shader;
    sf::Shader occluded_deposit_shader;
    sf::Shader occluded_velocity_deposit_shader;
    sf::Shader segment_shader;
    sf::Shader velocity_segment_shader;
    sf::Shader occluded_segment_shader;
    sf::Shader occluded_velocity_segment_shader;
    sf::Shader world_shader;
    sf::Shader velocity_world_shader;
    sf::Shader occluded_world_shader;
    sf::Shader occluded_velocity_world_shader;
    sf::Shader disc_shader;
    sf::Shader velocity_disc_shader;
    sf::Shader sweep_shader;
    sf::Shader velocity_sweep_shader;
    sf::Shader disc_depth_shader;
    sf::Shader trail_shader;
    // The exposure: the blocks' light, but for the stars of a lit scene, with the light on discs,
    // and both; its histogram and the white point, of all the light and with the discs' own
    std::array<sf::Shader, 4> reduce_shaders;
    std::array<sf::Shader, 2> histogram_shaders;
    std::array<sf::Shader, 2> white_shaders;
    // The tonemap: plain, with world trails, with discs (DISCS), and with both
    std::array<sf::Shader, 4> tonemap_shaders;
    sf::Shader bloom_prefilter_shader;
    sf::Shader bloom_down_shader;
    sf::Shader bloom_up_shader;
    sf::Shader line_shader;  // draw_lines()'s, behind discs

    std::array<sf::Shader*, 17> light_shaders();  // the seventeen above
    void upload_discs(const sf::VertexArray& bodies, const Disc::Batch& discs, const Frame& frame);
    void draw_disc_depths(const Disc::Batch& discs);
    static void set_lights(sf::Shader& shader, const Frame& frame);
    void draw_world_trails(const sf::VertexArray& world_segments, const Frame& frame,
            float ev_scale, bool discs);
    void update_segments(const sf::VertexArray& bodies, const Frame& frame);
    void draw_trails(const Frame& frame, float ev_scale);
    void measure_exposure(const Frame& frame, bool discs);
    void draw_bloom(float locked_white, float ev_scale);
};
