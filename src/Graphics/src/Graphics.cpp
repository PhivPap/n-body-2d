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

namespace {
// A number with three significant digits, without an exponent from 1000 on: "4.5", "401", "1016"
std::string three_digits(double x) {
    return x < 999.5 ? fmt::format("{:.3g}", x) : fmt::format("{:.0f}", x);  // not "1e+03"
}

// A speed with three significant digits: "230 km/s", "4.5 m/s"
std::string speed_text(double m_s) {
    const bool km = m_s >= 999.5;
    return three_digits(km ? m_s / 1000.0 : m_s) + (km ? " km/s" : " m/s");
}

// A stretch of `steps` STRETCH_FACTOR steps: "x4", "x1/4"
std::string stretch_text(int steps) {
    const auto factor = static_cast<int>(
            std::lround(std::pow(Constants::Graphics::STRETCH_FACTOR, std::abs(steps))));
    return steps >= 0 ? fmt::format("x{}", factor) : fmt::format("x1/{}", factor);
}

// The config's starting view, in radians
Camera::View config_view(const Config::Graphics::Camera& cfg) {
    using ConfigProjection = Config::Graphics::Camera::Projection;
    constexpr double DEG = std::numbers::pi / 180.0;
    return {.kind = cfg.projection == ConfigProjection::PERSPECTIVE
                            ? Projection::Kind::PERSPECTIVE
                            : Projection::Kind::ORTHOGRAPHIC,
            .target = cfg.target_m, .distance_m = cfg.distance_m, .yaw_rad = DEG * cfg.yaw_deg,
            .pitch_rad = DEG * cfg.pitch_deg, .fov_rad = DEG * cfg.fov_deg};
}

// A projection's name, as configs give it
std::string_view projection_name(Projection::Kind kind) {
    using ConfigProjection = Config::Graphics::Camera::Projection;
    return Config::Graphics::Camera::projection_to_string(kind == Projection::Kind::PERSPECTIVE
                    ? ConfigProjection::PERSPECTIVE
                    : ConfigProjection::ORTHOGRAPHIC);
}

// The heaviest of the bodies offered to it, the nearest of equal masses
struct HeaviestBody {
    std::optional<uint32_t> index;
    double mass = -1.0;
    float distance_squared = 0.f;

    void offer(uint32_t i, double body_mass, float body_distance_squared) {
        if (body_mass > mass || (body_mass == mass && body_distance_squared < distance_squared)) {
            index = i;
            mass = body_mass;
            distance_squared = body_distance_squared;
        }
    }
};

// Offers `heaviest` the bodies begin..end whose vertices are within `radius` of `point`, of the
// render groups drawn (`group_visible`), that `shown` takes (those not behind a disc there)
template <typename Shown>
void find_bodies_near(HeaviestBody& heaviest, sf::Vector2f point, float radius,
        const sf::VertexArray& vertices, const double* mass,
        const std::vector<uint8_t>& group_visible, uint64_t begin, uint64_t end, Shown shown) {
    for (uint64_t i = begin; i < end; i++) {
        const float distance_squared = (vertices[i].position - point).lengthSquared();
        if (distance_squared < radius * radius && group_visible[BodyVertex::group(vertices[i])]
                && shown(static_cast<uint32_t>(i))) {
            heaviest.offer(static_cast<uint32_t>(i), mass[i], distance_squared);
        }
    }
}

// The window positions of `n` bodies through `projection`, of kind K, which stop OFF_SCREEN_PX out
// along x and y: bodies behind the near plane go there too (NaN, which the clamp from below takes
// to -OFF_SCREEN_PX). With DEPTH, each body's code of `depth` too (Cue.hpp): in perspective at its
// distance from the eye, in orthographic at its depth. Chunks of HOVER_CHUNK_SIZE bodies with one
// within sqrt(radius_squared) of `cursor` (none for a negative radius) are passed to `search`. Each
// chunk is projected one body per lane into arrays, tested against the cursor, then interleaved
// into the vertices: projected straight into them, GCC builds the interleaved pairs and works out
// the cursor test apart (at 1M bodies, 0.57 ms against 0.45 orthographic, 0.92 against 0.63 in
// perspective). Clamping, not selecting, what is stored keeps the float conversion out of a
// branch: a conversion may trap, and the loop wouldn't vectorize. Positions are taken from the
// projection's origin first only FROM_ORIGIN, where it isn't zero: that costs the pass 5%, and the
// same with the eye's coordinates added to the sums as FMAs (registers spill).
template <Projection::Kind K, bool FROM_ORIGIN, bool DEPTH, typename Search>
void project_bodies(const Projection& projection, const Cue::Depth& depth,
        const sf::Vector3<double>* positions, sf::Vertex* vertices, uint64_t n,
        sf::Vector2f cursor, float radius_squared, Search search) {
    using namespace Constants::Graphics;
    constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
    // In camera coordinates, scaled
    const sf::Vector3<double> origin = projection.origin, eye = projection.eye,
                              right = projection.scale * projection.right,
                              down = projection.scale * projection.down;
    const sf::Vector3<double> forward = projection.forward;
    const sf::Vector2<double> axis = projection.axis_px;
    const double near_m = projection.near_m;
    alignas(64) float xs[HOVER_CHUNK_SIZE], ys[HOVER_CHUNK_SIZE];
    alignas(64) uint32_t codes[DEPTH ? HOVER_CHUNK_SIZE : 1];
    for (uint64_t begin = 0; begin < n; begin += HOVER_CHUNK_SIZE) {
        const uint64_t count = std::min(n - begin, HOVER_CHUNK_SIZE);
        const sf::Vector3<double>* chunk = positions + begin;
        for (uint64_t i = 0; i < count; i++) {
            const sf::Vector3<double> offset =
                    FROM_ORIGIN ? (chunk[i] - origin) - eye : chunk[i] - eye;
            double x = offset.dot(right), y = offset.dot(down);
            if constexpr (K == Projection::Kind::PERSPECTIVE) {
                // NaN behind the near plane: selecting between constants keeps the division, which
                // may trap, out of a branch
                const double depth = offset.dot(forward);
                const double hidden = depth >= near_m ? 0.0 : NaN;
                x = (x + hidden) / depth;
                y = (y + hidden) / depth;
            }
            xs[i] = std::min(OFF_SCREEN_PX,
                    std::max(-OFF_SCREEN_PX, static_cast<float>(x + axis.x)));
            ys[i] = std::min(OFF_SCREEN_PX,
                    std::max(-OFF_SCREEN_PX, static_cast<float>(y + axis.y)));
            if constexpr (DEPTH && K == Projection::Kind::PERSPECTIVE) {
                codes[i] = Cue::depth_bits(depth.ratio_sq(offset.dot(offset)));
            }
            else if constexpr (DEPTH) {
                codes[i] = Cue::depth_bits(depth.behind_sq(offset.dot(forward)));
            }
        }
        bool near = false;
        for (uint64_t i = 0; i < count; i++) {
            const float dx = xs[i] - cursor.x, dy = ys[i] - cursor.y;
            near |= dx * dx + dy * dy < radius_squared;
        }
        for (uint64_t i = 0; i < count; i++) {
            vertices[begin + i].position = {xs[i], ys[i]};
            if constexpr (DEPTH) {
                BodyVertex::set_depth(vertices[begin + i], static_cast<uint16_t>(codes[i]));
            }
        }
        if (near) {
            search(begin, begin + count);
        }
    }
}
}  // namespace

 Graphics::Graphics(const Config& cfg, const Bodies& bodies,
        std::span<const Config::IndexedBodyData> body_data,
        std::optional<std::chrono::sys_seconds> epoch, std::optional<double> timestep_max_s,
        bool uses_tree, sf::RenderTarget& target)
        : graphics_cfg(cfg.graphics), bodies(bodies),
          body_positions_cache(bodies.pos_data(), bodies.pos_data() + bodies.n),
          body_velocities_cache(bodies.n), body_vertex_array(sf::PrimitiveType::Points, bodies.n),
          target(target),
          camera(config_view(graphics_cfg.camera), sf::Vector2<double>(target.getSize())),
          selector(bodies, body_positions_cache, body_vertex_array),
          apsis_label(Text::font(), "", Constants::Graphics::APSIS_CHARACTER_SIZE) {
    target.setView(sf::View(sf::FloatRect({0.f, 0.f}, sf::Vector2f(target.getSize()))));

    // A default vertex is white, which decodes as render group 255
    for (uint64_t i = 0; i < body_vertex_array.getVertexCount(); i++) {
        BodyVertex::set_group(body_vertex_array[i], render_groups.of_body()[i]);
    }
    selector.set_show(selection_show);
    renderer.set_groups(render_groups.groups());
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
    panel_manager.register_panel(&config_panel, PanelManager::Position::TOP_LEFT);
    panel_manager.register_panel(&stats_panel, PanelManager::Position::TOP_LEFT);
    panel_manager.register_panel(&commands_panel, PanelManager::Position::TOP_RIGHT);
    panel_manager.register_panel(&inspector_panel, PanelManager::Position::TOP_RIGHT);
    panel_manager.register_panel(&action_log_panel, PanelManager::Position::BOTTOM_RIGHT);
    panel_manager.register_panel(&legend_panel, PanelManager::Position::BOTTOM_LEFT);
    config_panel.set_visible(graphics_cfg.show_config_panel);
    stats_panel.set_visible(graphics_cfg.show_stats_panel);
    commands_panel.set_visible(graphics_cfg.show_commands_panel);
    inspector_panel.set_visible(graphics_cfg.show_inspector_panel);
    action_log_panel.set_visible(graphics_cfg.show_action_log_panel);
    legend_panel.set_visible(graphics_cfg.show_legend_panel);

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
        data.grid = show_grid;
        data.max_fps = graphics_cfg.fps;
        data.selection_show = selection_show;
        data.selection_show_center_of_mass = selection_show_center_of_mass;
        data.selection_show_orbit = selection_show_orbit;
        data.show_labels = show_labels;
        data.show_named_orbits = show_named_orbits;
        data.body_diameter_px = body_diameter_pixels;
        data.scale_named_by_mass = scale_named_by_mass;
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
        const auto index = static_cast<uint32_t>(entry.index);
        const auto rank = named_bodies.rank(index);
        if (entry.data.pole && rank) {
            named_poles[*rank] = *entry.data.pole;
        }
        if (entry.data.radius_m) {
            add_sized_body(index, *entry.data.radius_m);
        }
    }
    // Named bodies without a radius get one from their masses (BodyRadius.hpp): black holes
    // their horizons'
    for (const uint32_t index : named_bodies.indices()) {
        if (!body_radii.contains(index) && bodies.mass(index) > 0.0) {
            add_sized_body(index, BodyRadius::from_mass_m(bodies.mass(index)));
        }
    }
    std::sort(sized_bodies.begin(), sized_bodies.end(),
            [](const Cue::SizedBody& a, const Cue::SizedBody& b) { return a.index < b.index; });
    sized_looks.assign(sized_bodies.size(), Disc::Look::POINT);
    classify_light(body_data);
    update_groups();
    make_shadow_scene();
    update_tracked_bodies();
}

// What each sized body does with light (Lighting.hpp): a star glows and lights the others, a black
// hole is dark, any other body reflects, at its albedo in the Bodies section or the default
void Graphics::classify_light(std::span<const Config::IndexedBodyData> body_data) {
    std::unordered_map<uint32_t, double> albedos;
    for (const Config::IndexedBodyData& entry : body_data) {
        if (entry.data.albedo) {
            albedos[static_cast<uint32_t>(entry.index)] = *entry.data.albedo;
        }
    }
    for (size_t k = 0; k < sized_bodies.size(); k++) {
        const uint32_t index = sized_bodies[k].index;
        const double solar_masses = bodies.mass(index) / BodyRadius::SOLAR_MASS_KG;
        const bool star = solar_masses >= BodyRadius::STAR_MASS_MIN_SOLAR
                          && solar_masses <= BodyRadius::STAR_MASS_MAX_SOLAR;
        sized_light.push_back(BodyRadius::black_hole(bodies.mass(index)) ? Light::DARK
                              : star                                     ? Light::GLOWS
                                                                         : Light::REFLECTS);
        // Over its group's light, which every body of the group is drawn with
        // (RenderGroups::set_light())
        const std::optional<double> group_albedo =
                render_groups.groups()[render_groups.of_body()[index]].albedo;
        const auto albedo = albedos.find(index);
        sized_albedo.push_back(
                (albedo != albedos.end() ? albedo->second : Lighting::DEFAULT_ALBEDO)
                * (group_albedo && *group_albedo > 0.0 ? Lighting::DEFAULT_ALBEDO / *group_albedo
                                                       : 1.0));
        if (star) {
            star_ranks.push_back(k);
        }
    }
    std::sort(star_ranks.begin(), star_ranks.end(), [this](size_t a, size_t b) {
        return sized_bodies[a].radius_m > sized_bodies[b].radius_m;
    });
    const auto unlit = std::count_if(sized_light.begin(), sized_light.end(),
            [](Light light) { return light != Light::REFLECTS; });
    has_reflectors = bodies.n > static_cast<uint32_t>(unlit);
}

// What may cast shadows where stars light the scene (Shadow.hpp): the bodies with a radius, and
// as rings the particles of the groups whose style gives them one, each a sphere's cross-section
void Graphics::make_shadow_scene() {
    if (star_ranks.empty()) {
        return;
    }
    std::vector<Shadow::Caster> casters;
    for (size_t k = 0; k < sized_bodies.size(); k++) {
        const Cue::SizedBody& body = sized_bodies[k];
        casters.push_back({.index = body.index, .radius_m = body.radius_m,
                .mass = bodies.mass(body.index), .star = sized_light[k] == Light::GLOWS});
    }
    std::vector<double> cross_sections;
    for (const RenderGroup& group : render_groups.groups()) {
        const double radius_m = group.radius_m.value_or(0.0);
        cross_sections.push_back(std::numbers::pi * radius_m * radius_m);
    }
    shadow_scene.emplace(std::move(casters), render_groups.of_body(), std::move(cross_sections));
    shadow_scene->measure(bodies.pos_data(), bodies.mass_data());
    renderer.set_rings(shadow_scene->ring_texels());
}

bool Graphics::lit() const {
    return sunlit && !star_ranks.empty();
}

// The stars a lit scene doesn't meter (HdrRenderer::Frame::unmetered): their discs, or their
// points, two pixels wider, on screen
void Graphics::add_unmetered_stars(HdrRenderer::Frame& frame) const {
    using Constants::Graphics::OFF_SCREEN_PX;
    for (const size_t k : star_ranks) {
        if (frame.unmetered_count == static_cast<int>(Lighting::UNMETERED_MAX)) {
            return;
        }
        const uint32_t index = sized_bodies[k].index;
        const sf::Vector2f at = body_vertex_array[index].position;
        if (!(std::abs(at.x) < OFF_SCREEN_PX && std::abs(at.y) < OFF_SCREEN_PX)) {
            continue;
        }
        double radius_px = body_diameter_pixels / 2.0;
        for (const Disc::Disc& disc : discs) {
            if (disc.index == index) {
                radius_px = disc.radius_px;
            }
        }
        frame.unmetered[frame.unmetered_count++] = {at.x, at.y,
                static_cast<float>(std::min(radius_px, 1e7) + 2.0)};
    }
}

// A body drawn with a radius, (radius / R_ref)^2 as bright, or none at all if it is a black hole.
// In a group with a radius, which gives every body of it that radius' light
// (RenderGroups::set_light()), its own radius against the group's makes that.
void Graphics::add_sized_body(uint32_t index, double radius_m) {
    body_radii[index] = radius_m;
    const std::optional<double> group_radius_m =
            render_groups.groups()[render_groups.of_body()[index]].radius_m;
    const float size_log2 =
            BodyRadius::black_hole(bodies.mass(index))
                    ? -std::numeric_limits<float>::infinity()
                    : Cue::size_log2(radius_m,
                              group_radius_m.value_or(graphics_cfg.reference_radius_m));
    sized_bodies.push_back({.index = index, .size_code = Cue::size_code(size_log2),
            .size_log2 = size_log2, .radius_m = radius_m});
    BodyVertex::set_size(body_vertex_array[index], sized_bodies.back().size_code);
}

void Graphics::set_input(const FrameInput& input) {
    this->input = input;
    action_log.set_time(input.time_s);
}

// While the view is grabbed, the cursor's motion since the last frame turns the camera, pans it or
// looks around: taken in gradually (Drag), so that the view moves smoothly, and comes to rest
// shortly after the release
void Graphics::drag_view() {
    if (opt_view_grabbed_pos) {
        drag.add(sf::Vector2<double>(input.cursor - *opt_view_grabbed_pos));
        opt_view_grabbed_pos = input.cursor;
    }
    const sf::Vector2<double> step = drag.take(frame_time_s);
    if (step == sf::Vector2<double>()) {
        return;
    }
    if (view_drag == ViewDrag::TURN) {
        camera.orbit(step);
    }
    else if (view_drag == ViewDrag::PAN) {
        camera.pan(step);
    }
    else {
        camera.look(step);
    }
    reset_trails();
}

// In flight, the camera moves by the frame's flight: like any other move, it stops a go-to
void Graphics::fly() {
    if (flying && flight.advance(camera, frame_time_s)) {
        go_to.reset();
        reset_trails();
    }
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
    if (!cursor_in_window || ImGui::GetIO().WantCaptureMouse || opt_view_grabbed_pos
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

// The velocities of the bodies whose orbits the frame works out, read right after the positions:
// at a million steps a second, a moon's velocity read a few hundred microseconds later is some
// way further round its orbit, which then looks eccentric. The tracked bodies' (the named ones,
// the attractors' and A's, and the selected ones, a single body's or a small selection's, see
// update_tracked_bodies()), and those of the bodies tracked before, whose world trails may take a
// last sample this frame; update_hover() reads the hovered body's, which only the tooltip's
// distance and speed show. While the simulation runs, velocities still lag positions by half a
// step, which the elements reflect slightly.
void Graphics::snapshot_velocities() {
    for (const std::vector<uint32_t>* indices : {&tracked_bodies, &previously_tracked}) {
        for (const uint32_t index : *indices) {
            body_velocities_cache[index] = bodies.vel(index);
        }
    }
    previously_tracked.clear();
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
    for (const Cue::SizedBody& body : sized_bodies) {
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
            body_positions_cache.data());
}

// A body's orbit, with its satellites, for a named, selected or hovered body: those whose
// velocities the frame read (snapshot_velocities()). Primaries are only refreshed while orbits
// are worked out.
std::optional<Orbit::BodyOrbit> Graphics::body_orbit(uint32_t index) {
    if (primaries_update_rate_limiter.due(input.time_s)) {
        update_primaries();
    }
    return Orbit::body_orbit(index, named_bodies.rank(index), named_bodies.indices(), primaries,
            bodies.mass_data(), body_positions_cache.data(), body_velocities_cache.data(),
            named_poles);
}

// How far from a body's centre the cursor is on it: bodies drawn bigger give it more room
float Graphics::hover_radius() const {
    using namespace Constants::Graphics;
    return std::max(HOVER_RADIUS_PX, body_diameter_pixels / 2.f + HOVER_MARGIN_PX);
}

// What decides which bodies are drawn at their real size: the splats
Disc::View Graphics::disc_view(const Projection& projection) const {
    return {.projection = projection,
            .body_diameter_px = static_cast<double>(body_diameter_pixels)};
}

// The distance the frame's light is relative to, d_t (Cue.hpp)
double Graphics::light_distance() const {
    return Cue::light_distance(camera.view().distance_m, graphics_cfg.camera.distance_m);
}

// The frame's light in absolute terms over its light relative to d_t (Cue.hpp): (d_ref / d_t)^2,
// d_ref the configured starting distance, in both projections (orthographic's scale is the
// target's, so P changes nothing)
double Graphics::exposure_gain() const {
    const double ratio = graphics_cfg.camera.distance_m / light_distance();
    return ratio * ratio;
}

// The bodies at their real size this frame (Disc.hpp), at most DISCS_MAX of them (the others stay
// points), and the depth codes the frame takes: in perspective always (the light's falloff), in
// orthographic while discs show, measured behind a plane two radii in front of the nearest
void Graphics::update_discs() {
    disc_projection = camera.projection();
    const Disc::View view = disc_view(disc_projection);
    const sf::Vector2<double> window_size = camera.window_size();
    discs.clear();
    disc_lit.clear();
    disc_sized.clear();
    for (size_t k = 0; k < sized_bodies.size(); k++) {
        const Cue::SizedBody& body = sized_bodies[k];
        const Projection::Vec centre = disc_projection.to_camera(body_positions_cache[body.index]);
        sized_looks[k] = Disc::look(view, centre, body.radius_m);
        if (sized_looks[k] != Disc::Look::DISC
                || !render_groups.visibility()[render_groups.of_body()[body.index]]) {
            continue;
        }
        if (discs.size() == Constants::Graphics::DISCS_MAX) {
            sized_looks[k] = Disc::Look::POINT;
        }
        else if (auto disc = Disc::make(view, body.index, centre, body.radius_m, window_size)) {
            discs.push_back(*disc);
            disc_lit.push_back(lit() && sized_light[k] == Light::REFLECTS);
            disc_sized.push_back(k);
        }
    }
    if (camera.view().kind == Projection::Kind::PERSPECTIVE) {
        depth_codes = Cue::depth(light_distance(), true);
    }
    else if (!discs.empty()) {
        double front_m = std::numeric_limits<double>::infinity();
        for (const Disc::Disc& disc : discs) {
            front_m = std::min(front_m, disc.centre.z - 2.0 * disc.radius_m);
        }
        depth_codes = Cue::orthographic_depth(light_distance(), front_m);
    }
    else {
        depth_codes = {};
    }
}

// The bodies' window positions and depth codes, and the heaviest body within hover_radius() of the
// hover cursor (the nearest of equal masses), but behind a disc there. The vectorized projection
// also tells whether chunks of bodies have one near the cursor, with a pixel to spare for the
// rounding of the search's own sums, and only those chunks are searched: a search in the pass
// would keep it from vectorizing. It works out the depth codes only while the frame takes them
// (update_discs()), so that they cost nothing otherwise: the renderer's k is 0 then, and no disc
// reads them.
std::optional<uint32_t> Graphics::transform_bodies() {
    using Kind = Projection::Kind;
    if (bodies.n == 0) {
        return std::nullopt;
    }
    const Projection& projection = disc_projection;
    const Cue::Depth& depth = depth_codes;
    const float radius = hover_radius();
    const sf::Vector2f cursor = hover_cursor.value_or(sf::Vector2f());
    const float radius_squared = hover_cursor ? (radius + 1.f) * (radius + 1.f) : -1.f;
    const std::optional<DiscHit> hit = hover_cursor ? disc_at(*hover_cursor) : std::nullopt;
    HeaviestBody heaviest;
    const auto search = [&](uint64_t begin, uint64_t end) {
        find_bodies_near(heaviest, *hover_cursor, radius, body_vertex_array, bodies.mass_data(),
                render_groups.visibility(), begin, end,
                [&](uint32_t i) { return !eye_inside(i) && (!hit || !behind(*hit, i)); });
    };
    const sf::Vector3<double>* positions = body_positions_cache.data();
    sf::Vertex* vertices = &body_vertex_array[0];
    const bool from_origin = projection.origin != sf::Vector3<double>();
    const bool perspective = projection.kind == Kind::PERSPECTIVE;
    if (depth.active && perspective && from_origin) {
        project_bodies<Kind::PERSPECTIVE, true, true>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (depth.active && perspective) {
        project_bodies<Kind::PERSPECTIVE, false, true>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (depth.active && from_origin) {
        project_bodies<Kind::ORTHOGRAPHIC, true, true>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (depth.active) {
        project_bodies<Kind::ORTHOGRAPHIC, false, true>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (perspective && from_origin) {
        project_bodies<Kind::PERSPECTIVE, true, false>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (perspective) {
        project_bodies<Kind::PERSPECTIVE, false, false>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else if (from_origin) {
        project_bodies<Kind::ORTHOGRAPHIC, true, false>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    else {
        project_bodies<Kind::ORTHOGRAPHIC, false, false>(projection, depth, positions, vertices,
                bodies.n, cursor, radius_squared, search);
    }
    update_reflected_light();
    update_sized_vertices();
    return heaviest.index;
}

// Sunlit, every body's size code from its reflected light (Lighting.hpp) in one pass, which the
// sized bodies' then replace: the stars and their positions this frame, and what shadows the
// bodies (Shadow.hpp: the scene kept up, the rings uploaded again once measured anew). Out of line:
// inlined with the shadows into transform_bodies(), it made the projection's loops 5% slower
// (galaxy-collision, no star: 0.99 -> 1.03 ms at 1M bodies) by where they then lay.
[[gnu::noinline]] void Graphics::update_reflected_light() {
    lights.clear();
    if (!lit()) {
        return;
    }
    for (size_t s = 0; s < std::min<size_t>(star_ranks.size(), Lighting::LIGHTS_MAX); s++) {
        const Cue::SizedBody& star = sized_bodies[star_ranks[s]];
        lights.push_back({.position = body_positions_cache[star.index], .radius_m = star.radius_m});
    }
    if (shadow_scene->refresh(body_positions_cache.data(), bodies.mass_data())) {
        renderer.set_rings(shadow_scene->ring_texels());
    }
    shadows = shadow_scene->frame(body_positions_cache.data(), lights, disc_projection,
            render_groups.visibility());
    reflected_codes.resize(bodies.n);
    Lighting::reflected_codes(body_positions_cache.data(), bodies.n, lights,
            Lighting::DEFAULT_ALBEDO, disc_projection, reflected_codes.data(), &shadows);
    for (uint32_t i = 0; i < bodies.n; i++) {
        BodyVertex::set_size(body_vertex_array[i], reflected_codes[i]);
    }
}

// The sized bodies' codes, after transform_bodies() gave every body its own: depths at least their
// radii away from the eye, flagged as drawn apart (BodyVertex::SIZED); their light (the size
// factor's, a lit body's reflected light as a point, less what its host's shadow takes, its albedo
// as a disc, which the renderer shades and shadows)
void Graphics::update_sized_vertices() {
    const bool lighting = lit();
    for (size_t k = 0; k < sized_bodies.size(); k++) {
        Cue::SizedBody& body = sized_bodies[k];
        const Projection::Vec position = body_positions_cache[body.index];
        uint16_t code = Cue::DEPTH_NEUTRAL;
        if (depth_codes.active) {
            code = depth_codes.code(disc_projection.to_camera(position), body.radius_m);
        }
        sf::Vertex& vertex = body_vertex_array[body.index];
        BodyVertex::set_depth(vertex, code | BodyVertex::SIZED);
        uint8_t size = body.size_code;
        if (lighting && sized_light[k] == Light::REFLECTS) {
            std::array<double, Lighting::LIGHTS_MAX> seen;
            for (uint32_t s = 0; s < lights.size(); s++) {
                seen[s] = shadows.visible(body.index, s, position);
            }
            const double light = Lighting::reflected(position, lights, sized_albedo[k],
                    disc_projection, std::span(seen).first(lights.size()));
            const float light_log2 = light > 0.0 ? static_cast<float>(std::log2(light))
                                                 : -std::numeric_limits<float>::infinity();
            size = sized_looks[k] == Disc::Look::POINT
                           ? Cue::size_code(body.size_log2 + light_log2)
                           : Cue::size_code(body.size_log2
                                            + static_cast<float>(std::log2(sized_albedo[k])));
        }
        BodyVertex::set_size(vertex, size);
    }
}

std::optional<Graphics::DiscHit> Graphics::disc_at(sf::Vector2f point) const {
    std::optional<DiscHit> nearest;
    for (size_t k = 0; k < discs.size(); k++) {
        const std::optional<double> distance =
                Disc::hit(discs[k], disc_projection, sf::Vector2<double>(point));
        if (distance && (!nearest || *distance < nearest->distance)) {
            nearest = DiscHit{.disc = k, .distance = *distance};
        }
    }
    return nearest;
}

// Whether the eye is inside a body with a radius, which then shows nothing of itself: neither
// its disc nor its point, its marker or its label, and nothing to hover or click
bool Graphics::eye_inside(uint32_t body) const {
    const Cue::SizedBody* sized = Cue::find_sized(sized_bodies, body);
    return sized && sized_looks[sized - sized_bodies.data()] == Disc::Look::INSIDE;
}

// Whether a body is farther along the line of sight than where it meets the disc it hit
bool Graphics::behind(const DiscHit& hit, uint32_t body) const {
    return body != discs[hit.disc].index
           && Disc::distance(disc_projection, disc_projection.to_camera(body_positions_cache[body]))
                      > hit.distance;
}

// The heaviest body within hover_radius() of a window position, but behind a disc there or with
// the eye inside it, as the last frame drew them: every body searched
std::optional<uint32_t> Graphics::heaviest_near(sf::Vector2f point) const {
    const std::optional<DiscHit> hit = disc_at(point);
    HeaviestBody heaviest;
    find_bodies_near(heaviest, point, hover_radius(), body_vertex_array, bodies.mass_data(),
            render_groups.visibility(), 0, bodies.n,
            [&](uint32_t i) { return !eye_inside(i) && (!hit || !behind(*hit, i)); });
    return heaviest.index;
}

// The heaviest body drawn under `point`: of the named bodies whose markers it is on (those drawn),
// of the disc there, and `heaviest_near`, the heaviest body within hover_radius() not behind it.
// A marker behind the disc there isn't what the window shows.
std::optional<uint32_t> Graphics::pick_body(sf::Vector2f point,
        std::optional<uint32_t> heaviest_near) const {
    const std::optional<DiscHit> hit = disc_at(point);
    std::optional<uint32_t> picked =
            named_bodies.pick(point, body_vertex_array, body_diameter_pixels, scale_named_by_mass);
    if (picked && hit && behind(*hit, *picked)) {
        picked = std::nullopt;
    }
    for (const std::optional<uint32_t> body :
            {heaviest_near, hit ? std::optional(discs[hit->disc].index) : std::nullopt}) {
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
    for (const Disc::Disc& disc : discs) {
        if (const std::optional<uint32_t> rank = named_bodies.rank(disc.index)) {
            named_disc_reach[*rank] =
                    static_cast<float>(disc.hi.x - body_vertex_array[disc.index].position.x);
        }
    }
    for (size_t rank = 0; rank < named.size() && !discs.empty(); rank++) {
        const Projection::Vec c = disc_projection.to_camera(body_positions_cache[named[rank]]);
        named_hidden[rank] = std::any_of(discs.begin(), discs.end(), [&](const Disc::Disc& disc) {
            return disc.index != named[rank] && Disc::hides(disc, disc_projection, c);
        });
    }
    for (size_t k = 0; k < sized_bodies.size(); k++) {
        if (sized_looks[k] == Disc::Look::INSIDE) {
            if (const std::optional<uint32_t> rank = named_bodies.rank(sized_bodies[k].index)) {
                named_hidden[*rank] = 1;
            }
        }
    }
    named_bodies.set_discs(named_hidden, named_disc_reach);
}

// The body under the hover cursor. Its velocity is read now if snapshot_velocities() didn't.
void Graphics::update_hover(std::optional<uint32_t> heaviest_near_cursor) {
    hovered_body = hover_cursor ? pick_body(*hover_cursor, heaviest_near_cursor) : std::nullopt;
    if (hovered_body && !named_bodies.rank(*hovered_body)
            && hovered_body != selector.selected_body()) {
        body_velocities_cache[*hovered_body] = bodies.vel(*hovered_body);
    }
}

// What Speed and Doppler colours are relative to: what the camera follows
sf::Vector3<double> Graphics::reference_velocity() const {
    return followed ? followed->at.vel : barycentre_velocity;
}

// The colours' velocity scale, of the drawn bodies on screen, followed in log space. Too few of
// them keep the old one.
void Graphics::update_velocity_scale() {
    using namespace Constants::Graphics;
    const std::optional<float> measured = velocity_quantile(body_vertex_array,
            render_groups.visibility(), sf::Vector2f(camera.window_size()),
            color_mode == Config::Graphics::ColorMode::DOPPLER, velocity_samples);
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
    if (show_grid) {
        grid.draw(target, disc_projection, renderer.disc_cover(), depth_codes);
    }
}

// The bodies as light and their trails, in the renderer's buffers, which draw_frame() shows over
// the grid. Trails freeze while paused. Speed and Doppler write the bodies' velocities into their
// vertices, read live like their positions, in a loop of their own so that transform_bodies()
// stays vectorized. The world trails are sampled every frame, and clipped beyond the reach of the
// widest one's light. The bodies with a radius go with their vertices' colours and velocities.
void Graphics::draw_bodies() {
    using ColorMode = Config::Graphics::ColorMode;
    if (color_mode == ColorMode::SPEED || color_mode == ColorMode::DOPPLER) {
        write_velocities(body_vertex_array, camera.projection(), body_positions_cache.data(),
                bodies.vel_data(), reference_velocity(), color_mode == ColorMode::DOPPLER);
        // At once in a new mode, so that it doesn't start with another mode's scale
        if (!velocity_scale_known || velocity_scale_rate_limiter.due(input.time_s)) {
            update_velocity_scale();
        }
        update_marker_colors();
    }
    world_trails.update(body_vertex_array,
            {.positions = body_positions_cache.data(), .velocities = body_velocities_cache.data(),
                    .reference = reference_velocity(), .frame_time_s = paused ? 0.0 : frame_time_s,
                    .fade_s = trails_fade.count(), .sized = sized_bodies});
    const Disc::View view = disc_view(disc_projection);
    const double reach_px =
            Disc::trail_radius_px(view, std::numeric_limits<double>::infinity()) + 2.0;
    world_trails.build(body_vertex_array, view, sf::Vector2f(camera.window_size()),
            static_cast<float>(reach_px), color_mode, depth_codes);
    // The bodies with a radius: those that look like points, and the discs, in a lit scene with
    // the shadows on the lit ones, over d_t as the lights are
    const double inverse_target = 1.0 / light_distance();
    disc_batch.clear();
    for (size_t k = 0; k < sized_bodies.size(); k++) {
        if (sized_looks[k] == Disc::Look::POINT) {
            sf::Vertex point = body_vertex_array[sized_bodies[k].index];
            BodyVertex::set_depth(point, BodyVertex::depth(point) & ~BodyVertex::SIZED);
            disc_batch.points.append(point);
        }
    }
    for (size_t k = 0; k < discs.size(); k++) {
        Disc::append(disc_batch, discs[k], body_vertex_array[discs[k].index], disc_projection,
                depth_codes, camera.window_size(), disc_lit[k]);
        if (disc_lit[k]) {
            shadows.append_disc(disc_batch.shadows, discs[k].index,
                    body_positions_cache[discs[k].index], discs[k].radius_m, disc_projection,
                    inverse_target);
        }
        else if (lit()) {
            disc_batch.shadows.resize(disc_batch.shadows.size() + Shadow::DISC_TEXELS);
        }
    }
    const bool perspective = disc_projection.kind == Projection::Kind::PERSPECTIVE;
    const double gain = exposure_gain();
    HdrRenderer::Frame frame{.color_mode = color_mode, .body_diameter_px = body_diameter_pixels,
            .trails_fade_s = trails_fade.count(), .paused = paused, .frame_time_s = frame_time_s,
            .velocity_scale = velocity_scale, .exposure_ev = exposure_ev,
            .locked_white = locked_white ? std::optional(static_cast<float>(*locked_white / gain))
                                         : std::nullopt,
            .stretch = std::pow(Constants::Graphics::STRETCH_FACTOR,
                    static_cast<float>(stretch_steps)),
            .bloom = bloom,
            .depth_cue = perspective ? Constants::Graphics::CUE_DEPTH_EXPONENT : 0.f,
            .exposure_gain = gain};
    // The stars, as lit discs take them: camera coordinates and radii over d_t
    for (const Lighting::Star& star : lights) {
        const Projection::Vec c = disc_projection.to_camera(star.position) * inverse_target;
        frame.lights[frame.light_count++] = sf::Glsl::Vec4(static_cast<float>(c.x),
                static_cast<float>(c.y), static_cast<float>(c.z),
                static_cast<float>(star.radius_m * inverse_target));
    }
    if (lit() && has_reflectors) {
        frame.reflected = true;
        add_unmetered_stars(frame);
    }
    // How far the white point goes to that of the light on discs, by the largest disc it meters:
    // not a lit scene's stars, which it leaves out, nor black holes, which give no light
    double largest_px = 0.0;
    for (size_t k = 0; k < discs.size(); k++) {
        const Light light = sized_light[disc_sized[k]];
        if (light == Light::REFLECTS || (light == Light::GLOWS && !frame.reflected)) {
            largest_px = std::max(largest_px, discs[k].radius_px);
        }
    }
    frame.disc_white_share = ToneMath::disc_white_share(largest_px);
    frame_times.render.resume();
    renderer.render(body_vertex_array, frame, world_trails.segments(), disc_batch);
    frame_times.render.pause();
}

// Whether a body at its real size hides a world position: behind its disc's sphere's near
// surface or inside it (but the disc of the body `except`, whose own position it is), or inside a
// body that the eye is inside too, which shows nothing of itself
bool Graphics::hidden_by_body(sf::Vector3<double> position, std::optional<uint32_t> except) const {
    const Projection::Vec c = disc_projection.to_camera(position);
    if (std::any_of(discs.begin(), discs.end(), [&](const Disc::Disc& disc) {
            return disc.index != except && Disc::hides(disc, disc_projection, c);
        })) {
        return true;
    }
    for (size_t k = 0; k < sized_bodies.size(); k++) {
        const Cue::SizedBody& body = sized_bodies[k];
        if (sized_looks[k] == Disc::Look::INSIDE
                && (position - body_positions_cache[body.index]).lengthSquared()
                           < body.radius_m * body.radius_m) {
            return true;
        }
    }
    return false;
}

// Named markers wear their bodies' colours at full brightness: their group's, the ramp's at their
// speed or their velocity along the line of sight (read with their positions), or white
void Graphics::update_marker_colors() {
    using namespace Constants::Graphics;
    using ColorMode = Config::Graphics::ColorMode;
    const std::vector<uint32_t>& named = named_bodies.indices();
    marker_colors.assign(named.size(), NAMED_BODY_COLOR);
    const sf::Vector3<double> reference = reference_velocity();
    const Projection projection = camera.projection();
    for (size_t rank = 0; rank < named.size(); rank++) {
        const uint32_t index = named[rank];
        const sf::Vector3<double> v = body_velocities_cache[index] - reference;
        if (color_mode == ColorMode::GROUPS) {
            const RenderGroup& group = render_groups.groups()[render_groups.of_body()[index]];
            marker_colors[rank] = Colors::display_hue(Colors::to_linear(group.color));
        }
        else if (color_mode == ColorMode::SPEED) {
            const auto t = static_cast<float>(v.length() / velocity_scale);
            marker_colors[rank] = Colors::display_hue(Colors::ramp_linear(SPEED_STOPS, t));
        }
        else if (color_mode == ColorMode::DOPPLER) {
            const double receding = v.dot(projection.line_of_sight(body_positions_cache[index]));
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
    const Orbit::DepthCode depth{.perspective = !depth_codes.orthographic,
            .scale = !depth_codes.active        ? 0.0
                     : depth_codes.orthographic ? depth_codes.inverse_target
                                                : 1.0 / depth_codes.inverse_target,
            .front_m = depth_codes.front_m};
    Orbit::append_dashes(orbit_segments, ORBIT_DASH_PX, ORBIT_GAP_PX, color, lines, depth);
    return true;
}

// Every named body's orbit, under the selection's, which is drawn in its own colour instead
void Graphics::draw_named_orbits() {
    if (!show_named_orbits) {
        return;
    }
    const std::optional<uint32_t> selected =
            selection_show_orbit && selection_orbit ? selector.selected_body() : std::nullopt;
    const Projection& projection = disc_projection;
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
    if (!selection_show_orbit || !selection_orbit) {
        return;
    }
    const Orbit::Elements& el = selection_orbit->elements;
    const Orbit::Vec focus = selection_orbit->attractor.pos;
    const Projection& projection = disc_projection;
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
                && !hidden_by_body(apsis)) {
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
    const float base_px = body_diameter_pixels;
    const Projection projection = camera.projection();
    const std::vector<uint32_t>& named = named_bodies.indices();
    marker_depths.resize(named.size());
    for (size_t rank = 0; rank < named.size(); rank++) {
        marker_depths[rank] = projection.to_camera(body_positions_cache[named[rank]]).z;
    }
    named_bodies.draw_markers(target, marker_shader, body_vertex_array, base_px,
            scale_named_by_mass, marker_colors, marker_depths, selector.selection_mask(),
            selection_show);
    if (show_labels) {
        // A selected body that isn't named has a label too, unless a body hides it
        std::optional<uint32_t> selected = selector.selected_body();
        if (selected && !named_bodies.rank(*selected)
                && hidden_by_body(body_positions_cache[*selected], selected)) {
            selected = std::nullopt;
        }
        named_bodies.draw_labels(target, body_vertex_array, base_px, scale_named_by_mass,
                selected, selector.selection_mask(), selection_show);
    }
}

// The bodies selected now as what the camera may follow or track from now on
Graphics::Anchor Graphics::selected_anchor() const {
    return {.bodies = selector.selected(),
            .at = Orbit::barycentre(selector.selected(), bodies.mass_data(),
                    body_positions_cache.data(), bodies.vel_data())};
}

// Its heaviest body's id, and how many more bodies it has: "Jupiter +4"
std::string Graphics::anchor_name(const Anchor& anchor) const {
    return anchor.bodies.size() == 1
                   ? bodies.id(anchor.at.heaviest)
                   : fmt::format("{} +{}", bodies.id(anchor.at.heaviest), anchor.bodies.size() - 1);
}

// The camera's place this frame, by what it follows, goes to and tracks, and the selection's
// stats, which the inspector shows at the panel refresh rate.
// Following: the camera moves by as much as the followed bodies' centre of mass did since the last
// frame. Its moves add up exactly (Camera::move_target()), so that it keeps its offset from the
// centre of mass. With the trails fixed in space, they start anew every frame the camera moves,
// and the world trails show the tracked bodies' paths through space; in the followed bodies'
// frame, the trails move with them (the phosphor's stay on screen) and show motion relative to
// them. A go-to places the camera relative to the selection's centre of mass itself, every frame.
// Tracking: the camera then turns about its eye onto the tracked bodies' centre of mass (Track):
// its target goes onto it too, but in flight, where its distance is the speed. A go-to is to the
// tracked bodies themselves (go_to_selection()), which it brings the target onto.
void Graphics::update_camera_anchors() {
    using Vec = sf::Vector3<double>;
    cached_selection_stats = selector.has_selection() ? std::optional(selector.compute_stats())
                                                      : std::nullopt;
    if (!cached_selection_stats) {
        go_to.reset();
    }
    const bool in_space = trails_frame == Config::Graphics::TrailsFrame::WORLD;
    if (followed) {
        const Orbit::Target now = Orbit::barycentre(followed->bodies, bodies.mass_data(),
                body_positions_cache.data(), bodies.vel_data());
        const Vec moved = now.pos - followed->at.pos;
        followed->at = now;
        if (!in_space) {
            world_trails.shift(moved);
        }
        if (!go_to) {
            const Camera before = camera;
            camera.move_target(moved);
            // In space, the trails on screen are wrong once the camera has moved, but for a move
            // too small to show in them
            if (in_space && !follow_steady.holds(camera.shift_px(before), trails_fade.count(),
                                frame_time_s)) {
                reset_trails();
            }
        }
    }
    const bool going = go_to.has_value();
    if (going) {
        if (!go_to->advance(camera, cached_selection_stats->center_of_mass, frame_time_s)) {
            go_to.reset();
        }
        reset_trails();
    }
    if (tracked) {
        tracked->at = Orbit::barycentre(tracked->bodies, bodies.mass_data(),
                body_positions_cache.data(), bodies.vel_data());
        if (going) {
            // The go-to places the camera this frame: the tracking takes over from the view
            // it leaves, not from where the camera looked when the tracking started
            track.emplace(camera);
        }
        else {
            const Camera before = camera;
            track->advance(camera, tracked->at.pos, frame_time_s, !flying);
            // The trails on screen are wrong once the view has turned, but for a turn too small
            // to show in them: onto bodies that barely move
            if (!track_steady.holds(camera.shift_px(before), trails_fade.count(), frame_time_s)) {
                reset_trails();
            }
        }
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

// The colour mode, the legend's rows and the gradient's scale, the exposure and bloom
void Graphics::update_legend_panel() {
    using namespace Constants::Graphics;
    using ColorMode = Config::Graphics::ColorMode;
    LegendDisplayedData& data = legend_panel.data();
    data.mode = Config::Graphics::color_mode_to_string(color_mode);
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
    data.scale = color_mode == ColorMode::SPEED ? "0 – " + speed_text(velocity_scale)
                 : color_mode == ColorMode::DOPPLER
                         ? "±" + speed_text(velocity_scale) + " (red recedes)"
                 : color_mode == ColorMode::DENSITY ? "low – high"
                                                    : "";
    data.exposure_ev = exposure_ev;
    data.locked_white = locked_white;
    data.stretch = stretch_text(stretch_steps);
    data.light = sunlit ? "Sunlit" : "Camera";
    data.bloom = bloom;
}

// After the legend's visibility or the light changed: the groups as the renderer draws them, with
// their bodies' light (their styles' radii, and their albedos while stars light the scene), and
// the panel
void Graphics::update_groups() {
    render_groups.set_light(graphics_cfg.reference_radius_m, lit());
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
    if (!cached_selection_stats || !selection_show_center_of_mass
            || !projection.in_front(cached_selection_stats->center_of_mass)
            || hidden_by_body(cached_selection_stats->center_of_mass)) {
        return;
    }
    const sf::Vector3<double> CoM_pos =
            projection.to_window(cached_selection_stats->center_of_mass);
    const float marker_radius = body_diameter_pixels / 2.0f + 2.0f;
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
    const auto disc = std::find_if(discs.begin(), discs.end(),
            [index](const Disc::Disc& disc) { return disc.index == index; });
    sf::Vector2f centre = body_vertex_array[index].position;
    float diameter = named_bodies.rank(index)
                             ? named_bodies.marker_diameter(index, body_diameter_pixels,
                                       scale_named_by_mass)
                             : body_diameter_pixels;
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
    data.flight_speed_m_s = flying ? std::optional(flight.speed() * camera.view().distance_m)
                                   : std::nullopt;
    const std::optional<double> grid_scale = GridMath::view_scale(camera.projection());
    data.grid_spacing_m = grid_scale ? std::optional(std::pow(
                                               Constants::Graphics::GRID_SPACING_FACTOR,
                                               GridMath::full_level(*grid_scale)))
                                     : std::nullopt;
    data.window_px = sf::Vector2<uint32_t>(camera.window_size());
    data.follow = followed ? anchor_name(*followed) : "";
    data.track = tracked ? anchor_name(*tracked) : "";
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

// The target stays at the window's centre, and the field of view spans its height
void Graphics::resize_view(sf::Vector2f new_size) {
    camera.resize(sf::Vector2<double>(new_size));
    target.setView(sf::View(sf::Rect<float>{{0.f, 0.f}, new_size}));
    reset_trails(true);
}

// In flight, the wheel sets the speed instead: the camera's distance, about its eye, so that the
// view stays, and with the distance the near plane, which slowing down brings in
void Graphics::zoom_view(double delta, sf::Vector2i position) {
    go_to.reset();
    if (flying) {
        using Constants::Graphics::FLIGHT_SPEED_STEP;
        if (delta != 0.0
                && !camera.scale_distance(delta > 0.0 ? FLIGHT_SPEED_STEP
                                                      : 1.0 / FLIGHT_SPEED_STEP)) {
            Log::warning("Reached the {} flight speed", delta > 0.0 ? "highest" : "lowest");
        }
        reset_trails();
        update_camera_panel();
        return;
    }
    if (delta > 0.0 && !camera.dolly(1.0, sf::Vector2<double>(position))) {
        Log::warning("Reached max zoom, cannot zoom in");
    }
    else if (delta < 0.0 && !camera.dolly(-1.0, sf::Vector2<double>(position))) {
        Log::warning("Reached min zoom, cannot zoom out");
    }
    reset_trails();
}

// Looking around in flight takes the view off what it tracked
void Graphics::grab_view(ViewDrag kind) {
    cancel_select();
    go_to.reset();
    if (kind != view_drag) {
        drag.clear();  // what is left of the last one would go on as this kind
    }
    if (kind == ViewDrag::LOOK) {
        stop_tracking("looking around");
    }
    view_drag = kind;
    opt_view_grabbed_pos = input.cursor;
}

void Graphics::release_view() {
    opt_view_grabbed_pos = std::nullopt;
}

std::optional<Graphics::ViewDrag> Graphics::grabbed_view() const {
    return opt_view_grabbed_pos ? std::optional(view_drag) : std::nullopt;
}

// Perspective or orthographic, at the target's scale
void Graphics::toggle_projection() {
    using Kind = Projection::Kind;
    go_to.reset();
    camera.set_projection(
            camera.view().kind == Kind::PERSPECTIVE ? Kind::ORTHOGRAPHIC : Kind::PERSPECTIVE);
    update_camera_panel();
    reset_trails();
    action_log.log(fmt::format("Projection: {}", projection_name(camera.view().kind)));
}

// The config's view, which follows and tracks nothing
void Graphics::reset_view() {
    go_to.reset();
    drag.clear();
    const bool was_followed = followed.has_value();
    followed.reset();
    tracked.reset();
    track.reset();
    camera.reset();
    update_camera_panel();
    if (was_followed && trails_frame == Config::Graphics::TrailsFrame::FOLLOWED) {
        world_trails.clear();  // they were in the followed bodies' frame
    }
    reset_trails();
    action_log.log("View reset");
}

void Graphics::top_view() {
    go_to.reset();
    camera.top_view();
    reset_trails();
    action_log.log("Top view");
}

// Given again as it is, for a camera that stands still in a script, it keeps the trails
void Graphics::set_view(const Camera::View& view) {
    if (view == camera.view()) {
        return;
    }
    go_to.reset();
    drag.clear();
    camera.set_view(view);
    update_camera_panel();
    reset_trails();
}

// A right press while the view is dragged cancels the drag
void Graphics::grab_select(sf::Vector2i position) {
    if (opt_view_grabbed_pos) {
        release_view();
        drag.clear();  // cancelled: what it still holds would go on moving the view
    }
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
                    heaviest_near(sf::Vector2f(press)))) {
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
    go_to.reset();  // it went to the old selection
    // The next frame works out the orbit, with velocities read with its positions
    selection_orbit = std::nullopt;
    inspector_update_pending = true;
    update_tracked_bodies();
    restart_paused_trails();
}

// The named bodies that are shown, as clicks and boxes take only those, from the positions' copy:
// not before the first frame has made one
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

void Graphics::body_size_increase() {
    auto new_body_diameter_pixels = body_diameter_pixels + 1;
    if (new_body_diameter_pixels > Constants::Graphics::BODY_DIAMETER_PIXELS_RANGE.second) {
        new_body_diameter_pixels = Constants::Graphics::BODY_DIAMETER_PIXELS_RANGE.second;
    }
    else {
        action_log.log(fmt::format("Body size: {} pixels", new_body_diameter_pixels));
        restart_paused_trails();
    }
    body_diameter_pixels = new_body_diameter_pixels;
    config_panel.data().body_diameter_px = body_diameter_pixels;
}

void Graphics::body_size_decrease() {
    // If decreasing further, unsigned wrap-around will be an issue
    auto new_body_diameter_pixels = body_diameter_pixels - 1;
    if (new_body_diameter_pixels < Constants::Graphics::BODY_DIAMETER_PIXELS_RANGE.first) {
        new_body_diameter_pixels = Constants::Graphics::BODY_DIAMETER_PIXELS_RANGE.first;
    }
    else {
        action_log.log(fmt::format("Body size: {} pixels", new_body_diameter_pixels));
        restart_paused_trails();
    }
    body_diameter_pixels = new_body_diameter_pixels;
    config_panel.data().body_diameter_px = body_diameter_pixels;
}

void Graphics::trails_length_increase() {
    trails_fade += Constants::Graphics::TRAILS_FADE_CHANGE_STEP;
    action_log.log(fmt::format("Trails length: {}", 
            Log::Time::from<Log::Time::Unit::S>(trails_fade.count())));
}

void Graphics::trails_length_decrease() {
    trails_fade -= Constants::Graphics::TRAILS_FADE_CHANGE_STEP;
    if (trails_fade.count() < 0) {
        trails_fade = std::chrono::duration<double>::zero();
    }
    else {
        action_log.log(fmt::format("Trails length: {}", 
                Log::Time::from<Log::Time::Unit::S>(trails_fade.count())));
    }
}

void Graphics::toggle_grid() {
    show_grid = !show_grid;
    config_panel.data().grid = show_grid;
    action_log.log(fmt::format("Grid: {}", show_grid ? "Enabled" : "Disabled"));
}

void Graphics::toggle_selection_show() {
    selection_show = !selection_show;
    selector.set_show(selection_show);
    restart_paused_trails();
    config_panel.data().selection_show = selection_show;
    action_log.log(fmt::format("Selection overlay: {}", selection_show ? "Enabled" : "Disabled"));
}

void Graphics::toggle_selection_show_center_of_mass() {
    selection_show_center_of_mass = !selection_show_center_of_mass;
    config_panel.data().selection_show_center_of_mass = selection_show_center_of_mass;
    action_log.log(fmt::format("CoM marker: {}", selection_show_center_of_mass ? "Enabled" : "Disabled"));
}

// Whether an anchor is of the bodies selected now
bool Graphics::is_selection(const std::optional<Anchor>& anchor) const {
    return anchor && anchor->bodies == selector.selected();
}

// What the camera follows from now on: the bodies selected now, whatever is selected later, or
// nothing, with them still selected or with no selection. In the followed bodies' frame the
// trails then move another way, or stop moving: they start anew.
void Graphics::toggle_follow() {
    if (!followed && !selector.has_selection()) {
        action_log.log("Follow: nothing is selected");
        return;
    }
    if (followed && (!selector.has_selection() || is_selection(followed))) {
        followed.reset();
        action_log.log("Follow: off");
    }
    else {
        followed = selected_anchor();
        action_log.log(fmt::format("Following {}", anchor_name(*followed)));
    }
    if (trails_frame == Config::Graphics::TrailsFrame::FOLLOWED) {
        world_trails.clear();
        reset_trails();
    }
    update_camera_panel();
}

// What the camera looks at from now on, likewise: the view turns onto it over GO_TO_TIME
void Graphics::toggle_track() {
    if (!tracked && !selector.has_selection()) {
        action_log.log("Track: nothing is selected");
        return;
    }
    if (tracked && (!selector.has_selection() || is_selection(tracked))) {
        stop_tracking("");
    }
    else {
        tracked = selected_anchor();
        track.emplace(camera);
        action_log.log(fmt::format("Tracking {}", anchor_name(*tracked)));
    }
    update_camera_panel();
}

// The view no longer turns with what it tracked: `why`, if another input took it off
void Graphics::stop_tracking(std::string_view why) {
    if (tracked) {
        tracked.reset();
        track.reset();
        action_log.log(why.empty() ? "Track: off" : fmt::format("Track: off ({})", why));
        update_camera_panel();
    }
}

// While the camera follows bodies, the trails drawn in one frame are wrong in the other: they all
// start anew
void Graphics::toggle_trails_frame() {
    using TrailsFrame = Config::Graphics::TrailsFrame;
    trails_frame = trails_frame == TrailsFrame::WORLD ? TrailsFrame::FOLLOWED : TrailsFrame::WORLD;
    if (followed) {
        world_trails.clear();
        reset_trails();
    }
    action_log.log(fmt::format("Trails: {}",
            trails_frame == TrailsFrame::WORLD ? "fixed in space" : "with the followed bodies"));
}

void Graphics::toggle_selection_orbit() {
    selection_show_orbit = !selection_show_orbit;
    config_panel.data().selection_show_orbit = selection_show_orbit;
    action_log.log(fmt::format("Selection orbit: {}",
            selection_show_orbit ? "Enabled" : "Disabled"));
}

void Graphics::toggle_named_orbits() {
    show_named_orbits = !show_named_orbits;
    config_panel.data().show_named_orbits = show_named_orbits;
    action_log.log(fmt::format("Named orbits: {}", show_named_orbits ? "Enabled" : "Disabled"));
}

void Graphics::toggle_labels() {
    show_labels = !show_labels;
    config_panel.data().show_labels = show_labels;
    action_log.log(fmt::format("Labels: {}", show_labels ? "Enabled" : "Disabled"));
}

void Graphics::toggle_mass_scaled_markers() {
    scale_named_by_mass = !scale_named_by_mass;
    config_panel.data().scale_named_by_mass = scale_named_by_mass;
    action_log.log(fmt::format("Mass-scaled markers: {}",
            scale_named_by_mass ? "Enabled" : "Disabled"));
}

void Graphics::cycle_color_mode() {
    using ColorMode = Config::Graphics::ColorMode;
    constexpr int modes = static_cast<int>(ColorMode::DENSITY) + 1;
    color_mode = static_cast<ColorMode>((static_cast<int>(color_mode) + 1) % modes);
    velocity_scale_known = false;  // Speed and Doppler measure it differently
    update_marker_colors();
    update_legend_panel();
    restart_paused_trails();
    action_log.log(fmt::format("Colours: {}", Config::Graphics::color_mode_to_string(color_mode)));
}

// Locks the white point the auto exposure has reached, read back from the GPU once, in absolute
// terms: zooming then changes only what the camera gets nearer to or farther from
void Graphics::toggle_exposure_lock() {
    if (locked_white) {
        locked_white = std::nullopt;
        action_log.log("Exposure: auto");
    }
    else {
        locked_white = static_cast<float>(renderer.read_white_point() * exposure_gain());
        target.resetGLStates();
        action_log.log(fmt::format("Exposure: locked at {}/px", three_digits(*locked_white)));
    }
    update_legend_panel();
}

void Graphics::exposure_increase() {
    set_exposure(exposure_ev + Constants::Graphics::EXPOSURE_EV_STEP);
    action_log.log(fmt::format("Exposure: {:+.1f} EV", exposure_ev));
}

void Graphics::exposure_decrease() {
    set_exposure(exposure_ev - Constants::Graphics::EXPOSURE_EV_STEP);
    action_log.log(fmt::format("Exposure: {:+.1f} EV", exposure_ev));
}

void Graphics::set_exposure(double ev) {
    using Constants::Graphics::EXPOSURE_EV_RANGE;
    exposure_ev = std::clamp(ev, EXPOSURE_EV_RANGE.first, EXPOSURE_EV_RANGE.second);
    update_legend_panel();
}

void Graphics::toggle_bloom() {
    bloom = !bloom;
    update_legend_panel();
    action_log.log(fmt::format("Bloom: {}", bloom ? "Enabled" : "Disabled"));
}

void Graphics::stretch_increase() {
    stretch_steps = std::min(stretch_steps + 1, Constants::Graphics::STRETCH_STEPS_RANGE.second);
    update_legend_panel();
    action_log.log(fmt::format("Stretch: {}", stretch_text(stretch_steps)));
}

void Graphics::stretch_decrease() {
    stretch_steps = std::max(stretch_steps - 1, Constants::Graphics::STRETCH_STEPS_RANGE.first);
    update_legend_panel();
    action_log.log(fmt::format("Stretch: {}", stretch_text(stretch_steps)));
}

// Sunlit or Camera. Back to Camera, every particle glows again (the sized bodies' codes are
// written every frame).
void Graphics::toggle_lighting() {
    sunlit = !sunlit;
    if (!sunlit) {
        for (uint32_t i = 0; i < bodies.n; i++) {
            BodyVertex::set_size(body_vertex_array[i], Cue::SIZE_NEUTRAL);
        }
    }
    update_groups();  // their albedos act while lit
    update_legend_panel();
    action_log.log(fmt::format("Light: {}{}", sunlit ? "Sunlit" : "Camera",
            star_ranks.empty() ? " (no star in this scenario)" : ""));
}

void Graphics::toggle_group(uint32_t row) {
    if (render_groups.toggle(row)) {
        update_groups();
        const RenderGroup& group = render_groups.groups()[render_groups.legend()[row]];
        action_log.log(fmt::format("Group {}: {}", group.name, group.visible ? "shown" : "hidden"));
    }
}

void Graphics::solo_group(uint32_t row) {
    if (render_groups.solo(row)) {
        update_groups();
        action_log.log(fmt::format("Showing only {}",
                render_groups.groups()[render_groups.legend()[row]].name));
    }
}

void Graphics::show_all_groups() {
    if (render_groups.show_all()) {
        update_groups();
        action_log.log("Showing all groups");
    }
}

// A go-to takes the camera to the selection for good: it follows the selection from now on, as Y
// would make it, and if it tracks other bodies, it stops, since the selection is what it is to
// look at. Only a camera that followed other bodies had followed the selection after a go-to: at a
// fast playback the selection left the view the moment the glide ended, and Y then followed it
// from the empty place it had left (the Earth at 142 days a second, 1.9 AU away within a second).
// What is left of a drag, or a flight's coasting, would stop it at once.
void Graphics::go_to_selection(double distance_m) {
    go_to.emplace(camera, cached_selection_stats->center_of_mass, distance_m);
    drag.clear();
    flight.stop();
    if (!followed || !is_selection(followed)) {
        followed = selected_anchor();
        action_log.log(fmt::format("Following {}", anchor_name(*followed)));
        if (trails_frame == Config::Graphics::TrailsFrame::FOLLOWED) {
            world_trails.clear();
        }
    }
    if (tracked && !is_selection(tracked)) {
        stop_tracking("going to the selection");
    }
    update_camera_panel();
}

void Graphics::center_on_selection_center_of_mass() {
    if (cached_selection_stats) {
        go_to_selection(camera.view().distance_m);
        action_log.log("Centering on selection CoM");
    }
}

// The selection's bounding sphere around its centre of mass, with the radii of the bodies that
// have one: a single body with a radius fills the view, one without keeps the distance
void Graphics::frame_selection() {
    if (!cached_selection_stats) {
        return;
    }
    const sf::Vector3<double> centre = cached_selection_stats->center_of_mass;
    double radius_m = 0.0;
    for (const uint32_t index : selector.selected()) {
        const auto body_radius = body_radii.find(index);
        radius_m = std::max(radius_m,
                std::sqrt((body_positions_cache[index] - centre).lengthSquared())
                        + (body_radius != body_radii.end() ? body_radius->second : 0.0));
    }
    go_to_selection(radius_m > 0.0 ? camera.framing_distance(radius_m) : camera.view().distance_m);
    action_log.log("Framing the selection");
}

void Graphics::toggle_flight() {
    flying = !flying;
    flight.stop();  // no coasting from an earlier flight
    drag.clear();   // nor what is left of a drag, which would turn the other way round
    commands_panel.set_flight(flying);
    update_camera_panel();
    action_log.log(fmt::format("Flight mode: {}", flying ? "Enabled" : "Disabled"));
}

bool Graphics::is_flying() const {
    return flying;
}

// The flight keys do nothing else: pressed outside flight, they say how to fly (once a press:
// a held key repeats)
void Graphics::set_flight_key(Flight::Key key, bool held) {
    if (held && !flying && key != Flight::Key::FAST && !flight.is_held(key)) {
        action_log.log("W A S D Q E R F fly in flight mode: Tab");
    }
    flight.set_key(key, held);
    if (key == Flight::Key::FAST) {
        update_camera_panel();
    }
}

void Graphics::release_flight_keys() {
    flight.release_keys();
    update_camera_panel();
}

void Graphics::toggle_config_panel() {
    config_panel.set_visible(!config_panel.is_visible());
}

void Graphics::toggle_stats_panel() {
    stats_panel.set_visible(!stats_panel.is_visible());
}

void Graphics::toggle_commands_panel() {
    commands_panel.set_visible(!commands_panel.is_visible());
}

void Graphics::toggle_action_log_panel() {
    action_log_panel.set_visible(!action_log_panel.is_visible());
}

void Graphics::toggle_inspector_panel() {
    inspector_panel.set_visible(!inspector_panel.is_visible());
}

void Graphics::toggle_legend_panel() {
    legend_panel.set_visible(!legend_panel.is_visible());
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
    drag_view();
    fly();
    update_select_drag();
    update_hover_cursor();
    frame_times.copy.resume();
    if (bodies.n > 0) {  // an empty universe's data() may be null, which memcpy may not take
        std::memcpy(body_positions_cache.data(), bodies.pos_data(),
                bodies.n * sizeof(sf::Vector3<double>));
    }
    snapshot_velocities();
    frame_times.copy.pause();
    update_camera_anchors();
    update_discs();
    frame_times.project.resume();
    const std::optional<uint32_t> heaviest_near_cursor = transform_bodies();
    frame_times.project.pause();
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
            .flying = flying, .going = go_to.has_value(), .trail_resets = trail_resets,
            .paused = paused, .selected = ids(selector.selected()),
            .followed = followed ? ids(followed->bodies) : std::vector<std::string>(),
            .tracked = tracked ? ids(tracked->bodies) : std::vector<std::string>(),
            .hovered = hovered_body ? bodies.id(*hovered_body) : "", .finding = is_finding(),
            .white_point = locked_white ? *locked_white
                                        : renderer.read_white_point() * exposure_gain(),
            .exposure_locked = locked_white.has_value(), .exposure_ev = exposure_ev,
            .stretch_steps = stretch_steps, .body_diameter_px = body_diameter_pixels,
            .trails_fade_s = trails_fade.count(), .trails_frame = trails_frame,
            .color_mode = color_mode, .grid = show_grid, .labels = show_labels,
            .named_orbits = show_named_orbits, .mass_sizes = scale_named_by_mass,
            .selection_highlight = selection_show,
            .selection_center_of_mass = selection_show_center_of_mass,
            .selection_orbit = selection_show_orbit, .bloom = bloom, .sunlit = sunlit,
            .commands_panel = commands_panel.is_visible(),
            .config_panel = config_panel.is_visible(), .stats_panel = stats_panel.is_visible(),
            .messages_panel = action_log_panel.is_visible(),
            .inspector_panel = inspector_panel.is_visible(),
            .legend_panel = legend_panel.is_visible(), .hidden_groups = {}, .messages = {},
            .discs = discs.size(),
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
    for (size_t k = 0; k < sized_bodies.size(); k++) {
        const Cue::SizedBody& body = sized_bodies[k];
        const Projection::Vec centre = disc_projection.to_camera(body_positions_cache[body.index]);
        state.sized_bodies.push_back({.id = bodies.id(body.index),
                .window_px = body_vertex_array[body.index].position, .depth_m = centre.z,
                .look = sized_looks[k],
                .radius_px = Disc::radius_px(disc_projection, centre, body.radius_m)});
    }
    return state;
}
