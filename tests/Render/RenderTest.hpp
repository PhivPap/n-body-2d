#pragma once

#include "Camera/Projection.hpp"
#include "Run.hpp"
#include "SFML/System/Vector3.hpp"

using Vector = sf::Vector3<double>;


// A view from the origin down +z, x right and y down, its axis at (400, 300) of an 800 x 600
// window: perspective at a focal length of 100 px, orthographic at 10 px/m
inline Projection eye_view(Projection::Kind kind) {
    using Kind = Projection::Kind;
    return {.kind = kind, .eye = {}, .right = {1.0, 0.0, 0.0}, .down = {0.0, 1.0, 0.0},
            .forward = {0.0, 0.0, 1.0}, .scale = kind == Kind::PERSPECTIVE ? 100.0 : 10.0,
            .axis_px = {400.0, 300.0}, .near_m = 0.01, .reference_scale = 10.0};
}

// The tests of lib/Render's modules that need no GPU, each in the file of its module's name, which
// RenderTest.cpp runs
namespace Tests {
void body_radius();
void body_vertex();
void body_vertices();
void colors();
void cue();
void disc();
void grid();
void lighting();
void render_groups();
void shadow();
void tone_math();
void world_trails();
}  // namespace Tests
