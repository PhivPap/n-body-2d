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


// Named bodies' markers: points as wide as their texture coordinate's x, drawn as circles
constexpr std::string_view marker_vertex_shader = R"glsl(
#version 130
void main() {
    gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
    gl_PointSize = gl_MultiTexCoord0.x;  // the marker's diameter in pixels
    gl_FrontColor = gl_Color;
}
)glsl";
constexpr std::string_view marker_fragment_shader = R"glsl(
#version 130
void main() {
    if (length(gl_PointCoord - vec2(0.5, 0.5)) > 0.5) discard;  // circle
    gl_FragColor = gl_Color;
}
)glsl";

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
          apsis_label(Text::font(), "", Constants::Graphics::APSIS_CHARACTER_SIZE) {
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
    // The velocity frame without a followed selection: the barycentre's, of all the bodies
    if (bodies.n > 0) {
        std::vector<uint32_t> all(bodies.n);
        std::iota(all.begin(), all.end(), 0u);
        barycentre_velocity = Orbit::barycentre(all, bodies.mass_data(), bodies.pos_data(),
                bodies.vel_data()).vel;
    }
    update_marker_colors();

    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_POINT_SPRITE);  // gl_PointCoord is undefined without it (compatibility profile)
    if (!marker_shader.loadFromMemory(marker_vertex_shader, marker_fragment_shader)) {
        throw std::runtime_error("Failed to load shaders");
    }
    constexpr float apsis_radius = Constants::Graphics::APSIS_MARKER_RADIUS_PX;
    apsis_marker.setOrigin({apsis_radius, apsis_radius});
    apsis_marker.setFillColor(Constants::Graphics::ORBIT_COLOR);
    apsis_label.setFillColor(Constants::Graphics::ORBIT_COLOR);
    using Corner = PanelManager::Position;
    panel_manager.register_panel(&config_panel, Corner::TOP_LEFT, &options.config_panel);
    panel_manager.register_panel(&stats_panel, Corner::TOP_LEFT, &options.stats_panel);
    panel_manager.register_panel(&commands_panel, Corner::TOP_RIGHT, &options.commands_panel);
    panel_manager.register_panel(&inspector_panel, Corner::TOP_RIGHT, &options.inspector_panel);
    panel_manager.register_panel(&action_log_panel, Corner::BOTTOM_RIGHT, &options.messages_panel);
    panel_manager.register_panel(&legend_panel, Corner::BOTTOM_LEFT, &options.legend_panel);

    {
        ConfigDisplayedData& data = config_panel.data();
        data.timestep_s = cfg.sim.timestep;
        data.timestep_max_s = timestep_max_s;
        // A tree's theta, unless the GPU sums the pulls of few bodies with a mass directly
        data.algorithm = cfg.sim.simtype_str;
        if (cfg.sim.simtype != Config::Simulation::SimType::ALL_PAIRS && !uses_tree) {
            data.algorithm += " (direct)";
        }
        data.theta = cfg.sim.theta;
        data.show_theta = uses_tree;
        data.softening_factor = cfg.sim.softening_factor;
        data.softening_length_m = cfg.sim.softening_length_m;
        data.threads = cfg.sim.threads;
        data.show_threads = cfg.sim.simtype == Config::Simulation::SimType::BARNES_HUT;
        const Config::Simulation::Realism& realism = cfg.sim.realism;
        data.realism.clear();
        for (const Config::Simulation::Realism::Option& option :
                Config::Simulation::Realism::OPTIONS) {
            if (realism.*option.on) {
                data.realism.emplace_back(option.name);
            }
        }
        data.extra_force_interval = realism.extra_force_interval;
        data.fov_deg = graphics_cfg.camera.fov_deg;
        data.vsync = graphics_cfg.vsync_enabled;
        data.max_fps = graphics_cfg.fps;
    }
    update_camera_panel();

    {
        StatsDisplayedData& data = stats_panel.data();
        data.iteration = 0;
        data.iter_per_sec = 0;
        data.frame = 0;
        data.fps = 0;
        data.elapsed_s = 0;
        data.simulated_time_s = 0;
        data.simulation_rate = std::numeric_limits<double>::quiet_NaN();
        data.epoch = epoch;
    }
    update_inspector_panel();
    update_legend_panel();

    // No primaries until an orbit needs them (body_orbit())
    primaries.assign(named_bodies.indices().size(), -1);
    named_poles.assign(named_bodies.indices().size(), {});
    for (const Config::IndexedBodyData& entry : body_data) {
        const auto rank = named_bodies.rank(static_cast<uint32_t>(entry.index));
        if (entry.data.pole && rank) {
            named_poles[*rank] = *entry.data.pole;
        }
    }
    update_groups();
    if (const auto rings = scene.take_rings()) {
        renderer.set_rings(*rings);
    }
    update_tracked_bodies();
}

void Graphics::set_input(const FrameInput& input) {
    this->input = input;
    action_log.set_time(input.time_s);
}

// How far the cursor went from a right press, which stays a click until it passes
// CLICK_MAX_DRAG_PX
void Graphics::update_select_drag() {
    if (opt_select_grabbed_pos) {
        select_grab_max_drag_px = std::max(select_grab_max_drag_px,
                sf::Vector2f(input.cursor - *opt_select_grabbed_pos).length());
    }
}

bool Graphics::is_box_selecting() const {
    return opt_select_grabbed_pos
           && select_grab_max_drag_px > Constants::Graphics::CLICK_MAX_DRAG_PX;
}

// Bodies under the cursor are looked for while it is in the window, not over the scenario hub,
// and the view isn't dragged nor a box selected. XWayland may not update the cursor position once
// it left the window.
void Graphics::update_hover_cursor() {
    hover_cursor = std::nullopt;
    if (!cursor_in_window || ImGui::GetIO().WantCaptureMouse || rig.grabbed()
            || is_box_selecting()) {
        return;
    }
    const sf::Vector2i cursor = input.cursor;
    const sf::Vector2u size = target.getSize();
    if (cursor.x >= 0 && cursor.y >= 0 && static_cast<uint32_t>(cursor.x) < size.x
            && static_cast<uint32_t>(cursor.y) < size.y) {
        hover_cursor = sf::Vector2f(cursor);
    }
}

// World trails for every body of a universe of at most WORLD_TRAILS_ALL_MAX bodies, else for those
// with a radius, which have no others, for the named bodies, and for the selected ones if there are
// at most WORLD_TRAILS_SELECTION_MAX of them
void Graphics::update_tracked_bodies() {
    using namespace Constants::Graphics;
    previously_tracked.insert(previously_tracked.end(), tracked_bodies.begin(),
            tracked_bodies.end());
    if (bodies.n <= WORLD_TRAILS_ALL_MAX) {
        tracked_bodies.resize(bodies.n);
        std::iota(tracked_bodies.begin(), tracked_bodies.end(), 0u);
        world_trails.track(tracked_bodies);
        return;
    }
    tracked_bodies = named_bodies.indices();
    for (const Cue::SizedBody& body : scene.sized()) {
        tracked_bodies.push_back(body.index);
    }
    if (selector.num_selected() <= WORLD_TRAILS_SELECTION_MAX) {
        tracked_bodies.insert(tracked_bodies.end(), selector.selected().begin(),
                selector.selected().end());
    }
    std::sort(tracked_bodies.begin(), tracked_bodies.end());
    tracked_bodies.erase(std::unique(tracked_bodies.begin(), tracked_bodies.end()),
            tracked_bodies.end());
    world_trails.track(tracked_bodies);
}

// Every named body's primary, which attractors are found from. Primaries change slowly.
void Graphics::update_primaries() {
    primaries = Orbit::find_primaries(named_bodies.indices(), bodies.mass_data(),
            scene.positions().data());
}

// A body's orbit, with its satellites, for a named, selected or hovered body: those whose
// velocities the frame has (Scene::copy()). Primaries are only refreshed while orbits
// are worked out.
std::optional<Orbit::BodyOrbit> Graphics::body_orbit(uint32_t index) {
    if (primaries_update_rate_limiter.due(input.time_s)) {
        update_primaries();
    }
    return Orbit::body_orbit(index, named_bodies.rank(index), named_bodies.indices(), primaries,
            bodies.mass_data(), scene.positions().data(), scene.velocities().data(),
            named_poles);
}

// The frame's light in absolute terms over its light relative to d_t (Cue.hpp): (d_ref / d_t)^2,
// d_ref the configured starting distance, in both projections (orthographic's scale is the
// target's, so P changes nothing)
double Graphics::exposure_gain() const {
    const double start_m = graphics_cfg.camera.distance_m;
    const double ratio = start_m / Cue::light_distance(camera.view().distance_m, start_m);
    return ratio * ratio;
}

// The heaviest body drawn under `point`: of the named bodies whose markers it is on (those drawn),
// of the disc there, and `heaviest_near`, the heaviest body within hover_radius() not behind it.
// A marker behind the disc there isn't what the window shows.
std::optional<uint32_t> Graphics::pick_body(sf::Vector2f point,
        std::optional<uint32_t> heaviest_near) const {
    const std::optional<Scene::DiscHit> hit = scene.disc_at(point);
    std::optional<uint32_t> picked = named_bodies.pick(point, scene.vertices(),
            options.body_diameter_px, options.mass_sizes);
    if (picked && hit && scene.behind(*hit, *picked)) {
        picked = std::nullopt;
    }
    for (const std::optional<uint32_t> body :
            {heaviest_near, hit ? std::optional(scene.discs()[hit->disc].index) : std::nullopt}) {
        if (body && (!picked || bodies.mass(*body) > bodies.mass(*picked))) {
            picked = body;
        }
    }
    return picked;
}

// The named bodies hidden behind discs, or with the eye inside them, and how far right of their
// centres their own discs reach: their markers give way to discs as wide, their labels go right
// of them, and hidden ones have neither (NamedBodies::set_discs())
void Graphics::update_named_discs() {
    const std::vector<uint32_t>& named = named_bodies.indices();
    named_hidden.assign(named.size(), 0);
    named_disc_reach.assign(named.size(), 0.f);
    const std::span<const Disc::Disc> discs = scene.discs();
    for (const Disc::Disc& disc : discs) {
        if (const std::optional<uint32_t> rank = named_bodies.rank(disc.index)) {
            named_disc_reach[*rank] =
                    static_cast<float>(disc.hi.x - scene.vertices()[disc.index].position.x);
        }
    }
    for (size_t rank = 0; rank < named.size() && !discs.empty(); rank++) {
        const Projection::Vec c = scene.projection().to_camera(scene.positions()[named[rank]]);
        named_hidden[rank] = std::any_of(discs.begin(), discs.end(), [&](const Disc::Disc& disc) {
            return disc.index != named[rank] && Disc::hides(disc, scene.projection(), c);
        });
    }
    for (size_t k = 0; k < scene.sized().size(); k++) {
        if (scene.look(k) == Disc::Look::INSIDE) {
            if (const std::optional<uint32_t> rank = named_bodies.rank(scene.sized()[k].index)) {
                named_hidden[*rank] = 1;
            }
        }
    }
    named_bodies.set_discs(named_hidden, named_disc_reach);
}

// The body under the hover cursor. Its velocity is read now if the frame's copy didn't.
void Graphics::update_hover(std::optional<uint32_t> heaviest_near_cursor) {
    hovered_body = hover_cursor ? pick_body(*hover_cursor, heaviest_near_cursor) : std::nullopt;
    if (hovered_body && !named_bodies.rank(*hovered_body)
            && hovered_body != selector.selected_body()) {
        scene.copy_velocity(*hovered_body);
    }
}

// What Speed and Doppler colours are relative to: what the camera follows
sf::Vector3<double> Graphics::reference_velocity() const {
    return rig.followed() ? rig.followed()->at.vel : barycentre_velocity;
}

// The colours' velocity scale, of the drawn bodies on screen, followed in log space. Too few of
// them keep the old one.
void Graphics::update_velocity_scale() {
    using namespace Constants::Graphics;
    const std::optional<float> measured = velocity_quantile(scene.vertices(),
            render_groups.visibility(), sf::Vector2f(camera.window_size()),
            options.color_mode == Config::Graphics::ColorMode::DOPPLER, velocity_samples);
    if (!measured) {
        return;
    }
    const double scale = std::max<double>(*measured, VELOCITY_SCALE_MIN);
    const double elapsed_s = input.time_s - velocity_scale_time_s;
    velocity_scale_time_s = input.time_s;
    if (velocity_scale_known) {
        velocity_scale = static_cast<float>(ToneMath::smoothed(velocity_scale, scale, elapsed_s,
                std::chrono::duration<double>(VELOCITY_SCALE_ADAPT_TIME).count()));
    }
    else {  // a new mode: its scale at once, also in the legend
        velocity_scale = static_cast<float>(scale);
        velocity_scale_known = true;
        update_legend_panel();
    }
}

// The reference grid in the x-y plane, behind the frame's discs: the bodies' light covers it
void Graphics::draw_grid() {
    if (options.grid) {
        grid.draw(target, scene.projection(), renderer.disc_cover(), scene.depth());
    }
}

// The bodies as light and their trails, in the renderer's buffers, which draw_frame() shows over
// the grid. Trails freeze while paused. Speed and Doppler write the bodies' velocities into their
// vertices, read live like their positions, in a loop of their own so that Scene::project()
// stays vectorized. The world trails are sampled every frame, and clipped beyond the reach of the
// widest one's light. The bodies with a radius go with their vertices' colours and velocities.
void Graphics::draw_bodies() {
    using ColorMode = Config::Graphics::ColorMode;
    const ColorMode color_mode = options.color_mode;
    if (color_mode == ColorMode::SPEED || color_mode == ColorMode::DOPPLER) {
        write_velocities(scene.vertices(), camera.projection(), scene.positions().data(),
                bodies.vel_data(), reference_velocity(), color_mode == ColorMode::DOPPLER);
        // At once in a new mode, so that it doesn't start with another mode's scale
        if (!velocity_scale_known || velocity_scale_rate_limiter.due(input.time_s)) {
            update_velocity_scale();
        }
        update_marker_colors();
    }
    world_trails.update(scene.vertices(),
            {.positions = scene.positions().data(), .velocities = scene.velocities().data(),
                    .reference = reference_velocity(), .frame_time_s = paused ? 0.0 : frame_time_s,
                    .fade_s = options.trails_fade.count(), .sized = scene.sized()});
    const Disc::View view = scene.disc_view();
    const double reach_px =
            Disc::trail_radius_px(view, std::numeric_limits<double>::infinity()) + 2.0;
    world_trails.build(scene.vertices(), view, sf::Vector2f(camera.window_size()),
            static_cast<float>(reach_px), color_mode, scene.depth());
    const bool perspective = scene.projection().kind == Projection::Kind::PERSPECTIVE;
    const double gain = exposure_gain();
    const std::optional<float>& locked = options.locked_white;
    HdrRenderer::Frame frame{.color_mode = color_mode,
            .body_diameter_px = options.body_diameter_px,
            .trails_fade_s = options.trails_fade.count(), .paused = paused,
            .frame_time_s = frame_time_s, .velocity_scale = velocity_scale,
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
    renderer.render(scene.vertices(), frame, world_trails.segments(), batch);
    frame_times.render.pause();
}

// Named markers wear their bodies' colours at full brightness: their group's, the ramp's at their
// speed or their velocity along the line of sight (read with their positions), or white
void Graphics::update_marker_colors() {
    using namespace Constants::Graphics;
    using ColorMode = Config::Graphics::ColorMode;
    const ColorMode color_mode = options.color_mode;
    const std::vector<uint32_t>& named = named_bodies.indices();
    marker_colors.assign(named.size(), NAMED_BODY_COLOR);
    const sf::Vector3<double> reference = reference_velocity();
    const Projection projection = camera.projection();
    for (size_t rank = 0; rank < named.size(); rank++) {
        const uint32_t index = named[rank];
        const sf::Vector3<double> v = scene.velocities()[index] - reference;
        if (color_mode == ColorMode::GROUPS) {
            const RenderGroup& group = render_groups.groups()[render_groups.of_body()[index]];
            marker_colors[rank] = Colors::display_hue(Colors::to_linear(group.color));
        }
        else if (color_mode == ColorMode::SPEED) {
            const auto t = static_cast<float>(v.length() / velocity_scale);
            marker_colors[rank] = Colors::display_hue(Colors::ramp_linear(SPEED_STOPS, t));
        }
        else if (color_mode == ColorMode::DOPPLER) {
            const double receding = v.dot(projection.line_of_sight(scene.positions()[index]));
            const auto t = static_cast<float>(0.5 + 0.5 * receding / velocity_scale);
            marker_colors[rank] = Colors::display_hue(Colors::ramp_linear(DOPPLER_STOPS, t));
        }
    }
}

// Appends an osculating orbit around its attractor's barycentre to `lines`, dashed, unless it is
// too small to see at its focus's depth. It is traced in double precision and clipped to the
// window, so it stays exact at any zoom. Its dashes carry their depths as the frame's depth codes
// measure them, for the discs they pass behind (HdrRenderer::draw_lines()).
bool Graphics::append_orbit(const Orbit::BodyOrbit& orbit, const Projection& projection,
        sf::Color color, sf::VertexArray& lines) {
    using namespace Constants::Graphics;
    const Orbit::Elements& el = orbit.elements;
    if (Orbit::extent(el) * projection.scale_at(orbit.attractor.pos) < ORBIT_MIN_SIZE_PX) {
        return false;
    }
    orbit_segments.clear();
    Orbit::trace(el, orbit.attractor.pos, projection, sf::Vector2f(camera.window_size()),
            orbit_segments, ORBIT_TOLERANCE_PX, ORBIT_CLIP_MARGIN_PX);
    const Orbit::DepthCode depth{.perspective = !scene.depth().orthographic,
            .scale = !scene.depth().active        ? 0.0
                     : scene.depth().orthographic ? scene.depth().inverse_target
                                                : 1.0 / scene.depth().inverse_target,
            .front_m = scene.depth().front_m};
    Orbit::append_dashes(orbit_segments, ORBIT_DASH_PX, ORBIT_GAP_PX, color, lines, depth);
    return true;
}

// Every named body's orbit, under the selection's, which is drawn in its own colour instead
void Graphics::draw_named_orbits() {
    if (!options.named_orbits) {
        return;
    }
    const std::optional<uint32_t> selected =
            options.selection_orbit && selection_orbit ? selector.selected_body() : std::nullopt;
    const Projection& projection = scene.projection();
    named_orbit_lines.clear();
    for (const uint32_t index : named_bodies.indices()) {
        if (index != selected) {
            if (const auto orbit = body_orbit(index)) {
                append_orbit(*orbit, projection, Constants::Graphics::NAMED_ORBIT_COLOR,
                        named_orbit_lines);
            }
        }
    }
    renderer.draw_lines(target, named_orbit_lines, projection);
}

// The selection's orbit, with its apsides, but those that a body hides
void Graphics::draw_selection_orbit() {
    using namespace Constants::Graphics;
    if (!options.selection_orbit || !selection_orbit) {
        return;
    }
    const Orbit::Elements& el = selection_orbit->elements;
    const Orbit::Vec focus = selection_orbit->attractor.pos;
    const Projection& projection = scene.projection();
    orbit_lines.clear();
    if (!append_orbit(*selection_orbit, projection, ORBIT_COLOR, orbit_lines)) {
        return;
    }
    renderer.draw_lines(target, orbit_lines, projection);
    const sf::Vector2<double> window_size = camera.window_size();

    const auto draw_apsis = [&](double nu, const char* name) {
        const Orbit::Vec apsis = focus + el.position_at(nu);
        const Orbit::Vec window_pos = projection.to_window(apsis);
        const sf::Vector2f pos(static_cast<float>(window_pos.x), static_cast<float>(window_pos.y));
        if (projection.in_front(apsis) && window_pos.x >= 0.0 && window_pos.x <= window_size.x
                && window_pos.y >= 0.0 && window_pos.y <= window_size.y
                && !scene.hides(apsis)) {
            apsis_marker.setPosition(pos);
            target.draw(apsis_marker);
            const sf::Vector2f label_pos = pos + APSIS_LABEL_OFFSET_PX;
            apsis_label.setString(name);
            apsis_label.setPosition({std::round(label_pos.x), std::round(label_pos.y)});
            target.draw(apsis_label);
        }
    };
    draw_apsis(0.0, "Pe");
    if (el.closed()) {
        draw_apsis(std::numbers::pi, "Ap");
    }
}

// Markers above the trails, so that big bodies don't paint wide trails, nearer ones over farther
// ones, then labels
void Graphics::draw_named_bodies() {
    const float base_px = options.body_diameter_px;
    const Projection projection = camera.projection();
    const std::vector<uint32_t>& named = named_bodies.indices();
    marker_depths.resize(named.size());
    for (size_t rank = 0; rank < named.size(); rank++) {
        marker_depths[rank] = projection.to_camera(scene.positions()[named[rank]]).z;
    }
    named_bodies.draw_markers(target, marker_shader, scene.vertices(), base_px,
            options.mass_sizes, marker_colors, marker_depths, selector.selection_mask(),
            options.selection_highlight);
    if (options.labels) {
        // A selected body that isn't named has a label too, unless a body hides it
        std::optional<uint32_t> selected = selector.selected_body();
        if (selected && !named_bodies.rank(*selected)
                && scene.hides(scene.positions()[*selected], selected)) {
            selected = std::nullopt;
        }
        named_bodies.draw_labels(target, scene.vertices(), base_px, options.mass_sizes,
                selected, selector.selection_mask(), options.selection_highlight);
    }
}

// Only a single body's orbit: bodies selected together may be far apart
void Graphics::update_selection_orbit() {
    const std::optional<uint32_t> body = selector.selected_body();
    selection_orbit = body ? body_orbit(*body) : std::nullopt;
}

void Graphics::update_inspector_panel() {
    InspectorDisplayedData& data = inspector_panel.data();
    data.count = 0;
    data.body.clear();
    data.mass_kg = 0.0;
    data.position_m = {};
    data.velocity_m_s = {};
    data.orbit = std::nullopt;
    if (!cached_selection_stats) {
        return;
    }
    const Selector::SelectionStats& selection = *cached_selection_stats;
    data.count = selection.n;
    data.body = bodies.id(selection.heaviest);
    data.mass_kg = selection.total_mass;
    data.position_m = selection.center_of_mass;
    data.velocity_m_s = selection.weighted_velocity;
    if (!selection_orbit) {
        return;
    }
    const Orbit::Elements& el = selection_orbit->elements;
    const auto closed = [&el](double x) { return el.closed() ? std::optional(x) : std::nullopt; };
    data.orbit = InspectorDisplayedData::Orbit{
            .attractor = bodies.id(selection_orbit->attractor.primary),
            .inner_count = selection_orbit->attractor.inner_count,
            .distance_m = el.distance,
            .relative_speed_m_s = el.speed,
            .eccentricity = el.eccentricity,
            .periapsis_m = el.periapsis,
            .semi_major_axis_m = closed(el.semi_major_axis),
            .apoapsis_m = closed(el.apoapsis),
            .period_s = closed(el.period),
            .excess_speed_m_s = el.closed() ? std::nullopt : std::optional(el.excess_speed),
            .time_to_periapsis_s = std::isfinite(el.time_to_periapsis)
                                           ? std::optional(el.time_to_periapsis)
                                           : std::nullopt,
            .inclination_rad = el.inclination,
            .equator_inclination_rad = selection_orbit->equator_inclination,
            .ascending_node_rad = el.ascending_node,
            .argument_of_periapsis_rad = el.argument_of_periapsis,
            .retrograde = selection_orbit->retrograde,
            .satellite_count = selection_orbit->satellite_count};
}

// The legend's rows, and the gradient and its scale
void Graphics::update_legend_panel() {
    using namespace Constants::Graphics;
    using ColorMode = Config::Graphics::ColorMode;
    LegendDisplayedData& data = legend_panel.data();
    const ColorMode color_mode = options.color_mode;
    data.rows.clear();
    for (const uint32_t g : render_groups.legend()) {
        const RenderGroup& group = render_groups.groups()[g];
        data.rows.push_back({.name = group.name, .count = group.count,
                .swatch = Colors::display_hue(Colors::to_linear(group.color)),
                .hidden = !group.visible});
    }
    // The bodies' colours at full brightness, as the ramps give them
    constexpr int GRADIENT_SAMPLES = 32;
    data.gradient.clear();
    if (color_mode != ColorMode::WHITE && color_mode != ColorMode::GROUPS) {
        const std::span<const sf::Color> ramp = color_mode == ColorMode::SPEED
                                                        ? std::span<const sf::Color>(SPEED_STOPS)
                                                        : std::span<const sf::Color>(DOPPLER_STOPS);
        for (int k = 0; k < GRADIENT_SAMPLES; k++) {
            const float t = static_cast<float>(k) / (GRADIENT_SAMPLES - 1);
            data.gradient.push_back(color_mode == ColorMode::DENSITY
                            ? Colors::ramp_display(DENSITY_STOPS, t)
                            : Colors::display_hue(Colors::ramp_linear(ramp, t)));
        }
    }
    data.scale = color_mode == ColorMode::SPEED ? "0 – " + LegendFormat::speed(velocity_scale)
                 : color_mode == ColorMode::DOPPLER
                         ? "±" + LegendFormat::speed(velocity_scale) + " (red recedes)"
                 : color_mode == ColorMode::DENSITY ? "low – high"
                                                    : "";
}

// After the legend's visibility or the light changed: the groups as the renderer draws them, with
// their bodies' light (their styles' radii, and their albedos while stars light the scene), and
// the panel
void Graphics::update_groups() {
    render_groups.set_light(graphics_cfg.reference_radius_m, scene.lit());
    renderer.set_groups(render_groups.groups());
    update_legend_panel();
    restart_paused_trails();
}

void Graphics::draw_selection_overlay() {
    if (is_box_selecting()) {
        sf::RectangleShape selector(sf::Vector2f(input.cursor - *opt_select_grabbed_pos));
        selector.setPosition(sf::Vector2f(*opt_select_grabbed_pos));
        selector.setFillColor(sf::Color(255, 0, 0, 64));
        selector.setOutlineColor(Constants::Graphics::SELECT_COLOR);
        selector.setOutlineThickness(1.f);
        target.draw(selector);
    }

    // In front of the near plane, hidden by no body, and on screen
    const Projection projection = camera.projection();
    if (!cached_selection_stats || !options.selection_center_of_mass
            || !projection.in_front(cached_selection_stats->center_of_mass)
            || scene.hides(cached_selection_stats->center_of_mass)) {
        return;
    }
    const sf::Vector3<double> CoM_pos =
            projection.to_window(cached_selection_stats->center_of_mass);
    const float marker_radius = options.body_diameter_px / 2.0f + 2.0f;
    const sf::Vector2<double> window_size = camera.window_size();
    if (CoM_pos.x >= -marker_radius && CoM_pos.x <= window_size.x + marker_radius
            && CoM_pos.y >= -marker_radius && CoM_pos.y <= window_size.y + marker_radius) {
        sf::CircleShape CoM_marker(marker_radius);
        CoM_marker.setOrigin({marker_radius, marker_radius});
        CoM_marker.setPosition({static_cast<float>(CoM_pos.x), static_cast<float>(CoM_pos.y)});
        CoM_marker.setFillColor(sf::Color(0, 255, 0, 255));
        target.draw(CoM_marker);
    }
}

// Around the hovered body's marker, or its splat, or its disc (its silhouette's bounds' circle)
void Graphics::draw_hover_ring() {
    if (!hovered_body) {
        return;
    }
    const uint32_t index = *hovered_body;
    const std::span<const Disc::Disc> discs = scene.discs();
    const auto disc = std::find_if(discs.begin(), discs.end(),
            [index](const Disc::Disc& disc) { return disc.index == index; });
    sf::Vector2f centre = scene.vertices()[index].position;
    float diameter = named_bodies.rank(index)
                             ? named_bodies.marker_diameter(index, options.body_diameter_px,
                                       options.mass_sizes)
                             : options.body_diameter_px;
    if (disc != discs.end()) {
        const sf::Vector2<double> half = 0.5 * (disc->hi - disc->lo);
        if (!std::isfinite(half.x + half.y)) {
            return;  // it reaches the eye's plane: no ring would go round it
        }
        centre = sf::Vector2f(0.5 * (disc->lo + disc->hi));
        diameter = std::max(diameter, 2.f * static_cast<float>(std::max(half.x, half.y)));
    }
    using namespace Constants::Graphics;
    const float radius = diameter / 2.f + HOVER_MARGIN_PX;
    // A polygon of n corners is r (1 - cos(pi / n)), about r pi^2 / (2 n^2), from its circle
    const float corners = std::numbers::pi_v<float>
            * std::sqrt(radius / (2.f * HOVER_RING_ERROR_PX));
    sf::CircleShape ring(radius, static_cast<size_t>(std::clamp(corners, HOVER_RING_CORNERS.first,
            HOVER_RING_CORNERS.second)));
    ring.setOrigin({radius, radius});
    ring.setPosition(centre);
    ring.setFillColor(sf::Color::Transparent);
    ring.setOutlineColor(HOVER_COLOR);
    ring.setOutlineThickness(1.5f);
    target.draw(ring);
}

// The hovered body's id, mass, and what it orbits or else its speed, next to the cursor
void Graphics::draw_tooltip() {
    using Constants::Graphics::TOOLTIP_OFFSET_PX;
    if (!hovered_body || !hover_cursor) {
        return;
    }
    const uint32_t index = *hovered_body;
    // Below right of the cursor, or left of it or above it if it doesn't fit there, by its size
    // when it was last drawn
    const sf::Vector2f window_size(target.getSize());
    sf::Vector2f pos = *hover_cursor + sf::Vector2f(TOOLTIP_OFFSET_PX, TOOLTIP_OFFSET_PX);
    if (pos.x + tooltip_size.x > window_size.x) {
        pos.x = hover_cursor->x - TOOLTIP_OFFSET_PX - tooltip_size.x;
    }
    if (pos.y + tooltip_size.y > window_size.y) {
        pos.y = hover_cursor->y - TOOLTIP_OFFSET_PX - tooltip_size.y;
    }
    ImGui::SetNextWindowPos({std::round(pos.x), std::round(pos.y)});
    if (ImGui::Begin("##tooltip", nullptr, Ui::OVERLAY_FLAGS | ImGuiWindowFlags_AlwaysAutoResize)) {
        // Over the panels, also those first shown after it
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        Ui::text(bodies.id(index), Ui::fonts().title, Constants::Ui::TEXT);
        if (Ui::begin_rows("##tooltip")) {
            Ui::row("Mass", InspectorFormat::mass(bodies.mass(index)));
            if (const auto orbit = body_orbit(index)) {
                Ui::row("Orbits", InspectorFormat::attractor(bodies.id(orbit->attractor.primary),
                                          orbit->attractor.inner_count));
                Ui::row("Distance", InspectorFormat::distance(orbit->elements.distance));
                Ui::row("Rel. speed", InspectorFormat::speed(orbit->elements.speed));
            }
            else {
                Ui::row("Speed", InspectorFormat::speed(bodies.vel(index).length()));
            }
            Ui::end_rows();
        }
    }
    tooltip_size = ImGui::GetWindowSize();
    ImGui::End();
}

void Graphics::update_stats() {
    const double elapsed_s = input.time_s - stats.time_s;
    if (elapsed_s > 0.0) {  // not at the first frame
        fps_calculator.register_value(static_cast<float>((frame - stats.frame) / elapsed_s));
    }
    stats = {.time_s = input.time_s, .frame = frame, .fps = fps_calculator.get_mean<float>()};
    action_log_panel.data() = action_log.entries();
}

void Graphics::draw_ui() {
    draw_selection_overlay();
    draw_hover_ring();
    panel_manager.draw(sf::Vector2f(target.getSize()));
    // Selected only, as a click selects it: going there (Z) would also make a camera that
    // follows other bodies follow it, so that one body couldn't be followed and another tracked
    if (const auto item = finder.draw(target.getSize())) {
        select_body(finder_bodies[*item]);
    }
    draw_tooltip();
}

// The config panel's camera, and the grid's spacing where it looks at the plane: what the wheel,
// P and R change. In flight its speed replaces its distance.
void Graphics::update_camera_panel() {
    ConfigDisplayedData& data = config_panel.data();
    data.projection = projection_name(camera.view().kind);
    data.camera_distance_m = camera.view().distance_m;
    data.flight_speed_m_s = rig.flight_speed();
    const std::optional<double> grid_scale = GridMath::view_scale(camera.projection());
    data.grid_spacing_m = grid_scale ? std::optional(std::pow(
                                               Constants::Graphics::GRID_SPACING_FACTOR,
                                               GridMath::full_level(*grid_scale)))
                                     : std::nullopt;
    data.window_px = sf::Vector2<uint32_t>(camera.window_size());
    data.follow = rig.name(rig.followed());
    data.track = rig.name(rig.tracked());
}

void Graphics::apply(const CameraRig::Change& change) {
    if (change.trails_shift != sf::Vector3<double>()) {
        world_trails.shift(change.trails_shift);
    }
    if (change.trails_cleared) {
        world_trails.clear();
    }
    for (uint32_t k = 0; k < change.trails_resets; k++) {
        reset_trails();
    }
    if (change.panel) {
        update_camera_panel();
    }
}

CameraRig::Selection Graphics::selection() const {
    return {.bodies = selector.selected(),
            .centre_of_mass = cached_selection_stats ? cached_selection_stats->center_of_mass
                                                     : sf::Vector3<double>()};
}

// The phosphor's trails start anew after the camera changes, but for following the selection in its
// frame: they are drawn on screen, where every body would draw a segment across the jump. The world
// trails then stand in for those of the tracked bodies up to this frame (the bodies with a radius
// have no others). A resize re-creates the renderer's buffers, with raw GL.
void Graphics::reset_trails(bool resize) {
    trail_resets++;
    world_trails.restart();
    if (resize) {
        renderer.resize(target.getSize());
        target.resetGLStates();
    }
    else {
        renderer.reset_trails();
    }
}

// While paused, the phosphor keeps the bodies' light as it was last drawn, and light no brighter
// doesn't replace it: a change of how they are drawn (the selection, their size, colours, groups
// or light) would only show once the camera moved. The trails start anew then, as after a camera
// change.
void Graphics::restart_paused_trails() {
    if (paused) {
        reset_trails();
    }
}

void Graphics::resize_view(sf::Vector2f new_size) {
    rig.resize(sf::Vector2<double>(new_size));
    target.setView(sf::View(sf::Rect<float>{{0.f, 0.f}, new_size}));
    reset_trails(true);
}

void Graphics::zoom_view(double delta, sf::Vector2i position) {
    apply(rig.zoom(delta, position));
}

void Graphics::grab_view(CameraRig::ViewDrag kind) {
    cancel_select();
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
    opt_select_grabbed_pos = position;
    select_grab_max_drag_px = 0.f;
}

// A press that grabs the view during a right press cancels the selection
void Graphics::cancel_select() {
    opt_select_grabbed_pos = std::nullopt;
}

void Graphics::release_select(sf::Vector2i position) {
    if (!opt_select_grabbed_pos) {
        return;
    }
    const sf::Vector2i press = *opt_select_grabbed_pos;
    select_grab_max_drag_px =
            std::max(select_grab_max_drag_px, sf::Vector2f(position - press).length());
    const bool click = !is_box_selecting();
    opt_select_grabbed_pos = std::nullopt;
    const bool had_selection = selector.has_selection();
    if (click) {
        // What the window shows under the press, which may not have been hovered: the last frame's
        // vertices, searched once
        if (const std::optional<uint32_t> clicked = pick_body(sf::Vector2f(press),
                    scene.heaviest_near(sf::Vector2f(press)))) {
            select_body(*clicked);
            return;
        }
    }
    // A click on empty space selects nothing, like an empty box
    const sf::Rect<float> box(sf::Vector2f(press), sf::Vector2f(position - press));
    selector.select(click ? sf::Rect<float>{} : box, render_groups.visibility());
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
    // The next frame works out the orbit, with velocities read with its positions
    selection_orbit = std::nullopt;
    inspector_update_pending = true;
    update_tracked_bodies();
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
        commands_panel.set_flight(rig.is_flying());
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
        update_legend_panel();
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
        update_legend_panel();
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
    velocity_scale_known = false;  // Speed and Doppler measure it differently
    update_marker_colors();
    update_legend_panel();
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
    update_legend_panel();
}

void Graphics::set_exposure(double ev) {
    using Constants::Graphics::EXPOSURE_EV_RANGE;
    options.exposure_ev = std::clamp(ev, EXPOSURE_EV_RANGE.first, EXPOSURE_EV_RANGE.second);
    update_legend_panel();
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
    update_primaries();
    std::vector<Finder::Item> items;
    finder_bodies.clear();
    for (size_t rank = 0; rank < named.size(); rank++) {
        if (!render_groups.visibility()[render_groups.of_body()[named[rank]]]) {
            continue;
        }
        const int32_t primary = primaries[rank];
        items.push_back({bodies.id(named[rank]),
                primary >= 0 ? std::string_view(bodies.id(named[primary])) : std::string_view()});
        finder_bodies.push_back(named[rank]);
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
    cursor_in_window = in_window;
}

void Graphics::notify_paused() {
    paused = true;
    stats_panel.data().paused = true;
    action_log.log("Simulation paused");
}

void Graphics::notify_resumed() {
    paused = false;
    stats_panel.data().paused = false;
    action_log.log("Simulation resumed");
}

void Graphics::notify_timestep_changed(double old_dt, double new_dt) {
    config_panel.data().timestep_s = new_dt;
    using Time = Log::Time;
    action_log.log(fmt::format("Dt: {} -> {}{}", Time::from<Time::Unit::S>(old_dt),
            Time::from<Time::Unit::S>(new_dt),
            config_panel.data().timestep_limited() ? ", the scenario's longest" : ""));
}

void Graphics::update_simulation_stats(const SimulationStats& sim_stats) {
    update_camera_panel();

    {
        StatsDisplayedData& data = stats_panel.data();
        data.iteration = sim_stats.iteration;
        data.iter_per_sec = sim_stats.ips;
        data.frame = stats.frame;
        data.fps = stats.fps;
        data.elapsed_s = sim_stats.real_elapsed_s;
        data.simulated_time_s = sim_stats.simulated_elapsed_s;
        data.simulation_rate = sim_stats.ips * sim_stats.timestep_s;
    }
    update_inspector_panel();
    update_legend_panel();  // the velocity scale
}

void Graphics::draw_frame() {
    frame_times.frame.resume();
    target.clear(Constants::Graphics::BG_COLOR);
    if (frame == 0) {  // none before it
        last_frame_s = stats.time_s = input.time_s;
    }
    frame_time_s = std::min(input.time_s - last_frame_s,
            std::chrono::duration<double>(Constants::Graphics::FRAME_TIME_MAX).count());
    last_frame_s = input.time_s;
    update_select_drag();
    update_hover_cursor();
    frame_times.copy.resume();
    // The velocities of the bodies whose orbits the frame works out, and of those tracked before,
    // whose world trails may take a last sample this frame
    scene.copy(tracked_bodies);
    for (const uint32_t body : previously_tracked) {
        scene.copy_velocity(body);
    }
    previously_tracked.clear();
    frame_times.copy.pause();
    cached_selection_stats = selector.has_selection() ? std::optional(selector.compute_stats())
                                                      : std::nullopt;
    apply(rig.advance({.cursor = input.cursor, .time_s = frame_time_s,
                              .trails_fade_s = options.trails_fade.count()},
            selection()));
    frame_times.project.resume();
    const std::optional<uint32_t> heaviest_near_cursor = scene.project(camera, hover_cursor);
    frame_times.project.pause();
    if (const auto rings = scene.take_rings()) {
        renderer.set_rings(*rings);
    }
    update_named_discs();
    update_hover(heaviest_near_cursor);
    update_selection_orbit();
    if (inspector_update_pending) {
        update_inspector_panel();
        inspector_update_pending = false;
    }
    draw_bodies();
    draw_grid();
    frame_times.render.resume();
    renderer.present(target);
    frame_times.render.pause();
    draw_named_orbits();
    draw_selection_orbit();
    draw_named_bodies();
    draw_ui();
    frame++;
    if (stats_update_rate_limiter.due(input.time_s)) {
        update_stats();
    }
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
            .flying = rig.is_flying(), .going = rig.is_going(), .trail_resets = trail_resets,
            .paused = paused, .selected = ids(selector.selected()),
            .followed = rig.followed() ? ids(rig.followed()->bodies) : std::vector<std::string>(),
            .tracked = rig.tracked() ? ids(rig.tracked()->bodies) : std::vector<std::string>(),
            .hovered = hovered_body ? bodies.id(*hovered_body) : "", .finding = is_finding(),
            .white_point = options.locked_white ? *options.locked_white
                                        : renderer.read_white_point() * exposure_gain(),
            .trails_frame = rig.trails_frame(), .options = options, .hidden_groups = {},
            .messages = {}, .discs = scene.discs().size(),
            .world_trail_lines = world_trails.segments().getVertexCount() / 2, .sized_bodies = {}};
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
