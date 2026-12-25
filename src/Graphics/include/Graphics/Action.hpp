#pragma once

#include <cstdint>

#include "Options/Options.hpp"


// What the keys do (Keys.hpp says which), to the view (Graphics::perform()) or to the app around
// it (Controller::perform())
enum class Action : uint8_t {
    NONE,
    // The app's
    HUB,
    PAUSE,
    TIMESTEP,  // a step
    // The view's
    TOGGLE,    // an option
    FIND,
    FLIGHT,
    FOLLOW,
    TRACK,
    TRAILS_FRAME,
    CENTER,
    FRAME,
    PROJECTION,
    TOP_VIEW,
    RESET_VIEW,
    COLOR_MODE,
    EXPOSURE,  // a step
    EXPOSURE_LOCK,
    STRETCH,        // a step
    BODY_SIZE,      // a step
    TRAILS_LENGTH,  // a step
    TOGGLE_GROUP,   // a row
    SOLO_GROUP,     // a row
    ALL_GROUPS,
    COUNT
};

// An action, with what it takes: a step, 1 up or -1 down, or a row of the legend, 0 for the first,
// in `value`; or the option that TOGGLE switches
struct Press {
    Action action = Action::NONE;
    int value = 0;
    bool Options::* option = nullptr;

    bool operator==(const Press&) const = default;
};
