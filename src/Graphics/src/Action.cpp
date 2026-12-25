#include "Graphics/Action.hpp"

#include <algorithm>
#include <chrono>
#include <string_view>
#include <utility>
#include <vector>

#include "Graphics/Graphics.hpp"
#include "Logger/Time.hpp"
#include "Panel/LegendPanel.hpp"


// What the keys do to the view: Graphics' part of the actions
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

void Graphics::set_exposure(double ev) {
    using Constants::Graphics::EXPOSURE_EV_RANGE;
    options.exposure_ev = std::clamp(ev, EXPOSURE_EV_RANGE.first, EXPOSURE_EV_RANGE.second);
    update_legend();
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
