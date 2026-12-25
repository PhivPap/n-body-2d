#include "Graphics/Graphics.hpp"

#include <GL/gl.h>
#include <algorithm>
#include <cmath>
#include <string>

#include "Logger/Logger.hpp"
#include "Logger/Time.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "imgui.h"


Graphics::Graphics(const Config& cfg, const Bodies& bodies,
        std::span<const Config::IndexedBodyData> body_data,
        std::optional<std::chrono::sys_seconds> epoch, std::optional<double> timestep_max_s,
        bool uses_tree, sf::RenderTarget& target)
        : graphics_cfg(cfg.graphics), bodies(bodies), target(target),
          scene(bodies, body_data, named_bodies, render_groups, graphics_cfg, options),
          rig(graphics_cfg, sf::Vector2<double>(target.getSize()), bodies, scene.positions(),
                  action_log),
          selector(bodies, scene.positions(), scene.vertices()),
          orbits(bodies, body_data, named_bodies, scene, options),
          panels(cfg, options, epoch, timestep_max_s, uses_tree) {
    target.setView(sf::View(sf::FloatRect({0.f, 0.f}, sf::Vector2f(target.getSize()))));
    target.resetGLStates();  // the renderer's raw GL could fool SFML's state cache
    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_POINT_SPRITE);  // gl_PointCoord is undefined without it (compatibility profile)
    if (const auto& unmatched = render_groups.unmatched_styles(); !unmatched.empty()) {
        std::string keys;
        for (const std::string& key : unmatched) {
            keys += fmt::format("{}`{}`", keys.empty() ? "" : ", ", key);
        }
        Log::warning("Config::Graphics::render::groups: no body has the id or id group {}", keys);
    }
    selector.set_show(options.selection_highlight);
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

void Graphics::set_flight_key(Flight::Key key, bool held) {
    apply(rig.set_flight_key(key, held));
}

void Graphics::release_flight_keys() {
    apply(rig.release_flight_keys());
}

bool Graphics::is_flying() const {
    return rig.is_flying();
}

void Graphics::set_view(const Camera::View& view) {
    apply(rig.set_view(view));
}

// The trails on screen and the config panel go along with what moved the camera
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
            .centre_of_mass = selection_stats ? selection_stats->center_of_mass
                                              : sf::Vector3<double>()};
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
    update_selection_stats();
    rig.selection_changed();
    inspector_update_pending = true;
    trails.select(selector.selected());
    restart_paused_trails();
}

void Graphics::update_selection_stats() {
    selection_stats = selector.has_selection() ? std::optional(selector.compute_stats())
                                               : std::nullopt;
}

void Graphics::set_cursor_in_window(bool in_window) {
    picker.set_cursor_in_window(in_window);
}

void Graphics::close_finder() {
    finder.close();
}

bool Graphics::is_finding() const {
    return finder.is_open();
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

void Graphics::update_simulation_stats(const SimulationStats& sim_stats) {
    panels.update_simulation(sim_stats);
    panels.update_camera(rig);
    panels.update_selection(bodies, selection_stats, orbits.selected());
    update_legend();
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

// While paused, the phosphor keeps the bodies' light as it was last drawn, and light no brighter
// doesn't replace it: a change of how they are drawn (the selection, their size, colours, groups
// or light) would only show once the camera moved. The trails start anew then, as after a camera
// change.
void Graphics::restart_paused_trails() {
    if (paused) {
        trails.restart();
    }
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
    update_selection_stats();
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
        panels.update_selection(bodies, selection_stats, orbits.selected());
        inspector_update_pending = false;
    }
    draw_bodies();
    if (options.grid) {  // in the x-y plane, behind the frame's discs: the bodies' light covers it
        grid.draw(target, scene.projection(), renderer.disc_cover(), scene.depth());
    }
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
    const HdrRenderer::Frame frame = light_frame();
    const Disc::Batch& batch = scene.batch();
    frame_times.render.resume();
    renderer.render(scene.vertices(), frame, trails.lines(), batch);
    frame_times.render.pause();
}

// How the renderer draws the frame's light
HdrRenderer::Frame Graphics::light_frame() const {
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
    return frame;
}

// The frame's light in absolute terms over its light relative to d_t (Cue.hpp): (d_ref / d_t)^2,
// d_ref the configured starting distance, in both projections (orthographic's scale is the
// target's, so P changes nothing)
double Graphics::exposure_gain() const {
    const double start_m = graphics_cfg.camera.distance_m;
    const double ratio = start_m / Cue::light_distance(camera.view().distance_m, start_m);
    return ratio * ratio;
}

void Graphics::draw_ui() {
    if (const std::optional<sf::FloatRect> box = picker.box()) {
        marks.draw_box(target, *box);
    }
    if (selection_stats && options.selection_center_of_mass) {
        marks.draw_centre_of_mass(target, selection_stats->center_of_mass);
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
            .white_point = options.locked_white
                                   ? *options.locked_white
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
