#include "Graphics/Graphics.hpp"

#include <GL/gl.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <numbers>
#include <numeric>

#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "Logger/Time.hpp"
#include "Render/BodyRadius.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/Colors.hpp"
#include "Render/Cue.hpp"
#include "Render/ToneMath.hpp"
#include "Text/Text.hpp"
#include "Ui/Ui.hpp"
#include "Ui/Widgets.hpp"
#include "imgui_internal.h"


Graphics::Graphics(const Config& cfg, const Bodies& bodies,
        std::span<const Config::IndexedBodyData> body_data,
        std::optional<std::chrono::sys_seconds> epoch, std::optional<double> timestep_max_s,
        bool uses_tree, sf::RenderTarget& target)
        : graphics_cfg(cfg.graphics), bodies(bodies),
          scene(bodies, body_data, named_bodies, render_groups, graphics_cfg, options),
          target(target),
          rig(graphics_cfg, sf::Vector2<double>(target.getSize()), bodies, scene.positions(),
                  action_log),
          selector(bodies, scene.positions(), scene.vertices()),
          orbits(bodies, body_data, named_bodies, scene, options),
          panels(cfg, options, epoch, timestep_max_s, uses_tree) {
    target.setView(sf::View(sf::FloatRect({0.f, 0.f}, sf::Vector2f(target.getSize()))));

    selector.set_show(options.selection_highlight);
    target.resetGLStates();  // the renderer's raw GL could fool SFML's state cache
    if (const auto& unmatched = render_groups.unmatched_styles(); !unmatched.empty()) {
        std::string keys;
        for (const std::string& key : unmatched) {
            keys += fmt::format("{}`{}`", keys.empty() ? "" : ", ", key);
        }
        Log::warning("Config::Graphics::render::groups: no body has the id or id group {}", keys);
    }
    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_POINT_SPRITE);  // gl_PointCoord is undefined without it (compatibility profile)
    panels.update_camera(rig);
    update_groups();
    if (const auto rings = scene.take_rings()) {
        renderer.set_rings(*rings);
    }
}

void Graphics::set_input(const FrameInput& input) {
    this->input = input;
    action_log.set_time(input.time_s);
}

// The frame's light in absolute terms over its light relative to d_t (Cue.hpp): (d_ref / d_t)^2,
// d_ref the configured starting distance, in both projections (orthographic's scale is the
// target's, so P changes nothing)
double Graphics::exposure_gain() const {
    const double start_m = graphics_cfg.camera.distance_m;
    const double ratio = start_m / Cue::light_distance(camera.view().distance_m, start_m);
    return ratio * ratio;
}

// The reference grid in the x-y plane, behind the frame's discs: the bodies' light covers it
void Graphics::draw_grid() {
    if (options.grid) {
        grid.draw(target, scene.projection(), renderer.disc_cover(), scene.depth());
    }
}

// The bodies as light and their trails, in the renderer's buffers, which draw_frame() shows over
// the grid. Trails freeze while paused. The bodies with a radius go with their vertices' colours
// and velocities.
void Graphics::draw_bodies() {
    const std::optional<CameraRig::Anchor>& followed = rig.followed();
    if (velocity_colors.update(scene, render_groups,
                followed ? std::optional(followed->at.vel) : std::nullopt, input.time_s)) {
        update_legend();
    }
    trails.update(scene, options, velocity_colors.reference(), paused ? 0.0 : frame_time_s);
    if (trails.take_restart()) {
        renderer.reset_trails();
    }
    const bool perspective = scene.projection().kind == Projection::Kind::PERSPECTIVE;
    const double gain = exposure_gain();
    const std::optional<float>& locked = options.locked_white;
    HdrRenderer::Frame frame{.color_mode = options.color_mode,
            .body_diameter_px = options.body_diameter_px,
            .trails_fade_s = options.trails_fade.count(), .paused = paused,
            .frame_time_s = frame_time_s, .velocity_scale = velocity_colors.scale(),
            .exposure_ev = options.exposure_ev,
            .locked_white = locked ? std::optional(static_cast<float>(*locked / gain))
                                   : std::nullopt,
            .stretch = std::pow(Constants::Graphics::STRETCH_FACTOR,
                    static_cast<float>(options.stretch_steps)),
            .bloom = options.bloom,
            .depth_cue = perspective ? Constants::Graphics::CUE_DEPTH_EXPONENT : 0.f,
            .exposure_gain = gain};
    scene.light(frame);
    const Disc::Batch& batch = scene.batch();
    frame_times.render.resume();
    renderer.render(scene.vertices(), frame, trails.lines(), batch);
    frame_times.render.pause();
}

void Graphics::update_legend() {
    panels.update_legend(render_groups, velocity_colors.scale());
}

// After the legend's visibility or the light changed: the groups as the renderer draws them, with
// their bodies' light (their styles' radii, and their albedos while stars light the scene), and
// the panel
void Graphics::update_groups() {
    render_groups.set_light(graphics_cfg.reference_radius_m, scene.lit());
    renderer.set_groups(render_groups.groups());
    update_legend();
    restart_paused_trails();
}

void Graphics::draw_ui() {
    if (const std::optional<sf::FloatRect> box = picker.box()) {
        marks.draw_box(target, *box);
    }
    if (cached_selection_stats && options.selection_center_of_mass) {
        marks.draw_centre_of_mass(target, cached_selection_stats->center_of_mass);
    }
    if (picker.hovered()) {
        marks.draw_ring(target, *picker.hovered());
    }
    panels.draw(sf::Vector2f(target.getSize()));
    // Selected only, as a click selects it: going there (Z) would also make a camera that
    // follows other bodies follow it, so that one body couldn't be followed and another tracked
    if (const std::optional<uint32_t> found = finder.draw(target.getSize())) {
        select_body(*found);
    }
    if (picker.hovered() && picker.cursor()) {
        marks.draw_tooltip(*picker.hovered(), orbits.of(*picker.hovered()), *picker.cursor(),
                sf::Vector2f(target.getSize()));
    }
}

void Graphics::apply(const CameraRig::Change& change) {
    trails.shift(change.trails_shift);
    if (change.trails_cleared) {
        trails.clear();
    }
    for (uint32_t k = 0; k < change.trails_resets; k++) {
        trails.restart();
    }
    if (change.panel) {
        panels.update_camera(rig);
    }
}

CameraRig::Selection Graphics::selection() const {
    return {.bodies = selector.selected(),
            .centre_of_mass = cached_selection_stats ? cached_selection_stats->center_of_mass
                                                     : sf::Vector3<double>()};
}

// While paused, the phosphor keeps the bodies' light as it was last drawn, and light no brighter
// doesn't replace it: a change of how they are drawn (the selection, their size, colours, groups
// or light) would only show once the camera moved. The trails start anew then, as after a camera
// change.
void Graphics::restart_paused_trails() {
    if (paused) {
        trails.restart();
    }
}

void Graphics::resize_view(sf::Vector2f new_size) {
    rig.resize(sf::Vector2<double>(new_size));
    target.setView(sf::View(sf::Rect<float>{{0.f, 0.f}, new_size}));
    trails.restart();
    renderer.resize(target.getSize());  // its buffers are made again, with raw GL
    target.resetGLStates();
}

void Graphics::zoom_view(double delta, sf::Vector2i position) {
    apply(rig.zoom(delta, position));
}

// A press that grabs the view during a right press cancels the selection
void Graphics::grab_view(CameraRig::ViewDrag kind) {
    picker.cancel();
    apply(rig.grab(kind, input.cursor));
}

void Graphics::release_view() {
    rig.release();
}

std::optional<CameraRig::ViewDrag> Graphics::grabbed_view() const {
    return rig.grabbed();
}

void Graphics::set_view(const Camera::View& view) {
    apply(rig.set_view(view));
}

// A right press while the view is dragged cancels the drag
void Graphics::grab_select(sf::Vector2i position) {
    rig.cancel_drag();
    picker.press(position);
}

void Graphics::release_select(sf::Vector2i position) {
    const std::optional<Picker::Selection> picked = picker.release(position);
    if (!picked) {
        return;
    }
    if (picked->body) {
        select_body(*picked->body);
        return;
    }
    const bool had_selection = selector.has_selection();
    selector.select(picked->box, render_groups.visibility());
    if (const auto num_selected = selector.num_selected(); num_selected > 0) {
        action_log.log(fmt::format("Selected {} bodies", num_selected));
    }
    else if (had_selection) {
        action_log.log("Cleared selection");
    }
    selection_changed();
}

void Graphics::select_body(uint32_t index) {
    selector.select_body(index);
    action_log.log(fmt::format("Selected {}", bodies.id(index)));
    selection_changed();
}

void Graphics::selection_changed() {
    cached_selection_stats = selector.has_selection() ? std::optional(selector.compute_stats())
                                                      : std::nullopt;
    rig.selection_changed();
    inspector_update_pending = true;
    trails.select(selector.selected());
    restart_paused_trails();
}

// What a key does, but for the app's own actions
void Graphics::perform(const Press& press) {
    switch (press.action) {
    case Action::TOGGLE:
        toggle(press.option);
        break;
    case Action::FIND:
        open_finder();
        break;
    case Action::FLIGHT:
        apply(rig.toggle_flight());
        break;
    case Action::FOLLOW:
        apply(rig.toggle_follow(selection()));
        break;
    case Action::TRACK:
        apply(rig.toggle_track(selection()));
        break;
    case Action::TRAILS_FRAME:
        apply(rig.toggle_trails_frame());
        break;
    case Action::CENTER:
        apply(rig.centre_selection(selection()));
        break;
    case Action::FRAME:
        // A single body with a radius fills the view, one without keeps the distance
        apply(rig.frame_selection(selection(),
                scene.bounding_radius(selector.selected(), selection().centre_of_mass)));
        break;
    case Action::PROJECTION:
        apply(rig.toggle_projection());
        break;
    case Action::TOP_VIEW:
        apply(rig.top_view());
        break;
    case Action::RESET_VIEW:
        apply(rig.reset());
        break;
    case Action::COLOR_MODE:
        cycle_color_mode();
        break;
    case Action::EXPOSURE:
        set_exposure(options.exposure_ev + press.value * Constants::Graphics::EXPOSURE_EV_STEP);
        action_log.log(fmt::format("Exposure: {:+.1f} EV", options.exposure_ev));
        break;
    case Action::EXPOSURE_LOCK:
        toggle_exposure_lock();
        break;
    case Action::STRETCH:
        options.stretch_steps = std::clamp(options.stretch_steps + press.value,
                Constants::Graphics::STRETCH_STEPS_RANGE.first,
                Constants::Graphics::STRETCH_STEPS_RANGE.second);
        update_legend();
        action_log.log(
                fmt::format("Stretch: {}", LegendFormat::stretch(options.stretch_steps)));
        break;
    case Action::BODY_SIZE:
        step_body_size(press.value);
        break;
    case Action::TRAILS_LENGTH:
        step_trails_length(press.value);
        break;
    case Action::TOGGLE_GROUP:
        if (render_groups.toggle(press.value)) {
            update_groups();
            const RenderGroup& group = legend_group(press.value);
            action_log.log(
                    fmt::format("Group {}: {}", group.name, group.visible ? "shown" : "hidden"));
        }
        break;
    case Action::SOLO_GROUP:
        if (render_groups.solo(press.value)) {
            update_groups();
            action_log.log(fmt::format("Showing only {}", legend_group(press.value).name));
        }
        break;
    case Action::ALL_GROUPS:
        if (render_groups.show_all()) {
            update_groups();
            action_log.log("Showing all groups");
        }
        break;
    case Action::HUB:  // the app's (Controller::perform())
    case Action::PAUSE:
    case Action::TIMESTEP:
    case Action::NONE:
    case Action::COUNT:
        break;
    }
}

void Graphics::toggle(bool Options::* option) {
    bool& on = options.*option;
    on = !on;
    if (option == &Options::selection_highlight) {
        selector.set_show(on);
        restart_paused_trails();
    }
    else if (option == &Options::sunlit) {
        update_groups();  // their albedos act while lit
        action_log.log(fmt::format("Light: {}{}", on ? "Sunlit" : "Camera",
                scene.has_stars() ? "" : " (no star in this scenario)"));
    }
    else if (option == &Options::bloom) {
        update_legend();
    }
    const auto* row = std::ranges::find(TOGGLES, option, &Toggle::on);
    if (!row->label.empty()) {
        action_log.log(fmt::format("{}: {}", row->label, on ? "Enabled" : "Disabled"));
    }
}

void Graphics::step_body_size(int step) {
    using Constants::Graphics::BODY_DIAMETER_PIXELS_RANGE;
    const int diameter_px = options.body_diameter_px + step;
    if (diameter_px < BODY_DIAMETER_PIXELS_RANGE.first
            || diameter_px > BODY_DIAMETER_PIXELS_RANGE.second) {
        return;
    }
    options.body_diameter_px = static_cast<uint8_t>(diameter_px);
    action_log.log(fmt::format("Body size: {} pixels", diameter_px));
    restart_paused_trails();
}

void Graphics::step_trails_length(int step) {
    using Seconds = std::chrono::duration<double>;
    options.trails_fade += step * Seconds(Constants::Graphics::TRAILS_FADE_CHANGE_STEP);
    if (options.trails_fade.count() < 0.0) {
        options.trails_fade = Seconds::zero();
        return;
    }
    action_log.log(fmt::format("Trails length: {}",
            Log::Time::from<Log::Time::Unit::S>(options.trails_fade.count())));
}

void Graphics::cycle_color_mode() {
    using ColorMode = Config::Graphics::ColorMode;
    constexpr int modes = static_cast<int>(ColorMode::DENSITY) + 1;
    options.color_mode =
            static_cast<ColorMode>((static_cast<int>(options.color_mode) + 1) % modes);
    velocity_colors.restart();
    update_legend();
    restart_paused_trails();
    action_log.log(fmt::format("Colours: {}",
            Config::Graphics::color_mode_to_string(options.color_mode)));
}

// The white point is read back from the GPU once, in absolute terms: zooming then changes only
// what the camera gets nearer to or farther from
void Graphics::toggle_exposure_lock() {
    if (options.locked_white) {
        options.locked_white = std::nullopt;
        action_log.log("Exposure: auto");
    }
    else {
        options.locked_white = static_cast<float>(renderer.read_white_point() * exposure_gain());
        target.resetGLStates();
        action_log.log(fmt::format("Exposure: locked at {}/px",
                LegendFormat::white(*options.locked_white)));
    }
    update_legend();
}

void Graphics::set_exposure(double ev) {
    using Constants::Graphics::EXPOSURE_EV_RANGE;
    options.exposure_ev = std::clamp(ev, EXPOSURE_EV_RANGE.first, EXPOSURE_EV_RANGE.second);
    update_legend();
}

const RenderGroup& Graphics::legend_group(uint32_t row) const {
    return render_groups.groups()[render_groups.legend()[row]];
}

// The finder's bodies are those that clicks and boxes take, from the positions' copy: not before
// the first frame has made one
void Graphics::open_finder() {
    if (frame == 0) {
        return;
    }
    const std::vector<uint32_t>& named = named_bodies.indices();
    const std::vector<int32_t>& primaries = orbits.find_primaries();
    std::vector<Finder::Item> items;
    for (size_t rank = 0; rank < named.size(); rank++) {
        if (!render_groups.visibility()[render_groups.of_body()[named[rank]]]) {
            continue;
        }
        const int32_t primary = primaries[rank];
        items.push_back({named[rank], bodies.id(named[rank]),
                primary >= 0 ? std::string_view(bodies.id(named[primary])) : std::string_view()});
    }
    if (items.empty()) {
        action_log.log("Find: no named bodies shown here");
        return;
    }
    finder.open(std::move(items));
}

void Graphics::close_finder() {
    finder.close();
}

bool Graphics::is_finding() const {
    return finder.is_open();
}

bool Graphics::is_flying() const {
    return rig.is_flying();
}

void Graphics::set_flight_key(Flight::Key key, bool held) {
    apply(rig.set_flight_key(key, held));
}

void Graphics::release_flight_keys() {
    apply(rig.release_flight_keys());
}

void Graphics::set_cursor_in_window(bool in_window) {
    picker.set_cursor_in_window(in_window);
}

void Graphics::notify_paused() {
    paused = true;
    panels.set_paused(true);
    action_log.log("Simulation paused");
}

void Graphics::notify_resumed() {
    paused = false;
    panels.set_paused(false);
    action_log.log("Simulation resumed");
}

void Graphics::notify_timestep_changed(double old_dt, double new_dt) {
    using Time = Log::Time;
    const bool longest = panels.set_timestep(new_dt);
    action_log.log(fmt::format("Dt: {} -> {}{}", Time::from<Time::Unit::S>(old_dt),
            Time::from<Time::Unit::S>(new_dt), longest ? ", the scenario's longest" : ""));
}

// What the panels show of what goes on, at their rate
void Graphics::update_simulation_stats(const SimulationStats& sim_stats) {
    panels.update_simulation(sim_stats);
    panels.update_camera(rig);
    panels.update_selection(bodies, cached_selection_stats, orbits.selected());
    update_legend();
}

void Graphics::draw_frame() {
    frame_times.frame.resume();
    target.clear(Constants::Graphics::BG_COLOR);
    if (frame == 0) {  // none before it
        last_frame_s = input.time_s;
    }
    frame_time_s = std::min(input.time_s - last_frame_s,
            std::chrono::duration<double>(Constants::Graphics::FRAME_TIME_MAX).count());
    last_frame_s = input.time_s;
    // Neither the scenario hub nor a drag of the view has the cursor
    picker.move(input.cursor, target.getSize(),
            !ImGui::GetIO().WantCaptureMouse && !rig.grabbed());
    frame_times.copy.resume();
    // The velocities of those with world trails: among them are the bodies whose orbits the frame
    // works out, the named and the selected ones, a single body's or a small selection's
    scene.copy(trails.next_sampled());
    frame_times.copy.pause();
    cached_selection_stats = selector.has_selection() ? std::optional(selector.compute_stats())
                                                      : std::nullopt;
    apply(rig.advance({.cursor = input.cursor, .time_s = frame_time_s,
                              .trails_fade_s = options.trails_fade.count()},
            selection()));
    frame_times.project.resume();
    const std::optional<uint32_t> near_cursor = scene.project(camera, picker.cursor());
    frame_times.project.pause();
    if (const auto rings = scene.take_rings()) {
        renderer.set_rings(*rings);
    }
    marks.hide_behind_discs();
    picker.hover(near_cursor);
    if (const auto body = picker.hovered();
            body && !named_bodies.rank(*body) && body != selector.selected_body()) {
        scene.copy_velocity(*body);  // which the frame's copy didn't take
    }
    orbits.update(selector.selected_body(), input.time_s);
    if (inspector_update_pending) {
        panels.update_selection(bodies, cached_selection_stats, orbits.selected());
        inspector_update_pending = false;
    }
    draw_bodies();
    draw_grid();
    frame_times.render.resume();
    renderer.present(target);
    frame_times.render.pause();
    orbits.draw(target, renderer);
    marks.draw_named(target, selector, velocity_colors);
    draw_ui();
    frame++;
    panels.count_frame(frame, input.time_s, action_log);
    frame_times.frame.pause();
}

const Graphics::Times& Graphics::times() const {
    return frame_times;
}

ViewState Graphics::state() {
    const auto ids = [this](const std::vector<uint32_t>& indices) {
        std::vector<std::string> ids;
        for (const uint32_t index : indices) {
            ids.push_back(bodies.id(index));
        }
        return ids;
    };
    ViewState state{.frame = frame, .window_px = camera.window_size(), .view = camera.view(),
            .flying = rig.is_flying(), .going = rig.is_going(), .trail_resets = trails.restarts(),
            .paused = paused, .selected = ids(selector.selected()),
            .followed = rig.followed() ? ids(rig.followed()->bodies) : std::vector<std::string>(),
            .tracked = rig.tracked() ? ids(rig.tracked()->bodies) : std::vector<std::string>(),
            .hovered = picker.hovered() ? bodies.id(*picker.hovered()) : "",
            .finding = is_finding(),
            .white_point = options.locked_white ? *options.locked_white
                                        : renderer.read_white_point() * exposure_gain(),
            .trails_frame = rig.trails_frame(), .options = options, .hidden_groups = {},
            .messages = {}, .discs = scene.discs().size(),
            .world_trail_lines = trails.lines().getVertexCount() / 2, .sized_bodies = {}};
    target.resetGLStates();  // reading back is raw GL
    for (const uint32_t g : render_groups.legend()) {
        if (const RenderGroup& group = render_groups.groups()[g]; !group.visible) {
            state.hidden_groups.push_back(group.name);
        }
    }
    for (const ActionLog::Entry& entry : action_log.entries()) {
        state.messages.push_back(entry.text);
    }
    for (size_t k = 0; k < scene.sized().size(); k++) {
        const Cue::SizedBody& body = scene.sized()[k];
        const Projection::Vec centre = scene.projection().to_camera(scene.positions()[body.index]);
        state.sized_bodies.push_back({.id = bodies.id(body.index),
                .window_px = scene.vertices()[body.index].position, .depth_m = centre.z,
                .look = scene.look(k),
                .radius_px = Disc::radius_px(scene.projection(), centre, body.radius_m)});
    }
    return state;
}
