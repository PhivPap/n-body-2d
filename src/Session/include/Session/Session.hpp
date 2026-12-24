#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

#include "Body/Body.hpp"
#include "Config/Config.hpp"
#include "Graphics/Graphics.hpp"
#include "Hub/Catalogue.hpp"
#include "SFML/Graphics/RenderTarget.hpp"
#include "Simulation/Simulation.hpp"


// The simulation of `bodies` with the config's algorithm. `body_data`: their entries of the Bodies
// section. Throws std::runtime_error if the algorithm can't run them.
std::unique_ptr<Simulation> create_sim(const Config::Simulation& sim_cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data);

// A scenario's run: its config, with the run's realism options, and its Scenario block, its bodies
// with their entries of the Bodies section, their simulation and, with something to draw them on,
// their graphics. Destroyed in reverse: the simulation and the graphics keep references to the
// config and bodies.
struct Session {
    const std::filesystem::path config_path;
    const Config cfg;
    const std::optional<Hub::ScenarioInfo> scenario;
    Bodies bodies;
    const std::vector<Config::IndexedBodyData> body_data;
    std::unique_ptr<Simulation> sim;
    std::optional<Graphics> graphics;

    // Throws std::runtime_error if the config or its bodies don't load, or can't be simulated
    Session(const std::filesystem::path& config_path, const Config::RealismOverrides& realism);
    // Its graphics, which draw on `target`: the window, or any other
    void create_graphics(sf::RenderTarget& target);
    // Writes the bodies as they are now (paused) to the config's universe_outfile, and next to it
    // their Bodies section if the run changed it (write_body_data_now()). Also after an error of
    // the simulation: `bodies` holds the last state it reached, whose velocities may then lag its
    // positions by half a step.
    void write_output() const;
};
