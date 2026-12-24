#include "Session/Session.hpp"

#include <cassert>
#include <map>
#include <string>
#include <system_error>

#include "InputOutput/InputOutput.hpp"
#include "Logger/Logger.hpp"
#include "Simulation/AllPairs.hpp"
#include "Simulation/BarnesHut.hpp"
#ifdef NBODY_CUDA
#include "Simulation/BarnesHutCuda.hpp"
#endif


namespace {
// The universe's output's path with the extension .bodies.json (output.csv: output.bodies.json)
fs::path body_data_outfile(const fs::path& universe_outfile) {
    return fs::path(universe_outfile).replace_extension(".bodies.json");
}

// Writes the session's Bodies section as it is now next to the universe's output, if any entry
// changed: the frames that turn with their bodies, the poles that precessed and the spin rates that
// tides changed. A run from both continues where this one ended. Otherwise one that an earlier run
// wrote there, which the output no longer goes with, is removed.
void write_body_data_now(const Session& session) {
    const std::vector<Config::IndexedBodyData> now = session.sim->body_data_now(session.body_data);
    std::map<std::string, Config::BodyData> body_data = session.cfg.body_data;
    bool changed = false;
    for (size_t k = 0; k < now.size(); k++) {
        const Config::BodyData& start = session.body_data[k].data;
        const Config::BodyData& end = now[k].data;
        changed |= end.pole != start.pole || end.prime_meridian != start.prime_meridian
                   || end.spin_rate_rad_s != start.spin_rate_rad_s;
        body_data[session.bodies.id(now[k].index)] = end;
    }
    const fs::path path = body_data_outfile(session.cfg.io.universe_outfile);
    if (changed) {
        Config::write_body_data(path, body_data);
        Log::info("Wrote the bodies' turned frames and precessed poles to `{}`", path.string());
    }
    else if (std::error_code error; fs::remove(path, error)) {
        Log::info("Removed `{}`, an earlier run's: this one changed no entry", path.string());
    }
}
}  // namespace


std::unique_ptr<Simulation> create_sim(const Config::Simulation& sim_cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data) {
    if (sim_cfg.simtype == Config::Simulation::SimType::ALL_PAIRS) {
        return std::make_unique<AllPairsSim>(sim_cfg, bodies, body_data);
    }
    else if (sim_cfg.simtype == Config::Simulation::SimType::BARNES_HUT) {
        return std::make_unique<BarnesHut>(sim_cfg, bodies, body_data);
    }
#ifdef NBODY_CUDA
    else if (sim_cfg.simtype == Config::Simulation::SimType::BARNES_HUT_GPU) {
        return std::make_unique<BarnesHutCuda>(sim_cfg, bodies, body_data);
    }
#endif
    assert(false);
    return nullptr;
}

Session::Session(const fs::path& config_path, const Config::RealismOverrides& realism)
        : config_path(config_path),
          cfg(config_path, realism),
          scenario(Hub::read_scenario_info(config_path)),
          bodies(IO::parse_csv(cfg.io.universe_infile.string(), cfg.io.echo_bodies)),
          body_data(Config::index_body_data(cfg.body_data, bodies)),
          sim(create_sim(cfg.sim, bodies, body_data)) {}

void Session::create_graphics(sf::RenderWindow& window) {
    graphics.emplace(cfg, bodies, body_data, scenario ? scenario->epoch : std::nullopt,
            scenario ? scenario->timestep_max_s : std::nullopt, sim->uses_tree(), window);
}

void Session::write_output() const {
    IO::write_csv(cfg.io.universe_outfile.string(), bodies);
    write_body_data_now(*this);
}
