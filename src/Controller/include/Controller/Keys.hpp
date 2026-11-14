#pragma once

#include <cstdint>
#include <optional>

#include "Camera/Motion.hpp"
#include "SFML/Window/Keyboard.hpp"


// What the keys do. Free flight's keys are its own, in flight or not: W, S, A, D, Q and E move,
// R and F roll, and Shift goes faster. So no other key takes Shift, which would mean something
// else to it while flying fast: the others do the same in flight and out of it, and their
// variants take Ctrl. Pure, so that the tests can tell that no key has two jobs.
namespace Keys {
enum class Action : uint8_t {
    NONE,
    HUB,
    PAUSE,
    FLIGHT,
    FIND,
    GRID,
    SELECTION_HIGHLIGHT,
    SELECTION_CENTER_OF_MASS,
    FOLLOW,
    TRACK,
    TRAILS_FRAME,
    CENTER,
    FRAME,
    PROJECTION,
    TOP_VIEW,
    RESET_VIEW,
    SELECTION_ORBIT,
    NAMED_ORBITS,
    LABELS,
    MASS_SIZES,
    COLOR_MODE,
    EXPOSURE_LOCK,
    EXPOSURE_DOWN,
    EXPOSURE_UP,
    BLOOM,
    LIGHT,
    TOGGLE_GROUP,
    SOLO_GROUP,
    ALL_GROUPS,
    TIMESTEP_DOWN,
    TIMESTEP_UP,
    TRAILS_SHORTER,
    TRAILS_LONGER,
    BODY_SIZE_UP,
    BODY_SIZE_DOWN,
    STRETCH_UP,
    STRETCH_DOWN,
    COMMANDS_PANEL,
    CONFIG_PANEL,
    STATS_PANEL,
    ACTION_LOG_PANEL,
    INSPECTOR_PANEL,
    LEGEND_PANEL,
    COUNT
};

// A key press: what it does, and for the legend's groups which row, 0 for key 1
struct Press {
    Action action = Action::NONE;
    uint32_t row = 0;
};

// The flight key of a key, if it is one
constexpr std::optional<Flight::Key> flight_key(sf::Keyboard::Scancode code) {
    using Scan = sf::Keyboard::Scan;
    switch (code) {
    case Scan::W:
        return Flight::Key::FORWARD;
    case Scan::S:
        return Flight::Key::BACK;
    case Scan::A:
        return Flight::Key::LEFT;
    case Scan::D:
        return Flight::Key::RIGHT;
    case Scan::Q:
        return Flight::Key::DOWN;
    case Scan::E:
        return Flight::Key::UP;
    case Scan::R:
        return Flight::Key::ROLL_LEFT;
    case Scan::F:
        return Flight::Key::ROLL_RIGHT;
    case Scan::LShift:
    case Scan::RShift:
        return Flight::Key::FAST;
    default:
        return std::nullopt;
    }
}

// What a key does, with Ctrl held or not: nothing for the flight keys and for keys without a job
constexpr Press press(sf::Keyboard::Scancode code, bool control) {
    using Scan = sf::Keyboard::Scan;
    switch (code) {
    case Scan::Escape:
        return {Action::HUB};
    case Scan::Space:
        return {Action::PAUSE};
    case Scan::Tab:
        return {Action::FLIGHT};
    case Scan::Enter:
        return {Action::FIND};
    case Scan::G:
        return {Action::GRID};
    case Scan::H:
        return {Action::SELECTION_HIGHLIGHT};
    case Scan::J:
        return {Action::SELECTION_CENTER_OF_MASS};
    case Scan::Y:
        return {Action::FOLLOW};
    case Scan::T:
        return {Action::TRACK};
    case Scan::K:
        return {Action::TRAILS_FRAME};
    case Scan::C:
        return {Action::CENTER};
    case Scan::Z:
        return {Action::FRAME};
    case Scan::P:
        return {Action::PROJECTION};
    case Scan::U:
        return {Action::TOP_VIEW};
    case Scan::Backspace:
        return {Action::RESET_VIEW};
    case Scan::O:
        return {Action::SELECTION_ORBIT};
    case Scan::N:
        return {Action::NAMED_ORBITS};
    case Scan::L:
        return {Action::LABELS};
    case Scan::M:
        return {Action::MASS_SIZES};
    case Scan::V:
        return {Action::COLOR_MODE};
    case Scan::X:
        return {Action::EXPOSURE_LOCK};
    case Scan::LBracket:
        return {Action::EXPOSURE_DOWN};
    case Scan::RBracket:
        return {Action::EXPOSURE_UP};
    case Scan::B:
        return {Action::BLOOM};
    case Scan::I:
        return {Action::LIGHT};
    case Scan::Num1:
    case Scan::Num2:
    case Scan::Num3:
    case Scan::Num4:
    case Scan::Num5:
    case Scan::Num6:
    case Scan::Num7:
    case Scan::Num8:
    case Scan::Num9:
        // Num1 to Num9 are in sequence
        return {control ? Action::SOLO_GROUP : Action::TOGGLE_GROUP,
                static_cast<uint32_t>(code) - static_cast<uint32_t>(Scan::Num1)};
    case Scan::Num0:
        return {Action::ALL_GROUPS};
    case Scan::Left:
        return {control ? Action::TRAILS_SHORTER : Action::TIMESTEP_DOWN};
    case Scan::Right:
        return {control ? Action::TRAILS_LONGER : Action::TIMESTEP_UP};
    case Scan::Up:
        return {control ? Action::STRETCH_UP : Action::BODY_SIZE_UP};
    case Scan::Down:
        return {control ? Action::STRETCH_DOWN : Action::BODY_SIZE_DOWN};
    case Scan::F1:
        return {Action::COMMANDS_PANEL};
    case Scan::F2:
        return {Action::CONFIG_PANEL};
    case Scan::F3:
        return {Action::STATS_PANEL};
    case Scan::F4:
        return {Action::ACTION_LOG_PANEL};
    case Scan::F5:
        return {Action::INSPECTOR_PANEL};
    case Scan::F6:
        return {Action::LEGEND_PANEL};
    default:
        return {};
    }
}
}  // namespace Keys
