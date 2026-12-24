#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "Config/Config.hpp"
#include "Render/Lighting.hpp"
#include "SFML/Graphics/Glsl.hpp"


// How HdrRenderer draws a frame (HdrRenderer::Frame), which its passes take
struct HdrFrame {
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
    // the auto exposure's memory, and a locked white point given in absolute terms, are in
    // absolute terms, so that zooming alone changes no body's light
    double exposure_gain = 1.0;
    // The stars that light the lit discs (Disc::append()): their camera coordinates and radii
    // over d_t (Lighting.hpp)
    int light_count = 0;
    std::array<sf::Glsl::Vec4, Lighting::LIGHTS_MAX> lights{};
    // A scene lit by stars, whose light is reflected, and its stars, which the exposure
    // doesn't meter: circles in window pixels (y down)
    bool reflected = false;
    int unmetered_count = 0;
    std::array<sf::Glsl::Vec3, Lighting::UNMETERED_MAX> unmetered{};
    // How far the white point goes, in log space, from that of all the light up to that of
    // the light on discs (ToneMath::disc_white_share() of the largest one it meters): 0, not
    // at all
    float disc_white_share = 0.f;
};
