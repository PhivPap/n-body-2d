#pragma once

#include <chrono>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "ActionLog/ActionLog.hpp"
#include "Body/Body.hpp"
#include "BufferedMeanCalculator/BufferedMeanCalculator.hpp"
#include "Camera/Camera.hpp"
#include "Camera/Motion.hpp"
#include "Camera/Projection.hpp"
#include "Finder/BodyFinder.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Graphics/FrameInput.hpp"
#include "Graphics/ViewState.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Orbit/Orbit.hpp"
#include "Panel/ActionLogPanel.hpp"
#include "Panel/CommandsPanel.hpp"
#include "Panel/ConfigPanel.hpp"
#include "Panel/InspectorPanel.hpp"
#include "Panel/LegendPanel.hpp"
#include "Panel/Panel.hpp"
#include "Panel/PanelManager.hpp"
#include "Panel/StatsPanel.hpp"
#include "RLCaller/RLCaller.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "Render/Lighting.hpp"
#include "Render/Grid.hpp"
#include "Render/HdrRenderer.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/Shadow.hpp"
#include "Render/WorldTrails.hpp"
#include "Selector/Selector.hpp"
#include "StopWatch/StopWatch.hpp"


class Graphics {
public:
    // What the panels show of the simulation
    struct SimulationStats {
        uint64_t iteration;
        float ips;
        double real_elapsed_s;
        double simulated_elapsed_s;
        double timestep_s;
    };
    // What dragging the grabbed view does to the camera: turn it around its target, pan it, or
    // turn it around its eye (looking around, in flight)
    enum class ViewDrag { TURN, PAN, LOOK };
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
    // A wheel step dollies towards the point under `position` (the event's) at the target's depth
    void zoom_view(double delta, sf::Vector2i position);
    // The view follows the cursor until it is released: it turns around the camera's target, pans
    // it or looks around
    void grab_view(ViewDrag kind);
    void release_view();
    std::optional<ViewDrag> grabbed_view() const;  // what the drag does, while there is one
    void toggle_projection();
    void reset_view();
    void top_view();
    // Any view, exactly, as a script gives it; the one it is changes nothing
    void set_view(const Camera::View& view);
    // A right press released within CLICK_MAX_DRAG_PX is a click, which selects the body drawn
    // under the press (or clears the selection on empty space); dragged further, it selects a box.
    // `position`: the event's.
    void grab_select(sf::Vector2i position);
    void release_select(sf::Vector2i position);
    void select_body(uint32_t index);  // as a click on it does
    // The body finder (Enter) over the named bodies that are shown, heaviest first, each with what
    // it orbits: the one picked is selected, as a click selects it. Without such bodies it says so
    // and doesn't open. While it is open the caller keeps the app's keys from it.
    void open_finder();
    void close_finder();
    bool is_finding() const;
    void body_size_increase();
    void body_size_decrease();
    void trails_length_increase();
    void trails_length_decrease();
    void toggle_grid();
    void toggle_selection_show();
    void toggle_selection_show_center_of_mass();
    // The camera moves with the bodies selected now (their centre of mass), or looks at them,
    // from now on, whatever is selected later; with them still selected, or nothing, it stops
    void toggle_follow();
    void toggle_track();
    // Trails fixed in space, or moving with the followed bodies
    void toggle_trails_frame();
    void toggle_selection_orbit();
    void toggle_named_orbits();
    void toggle_labels();
    void toggle_mass_scaled_markers();
    void cycle_color_mode();
    void toggle_exposure_lock();
    void exposure_increase();
    void exposure_decrease();
    void set_exposure(double ev);  // within EXPOSURE_EV_RANGE
    void toggle_bloom();
    void stretch_increase();
    void stretch_decrease();
    void toggle_lighting();  // Sunlit, or Camera: every body glowing
    // Legend rows, 0 for key 1; others do nothing
    void toggle_group(uint32_t row);
    void solo_group(uint32_t row);
    void show_all_groups();
    // Both go to the selection's centre of mass over GO_TO_TIME, following it meanwhile, and from
    // then on if the camera followed other bodies; framing it also sets the distance to show the
    // selection (Camera::framing_distance())
    void center_on_selection_center_of_mass();
    void frame_selection();
    // Free flight: the flight keys move and roll the camera while it is on (Flight); pressed
    // while it is off, they say how to turn it on
    void toggle_flight();
    bool is_flying() const;
    void set_flight_key(Flight::Key key, bool held);
    void release_flight_keys();
    void toggle_config_panel();
    void toggle_stats_panel();
    void toggle_commands_panel();
    void toggle_action_log_panel();
    void toggle_inspector_panel();
    void toggle_legend_panel();
    void set_cursor_in_window(bool in_window);
    void notify_paused();
    void notify_resumed();
    void notify_timestep_changed(double old_dt, double new_dt);
    void update_simulation_stats(const SimulationStats& sim_stats);
    // Draws the frame on the target: Dear ImGui's windows go over it
    void draw_frame();
    ViewState state();  // reads the white point back from the GPU, which stalls
    const Times& times() const;

private:
    struct Stats {
        double time_s;
        uint64_t frame;
        float fps;
    };

    const Config::Graphics& graphics_cfg;
    const Bodies& bodies;
    FrameInput input;
    // Display options, changed at runtime
    bool show_grid = graphics_cfg.show_grid;
    bool selection_show = graphics_cfg.selection_show;
    bool selection_show_center_of_mass = graphics_cfg.selection_show_center_of_mass;
    bool selection_show_orbit = graphics_cfg.selection_show_orbit;
    bool show_labels = graphics_cfg.named_bodies_show_labels;
    bool show_named_orbits = false;  // not in the config
    bool scale_named_by_mass = graphics_cfg.named_bodies_scale_by_mass;
    std::chrono::duration<double> trails_fade = graphics_cfg.trails_fade;
    Config::Graphics::TrailsFrame trails_frame = graphics_cfg.trails_frame;
    Config::Graphics::ColorMode color_mode = graphics_cfg.color_mode;
    double exposure_ev = graphics_cfg.exposure_ev;
    std::optional<float> locked_white{};  // bodies/px in absolute terms, while locked
    bool bloom = graphics_cfg.bloom;
    int stretch_steps = 0;  // faint light lifted STRETCH_FACTOR times a step, not in the config
    // The bodies with a radius in the Bodies section, by index, whose light their size scales, and
    // how each shows this frame
    std::vector<Cue::SizedBody> sized_bodies;
    std::vector<Disc::Look> sized_looks;
    // Sunlit (Lighting.hpp), which I switches with Camera (every body glowing): what each sized
    // body does with light, its albedo, the stars (by sized rank; the LIGHTS_MAX biggest light the
    // others) and this frame's lights; the particles' size codes are their reflected light's
    enum class Light : uint8_t { GLOWS, REFLECTS, DARK };
    std::vector<Light> sized_light;
    std::vector<double> sized_albedo;
    std::vector<size_t> star_ranks;  // the biggest first
    bool has_reflectors = false;     // a body that isn't a star or dark
    std::vector<Lighting::Star> lights;
    std::vector<uint8_t> reflected_codes;
    bool sunlit = true;  // not in the config
    // Shadows (Shadow.hpp), in a universe with a star: what may cast them, kept up a few bodies a
    // frame, and this frame's
    std::optional<Shadow::Scene> shadow_scene;
    Shadow::Frame shadows;
    // This frame's bodies at their real size, the projection they are seen through, the depth codes
    // (Cue.hpp) and what the renderer draws of them
    std::vector<Disc::Disc> discs;
    Projection disc_projection{};
    Cue::Depth depth_codes{};
    Disc::Batch disc_batch;
    std::vector<uint8_t> disc_lit;  // by disc: stars light it
    std::vector<size_t> disc_sized;  // by disc: its sized body's rank
    // Per named body: hidden behind a disc, and how far right of its centre its own disc reaches
    std::vector<uint8_t> named_hidden;
    std::vector<float> named_disc_reach;
    std::vector<sf::Vector3<double>> body_positions_cache;
    // Velocities read right after the positions, for the bodies whose orbits are worked out this
    // frame: see snapshot_velocities()
    std::vector<sf::Vector3<double>> body_velocities_cache;
    sf::VertexArray body_vertex_array;
    sf::RenderTarget& target;
    HdrRenderer renderer{target.getSize()};
    Grid grid;
    double last_frame_s = 0.0;  // when the last frame was drawn
    double frame_time_s = 0.0;  // since the last frame, at most FRAME_TIME_MAX
    // Speed and Doppler: velocities relative to the followed selection's, else to the
    // barycentre's, coloured up to velocity_scale (m/s), measured on screen
    sf::Vector3<double> barycentre_velocity;
    float velocity_scale = 1.f;
    bool velocity_scale_known = false;
    RateLimiter velocity_scale_rate_limiter{Constants::Graphics::VELOCITY_SCALE_UPDATE_TIMER};
    double velocity_scale_time_s = 0.0;  // when it was last measured
    std::vector<float> velocity_samples;
    Camera camera;
    bool flying = false;
    Flight flight;
    Drag drag;  // the grabbed view's, taken in gradually
    // Whether following, and turning onto the tracked bodies, leave the trails on screen
    Steady follow_steady, track_steady;
    // To the selection, while it goes: any other camera input stops it where it is
    std::optional<GoTo> go_to{};
    // What the camera follows (it moves with them) and what it tracks (it looks at them): the
    // bodies that were selected when each was set, whatever is selected since, and their centre of
    // mass as of the last frame
    struct Anchor {
        std::vector<uint32_t> bodies;
        Orbit::Target at;
    };
    std::optional<Anchor> followed{}, tracked{};
    std::optional<Track> track{};  // the view's turn onto the tracked bodies, while there are any
    Selector selector;
    IdGroups id_groups = group_ids(bodies, Constants::Graphics::NAMED_GROUP_MAX_SIZE,
            Constants::Graphics::NAMED_SEQUENCE_MAX_SIZE);
    NamedBodies named_bodies{bodies, id_groups};
    RenderGroups render_groups{bodies, id_groups, graphics_cfg.group_styles};
    std::vector<sf::Color> marker_colors;  // per named body, see update_marker_colors()
    std::vector<double> marker_depths;     // per named body, along the view's axis
    WorldTrails world_trails;  // the tracked bodies', see update_tracked_bodies()
    // The bodies with world trails, see update_tracked_bodies(), and those that had them before
    // its last call, whose trails may take a last sample at the next frame
    std::vector<uint32_t> tracked_bodies, previously_tracked;
    std::vector<int32_t> primaries;  // per named body, see Orbit::find_primaries
    std::vector<Orbit::Vec> named_poles;  // per named body, its pole or zero, see Orbit::body_orbit
    // Of the bodies with one in the Bodies section, and of the named bodies with a mass, from it
    std::unordered_map<uint32_t, double> body_radii;
    RateLimiter primaries_update_rate_limiter{Constants::Graphics::PRIMARIES_UPDATE_TIMER};
    std::optional<Orbit::BodyOrbit> selection_orbit{};
    uint64_t frame = 0;
    bool paused = false;
    std::optional<Selector::SelectionStats> cached_selection_stats{};
    // The selection changed: the inspector shows it once the frame has worked out its orbit
    bool inspector_update_pending = false;
    std::optional<sf::Vector2i> opt_view_grabbed_pos{};
    ViewDrag view_drag = ViewDrag::TURN;  // while the view is grabbed
    std::optional<sf::Vector2i> opt_select_grabbed_pos{};
    float select_grab_max_drag_px = 0.f;  // how far the cursor went from the right press
    // Hovering: the cursor if bodies under it are looked for this frame, and the hovered body
    bool cursor_in_window = true;
    std::optional<sf::Vector2f> hover_cursor{};
    std::optional<uint32_t> hovered_body{};
    sf::Vector2f tooltip_size{};  // when it was last drawn
    // Orbits' segments and dashes (the selection's, every named body's), reused every frame
    std::vector<Orbit::Segment> orbit_segments;
    sf::VertexArray orbit_lines{sf::PrimitiveType::Lines};
    sf::VertexArray named_orbit_lines{sf::PrimitiveType::Lines};
    sf::CircleShape apsis_marker{Constants::Graphics::APSIS_MARKER_RADIUS_PX};
    sf::Text apsis_label;
    sf::Shader marker_shader{};
    PanelManager panel_manager{};
    ConfigPanel config_panel{Constants::Graphics::CONFIG_PANEL_WIDTH};
    StatsPanel stats_panel{Constants::Graphics::STATS_PANEL_WIDTH};
    CommandsPanel commands_panel{Constants::Graphics::COMMANDS_PANEL_WIDTH};
    InspectorPanel inspector_panel{Constants::Graphics::INSPECTOR_PANEL_WIDTH};
    ActionLogPanel action_log_panel{Constants::Graphics::COMMANDS_PANEL_WIDTH};
    LegendPanel legend_panel{Constants::Graphics::LEGEND_PANEL_WIDTH};
    ActionLog action_log{};
    Finder::BodyFinder finder{};
    std::vector<uint32_t> finder_bodies;  // the finder's items' bodies
    BufferedMeanCalculator<float, 60> fps_calculator{};
    Stats stats{};
    Times frame_times;
    uint64_t trail_resets = 0;
    RateLimiter stats_update_rate_limiter{Constants::Graphics::STATS_UPDATE_TIMER};
    uint8_t body_diameter_pixels = Constants::Graphics::INIT_BODY_PIXEL_DIAMETER;

    void drag_view();
    void fly();
    void update_select_drag();
    bool is_box_selecting() const;
    void cancel_select();
    // What follows a change of the selection: its stats, orbit, inspector, world trails
    void selection_changed();
    void update_hover_cursor();
    void snapshot_velocities();
    void update_tracked_bodies();
    void update_primaries();
    std::optional<Orbit::BodyOrbit> body_orbit(uint32_t index);
    float hover_radius() const;
    Disc::View disc_view(const Projection& projection) const;
    double light_distance() const;
    double exposure_gain() const;
    void add_sized_body(uint32_t index, double radius_m);
    void classify_light(std::span<const Config::IndexedBodyData> body_data);
    void make_shadow_scene();
    bool lit() const;  // sunlit, with a star
    void update_reflected_light();
    void add_unmetered_stars(HdrRenderer::Frame& frame) const;
    void update_discs();
    std::optional<uint32_t> transform_bodies();
    void update_sized_vertices();
    // The disc nearest along the line of sight through a window position, and how far along it
    // (Disc::distance())
    struct DiscHit {
        size_t disc;
        double distance;
    };
    std::optional<DiscHit> disc_at(sf::Vector2f point) const;
    bool eye_inside(uint32_t body) const;
    bool behind(const DiscHit& hit, uint32_t body) const;
    std::optional<uint32_t> heaviest_near(sf::Vector2f point) const;
    std::optional<uint32_t> pick_body(sf::Vector2f point,
            std::optional<uint32_t> heaviest_near) const;
    void update_named_discs();
    void update_hover(std::optional<uint32_t> heaviest_near_cursor);
    sf::Vector3<double> reference_velocity() const;
    void update_velocity_scale();
    void draw_grid();
    void draw_bodies();
    bool hidden_by_body(sf::Vector3<double> position,
            std::optional<uint32_t> except = std::nullopt) const;
    void update_marker_colors();
    bool append_orbit(const Orbit::BodyOrbit& orbit, const Projection& projection,
            sf::Color color, sf::VertexArray& lines);
    void draw_named_orbits();
    void draw_selection_orbit();
    void draw_named_bodies();
    Anchor selected_anchor() const;
    std::string anchor_name(const Anchor& anchor) const;
    bool is_selection(const std::optional<Anchor>& anchor) const;
    void stop_tracking(std::string_view why);
    void go_to_selection(double distance_m);
    void update_camera_anchors();
    void update_selection_orbit();
    void update_inspector_panel();
    void update_legend_panel();
    void update_groups();
    void draw_selection_overlay();
    void draw_hover_ring();
    void draw_tooltip();
    void update_stats();
    void draw_ui();
    void update_camera_panel();
    void reset_trails(bool resize = false);
    void restart_paused_trails();
};
