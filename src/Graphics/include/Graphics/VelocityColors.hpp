#pragma once

#include <optional>
#include <vector>

#include "Body/Body.hpp"
#include "Constants/Constants.hpp"
#include "Graphics/Scene.hpp"
#include "Options/Options.hpp"
#include "RLCaller/RLCaller.hpp"
#include "Render/RenderGroups.hpp"


// What the Speed and Doppler modes colour: velocities relative to what the camera follows, or else
// to the barycentre of all the bodies, up to a scale measured on screen
class VelocityColors {
public:
    using Vec = Projection::Vec;

    VelocityColors(const Bodies& bodies, const Options& options);

    // The mode changed: they measure the scale differently, and a new one starts with its own
    void restart();
    // The frame's, once the scene is projected: `followed`, the velocity of what the camera
    // follows. In their modes, the velocities go into the scene's vertices. Whether that is a
    // mode's first scale.
    bool update(Scene& scene, const RenderGroups& groups, const std::optional<Vec>& followed,
            double time_s);
    Vec reference() const;  // in any mode
    float scale() const;    // the velocity of the last colour [m/s]

private:
    const Bodies& bodies;
    const Options& options;
    Vec barycentre{};
    Vec reference_{};
    float scale_ = 1.f;
    bool known = false;       // the scale, of this mode
    double measured_s = 0.0;  // when it was, last
    RateLimiter rate_limiter{Constants::Graphics::VELOCITY_SCALE_UPDATE_TIMER};
    std::vector<float> samples;
};
