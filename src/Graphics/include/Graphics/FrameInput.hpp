#pragma once

#include "SFML/System/Vector2.hpp"


// What a frame and its events take from whoever runs the frames, the window's loop or a script,
// instead of asking a clock and the mouse: the same inputs draw the same frames
struct FrameInput {
    // The frame's time: seconds since the program started, never less than the last frame's. The
    // camera's motions, the trails, the messages, the panels' refreshes and Dear ImGui go by it.
    double time_s = 0.0;
    // Where the cursor is, in the window's pixels: maybe outside of it, as it is without a mouse
    sf::Vector2i cursor{-1, -1};
};
