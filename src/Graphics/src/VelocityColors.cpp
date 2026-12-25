#include "Graphics/VelocityColors.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <numeric>

#include "Orbit/Orbit.hpp"
#include "Render/BodyVertices.hpp"
#include "Render/ToneMath.hpp"


VelocityColors::VelocityColors(const Bodies& bodies, const Options& options)
        : bodies(bodies), options(options) {
    if (bodies.n > 0) {
        std::vector<uint32_t> all(bodies.n);
        std::iota(all.begin(), all.end(), 0u);
        barycentre = Orbit::barycentre(all, bodies.mass_data(), bodies.pos_data(),
                bodies.vel_data()).vel;
    }
    reference_ = barycentre;
}

void VelocityColors::restart() {
    known = false;
}

// The velocities are read live, like the positions, in a loop of their own so that the scene's
// pass (Scene::project()) stays vectorized. The scale is that of the drawn bodies on screen,
// followed in log space. Too few of them keep the old one.
bool VelocityColors::update(Scene& scene, const RenderGroups& groups,
        const std::optional<Vec>& followed, double time_s) {
    using namespace Constants::Graphics;
    using ColorMode = Config::Graphics::ColorMode;
    reference_ = followed.value_or(barycentre);
    const bool doppler = options.color_mode == ColorMode::DOPPLER;
    if (!doppler && options.color_mode != ColorMode::SPEED) {
        return false;
    }
    write_velocities(scene.vertices(), scene.projection(), scene.positions().data(),
            bodies.vel_data(), reference_, doppler);
    // At once in a new mode, so that it doesn't start with another mode's scale
    if (known && !rate_limiter.due(time_s)) {
        return false;
    }
    const std::optional<float> measured = velocity_quantile(scene.vertices(),
            groups.visibility(), sf::Vector2f(scene.window_size()), doppler, samples);
    if (!measured) {
        return false;
    }
    const double scale = std::max<double>(*measured, VELOCITY_SCALE_MIN);
    const double elapsed_s = time_s - measured_s;
    measured_s = time_s;
    if (known) {
        scale_ = static_cast<float>(ToneMath::smoothed(scale_, scale, elapsed_s,
                std::chrono::duration<double>(VELOCITY_SCALE_ADAPT_TIME).count()));
        return false;
    }
    scale_ = static_cast<float>(scale);
    known = true;
    return true;
}

VelocityColors::Vec VelocityColors::reference() const {
    return reference_;
}

float VelocityColors::scale() const {
    return scale_;
}
