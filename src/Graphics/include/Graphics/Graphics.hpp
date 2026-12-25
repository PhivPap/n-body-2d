#pragma once

#include <chrono>
#include <optional>
#include <span>
#include <vector>

#include "ActionLog/ActionLog.hpp"
#include "Body/Body.hpp"
#include "Camera/Projection.hpp"
#include "CameraRig/CameraRig.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Finder/BodyFinder.hpp"
#include "Graphics/Action.hpp"
#include "Graphics/FrameInput.hpp"
#include "Graphics/Marks.hpp"
#include "Graphics/Orbits.hpp"
#include "Graphics/Panels.hpp"
#include "Graphics/Picker.hpp"
#include "Graphics/Scene.hpp"
#include "Graphics/Trails.hpp"
#include "Graphics/VelocityColors.hpp"
#include "Graphics/ViewState.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Options/Options.hpp"
#include "Render/Grid.hpp"
#include "Render/HdrRenderer.hpp"
#include "Render/RenderGroups.hpp"
#include "Selector/Selector.hpp"
#include "StopWatch/StopWatch.hpp"


// The view of a universe. It composes a frame of its parts, each a class with a header of its own,
// and passes on to them what the input and the simulation change; a part that needs another one is
// given it.
//   Options         what the keys switch and step (lib/Options)
//   Scene           where the bodies are, copied and on screen, and their light (Sunlight)
//   CameraRig       the camera and all that moves it (lib/CameraRig)
//   Selector        who is selected (lib/Selector), as Picker's clicks and boxes pick them
//   Trails          who has trails kept in the world, and when all trails start anew
//   VelocityColors  what the Speed and Doppler modes go by
//   HdrRenderer     the bodies' light and the trails, on the GPU (lib/Render), over the Grid
//   Orbits, Marks   what is drawn over it: orbits; named bodies, the selection, the tooltip
//   Panels          the panels and what they show, and the body finder (lib/Finder)
// draw_frame() has their order, and Action.cpp what the keys do.
class Graphics {
public:
    using SimulationStats = Panels::SimulationStats;
    // The CPU's time for the parts of all frames so far: copying the bodies' positions and
    // velocities, projecting them, the renderer's, and the whole of draw_frame()
    struct Times {
        StopWatch copy{StopWatch::State::PAUSED};
        StopWatch project{StopWatch::State::PAUSED};
        StopWatch render{StopWatch::State::PAUSED};
        StopWatch frame{StopWatch::State::PAUSED};
    };

    // Draws `bodies` on `target`, the window or any other, with their entries of the Bodies
    // section (`body_data`), the date the simulation starts at, if it has one (`epoch`), the
    // scenario's largest timestep, if it has one (`timestep_max_s`), from which on the config
    // panel shows the timestep as a warning, and whether the simulation's pulls go through a tree
    // (`uses_tree`, Simulation::uses_tree()), whose theta the config panel shows
    Graphics(const Config& cfg, const Bodies& bodies,
            std::span<const Config::IndexedBodyData> body_data,
            std::optional<std::chrono::sys_seconds> epoch, std::optional<double> timestep_max_s,
            bool uses_tree, sf::RenderTarget& target);
    // The cursor and the time that what follows takes, and the next frame is drawn at
    void set_input(const FrameInput& input);
    void resize_view(sf::Vector2f new_size);  // after the target's
    void perform(const Press& press);  // what a key does to the view: all but the app's actions
    // What moves the camera, as CameraRig has it: the wheel (`position`: the event's), a drag of
    // the view by the cursor until it is released, the flight keys, and a script
    void zoom_view(double delta, sf::Vector2i position);
    void grab_view(CameraRig::ViewDrag kind);
    void release_view();
    std::optional<CameraRig::ViewDrag> grabbed_view() const;
    void set_flight_key(Flight::Key key, bool held);
    void release_flight_keys();
    bool is_flying() const;
    void set_view(const Camera::View& view);
    // The right button's, which selects what Picker says that it picked; a click on empty space
    // clears the selection. `position`: the event's.
    void grab_select(sf::Vector2i position);
    void release_select(sf::Vector2i position);
    void select_body(uint32_t index);  // as a click on it does
    void set_cursor_in_window(bool in_window);
    // The body finder, which Enter opens: while it is open the caller keeps the app's keys from it
    void close_finder();
    bool is_finding() const;
    void set_exposure(double ev);  // within EXPOSURE_EV_RANGE
    void notify_paused();
    void notify_resumed();
    void notify_timestep_changed(double old_dt, double new_dt);
    void update_simulation_stats(const SimulationStats& sim_stats);
    // Draws the frame on the target: Dear ImGui's windows go over it
    void draw_frame();
    ViewState state();  // reads the white point back from the GPU, which stalls
    const Times& times() const;

private:
    const Config::Graphics& graphics_cfg;
    const Bodies& bodies;
    sf::RenderTarget& target;
    FrameInput input;
    double last_frame_s = 0.0;  // when the last frame was drawn
    double frame_time_s = 0.0;  // since the last frame, at most FRAME_TIME_MAX
    uint64_t frame = 0;         // drawn so far
    bool paused = false;        // the simulation
    Times frame_times;

    Options options{graphics_cfg};
    ActionLog action_log{};
    IdGroups id_groups = group_ids(bodies, Constants::Graphics::NAMED_GROUP_MAX_SIZE,
            Constants::Graphics::NAMED_SEQUENCE_MAX_SIZE);
    NamedBodies named_bodies{bodies, id_groups};
    RenderGroups render_groups{bodies, id_groups, graphics_cfg.group_styles};
    Scene scene;
    CameraRig rig;
    const Camera& camera = rig.camera();
    Selector selector;
    std::optional<Selector::SelectionStats> selection_stats{};  // none without a selection
    // The selection changed: the inspector shows it once the frame has worked out its orbit
    bool inspector_update_pending = false;
    Picker picker{bodies, scene, named_bodies, options};
    Trails trails{bodies.n, named_bodies.indices(), scene.sized()};
    VelocityColors velocity_colors{bodies, options};
    HdrRenderer renderer{target.getSize()};
    Grid grid;
    Orbits orbits;
    Marks marks{bodies, scene, render_groups, named_bodies, options};
    Panels panels;
    Finder::BodyFinder finder{};

    void apply(const CameraRig::Change& change);
    CameraRig::Selection selection() const;
    void selection_changed();
    void update_selection_stats();
    void update_legend();
    void update_groups();
    void restart_paused_trails();
    void draw_bodies();
    HdrRenderer::Frame light_frame() const;
    double exposure_gain() const;
    void draw_ui();

    // The keys' (Action.cpp)
    void toggle(bool Options::* option);
    void cycle_color_mode();
    void step_body_size(int step);
    void step_trails_length(int step);
    void toggle_exposure_lock();
    const RenderGroup& legend_group(uint32_t row) const;
    void open_finder();
};
