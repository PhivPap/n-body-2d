#include "Simulation/BarnesHutCuda.hpp"

#include <limits>


BarnesHutCuda::BarnesHutCuda(const Config::Simulation& sim_cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data)
        : Simulation(sim_cfg, bodies, body_data), n(static_cast<uint32_t>(bodies.n)),
          inv_theta_sq(sim_cfg.theta > 0.0 ? 1.0 / (sim_cfg.theta * sim_cfg.theta)
                                           : std::numeric_limits<double>::max()) {
    // The tree refers to bodies by 32-bit signed indices
    if (bodies.n > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
        throw std::runtime_error("Too many bodies for Barnes-Hut GPU");
    if (!extra_sources.empty())
        throw std::runtime_error("Barnes-Hut GPU doesn't simulate relativistic or oblate bodies");
    try {
        init_device_resources();
    }
    catch (...) {
        release_device_resources();
        throw;
    }
}

BarnesHutCuda::~BarnesHutCuda() {
    if (get_state() == State::RUNNING) {
        pause();
    }
    release_device_resources();
}
