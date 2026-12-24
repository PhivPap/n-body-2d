#include "Render/LightShader.hpp"

#include <algorithm>
#include <iterator>

#include "Constants/Constants.hpp"
#include "Render/Colors.hpp"


namespace {
// A ramp's stops as the shaders take them: linear, padded to MAX_RAMP_STOPS
std::vector<sf::Glsl::Vec3> linear_stops(std::span<const sf::Color> stops) {
    std::vector<sf::Glsl::Vec3> linear(Constants::Graphics::MAX_RAMP_STOPS);
    std::transform(stops.begin(), stops.end(), linear.begin(), [](sf::Color color) {
        return Colors::to_linear(color);
    });
    return linear;
}
}  // namespace


LightShader::LightShader(const std::vector<std::string_view>& files,
        const sf::Texture* nearest_discs, const std::vector<std::string_view>& always)
        : ShaderVariants(files,
                  nearest_discs ? std::vector<std::string_view>{"VELOCITY", "DISCS"}
                                : std::vector<std::string_view>{"VELOCITY"},
                  always) {
    using namespace Constants::Graphics;
    const auto speed_stops = linear_stops(SPEED_STOPS);
    const auto doppler_stops = linear_stops(DOPPLER_STOPS);
    for (sf::Shader* shader : with(VELOCITY)) {
        shader->setUniformArray("speed_stops", speed_stops.data(), speed_stops.size());
        shader->setUniform("speed_stop_count", static_cast<int>(std::size(SPEED_STOPS)));
        shader->setUniformArray("doppler_stops", doppler_stops.data(), doppler_stops.size());
        shader->setUniform("doppler_stop_count", static_cast<int>(std::size(DOPPLER_STOPS)));
    }
    if (nearest_discs) {  // discs keep their colours
        const sf::Glsl::Vec3 select_color =
                Colors::unit_luminance(Colors::to_linear(SELECT_COLOR));
        for (sf::Shader& shader : *this) {
            shader.setUniform("select_color", select_color);
        }
        for (sf::Shader* shader : with(DISCS)) {
            shader->setUniform("nearest", *nearest_discs);
        }
    }
}

void LightShader::set_groups(std::span<const RenderGroup> groups) {
    const std::vector<sf::Glsl::Vec4> table = style_table(groups);
    for (sf::Shader& shader : *this) {
        shader.setUniformArray("group_style", table.data(), table.size());
    }
}

sf::Shader& LightShader::prepare(const HdrFrame& frame, bool discs) {
    using ColorMode = Config::Graphics::ColorMode;
    const bool velocities =
            frame.color_mode == ColorMode::SPEED || frame.color_mode == ColorMode::DOPPLER;
    sf::Shader& shader = (*this)[(velocities ? VELOCITY : 0) + (discs ? DISCS : 0)];
    shader.setUniform("color_mode", static_cast<int>(frame.color_mode));
    if (velocities) {
        shader.setUniform("velocity_scale",
                std::max(frame.velocity_scale,
                        static_cast<float>(Constants::Graphics::VELOCITY_SCALE_MIN)));
    }
    shader.setUniform("depth_cue", frame.depth_cue);
    return shader;
}

void set_splats(sf::Shader& shader, const HdrFrame& frame) {
    // A tent of 2x2 pixels for bodies 1 px wide, else a disc
    shader.setUniform("kernel", frame.body_diameter_px <= 1 ? 1 : 2);
    shader.setUniform("body_diameter", static_cast<float>(frame.body_diameter_px));
}
