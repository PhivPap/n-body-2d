#include <array>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

#include "Render/BodyVertex.hpp"
#include "Render/BodyVertices.hpp"
#include "RenderTest.hpp"


namespace {
void test_trail_segments() {
    std::array<uint8_t, 256> visible{};
    visible[0] = 1;  // group 1 hidden
    // Where each body was, where it is, its group, and whether it draws a segment
    struct Move {
        sf::Vector2f from, to;
        uint8_t group;
        bool segment;
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::vector<Move> moves = {{{10.f, 10.f}, {10.5f, 10.f}, 0, false},  // under 1 px
            {{10.f, 10.f}, {11.f, 10.f}, 0, true},
            {{0.f, 0.f}, {4000.f, 500.f}, 0, true},  // 4031 px
            {{0.f, 0.f}, {4096.f, 100.f}, 0, false},  // over 4096 px
            {{-2e5f, 0.f}, {-2e5f + 10.f, 0.f}, 0, false},  // outside the guard box
            {{nan, 0.f}, {5.f, 5.f}, 0, false},
            {{0.f, 0.f}, {5.f, std::numeric_limits<float>::infinity()}, 0, false},
            {{0.f, 0.f}, {50.f, 50.f}, 1, false},  // hidden
            {{100.f, 100.f}, {90.f, 120.f}, 0, true},
            {{30.f, 30.f}, {60.f, 30.f}, 0, false}};  // with a radius: its world trail instead
    sf::VertexArray bodies(sf::PrimitiveType::Points, moves.size());
    std::vector<sf::Vector2f> previous;
    for (size_t i = 0; i < moves.size(); i++) {
        bodies[i].position = moves[i].to;
        bodies[i].texCoords = {3.f * i, -4.f};
        BodyVertex::set_group(bodies[i], moves[i].group);
        previous.push_back(moves[i].from);
    }
    BodyVertex::set_highlight(bodies[8], true);
    BodyVertex::set_depth(bodies[9], 0x3f00 | BodyVertex::SIZED);
    sf::VertexArray segments(sf::PrimitiveType::Lines);
    segments.append({});  // appended to
    append_trail_segments(bodies, visible, previous, segments);
    CHECK(segments.getVertexCount() == 7);
    const auto is_segment = [&](size_t s, size_t i) {
        const sf::Vertex& a = segments[1 + 2 * s];
        const sf::Vertex& b = segments[2 + 2 * s];
        return a.position == moves[i].from && b.position == moves[i].to
               && a.color == bodies[i].color && b.color == bodies[i].color
               && a.texCoords == bodies[i].texCoords && b.texCoords == bodies[i].texCoords;
    };
    CHECK(is_segment(0, 1) && is_segment(1, 2) && is_segment(2, 8));
    CHECK(BodyVertex::highlighted(segments[5]) && BodyVertex::highlighted(segments[6]));
    // Every body's position is kept, hidden ones' included
    bool kept = true;
    for (size_t i = 0; i < moves.size(); i++) {
        kept &= previous[i] == moves[i].to;
    }
    CHECK(kept);
}

// Speed and Doppler's texture coordinates: the speed relative to the reference velocity into x,
// or the velocity along the line of sight into y, receding positive, from the eye in perspective
// and along the view axis in orthographic
void test_write_velocities() {
    using Kind = Projection::Kind;
    // Looking down the z axis from (0, 0, 10)
    const auto looking_down = [](Kind kind) {
        return Projection{.kind = kind, .eye = {0.0, 0.0, 10.0}, .right = {1.0, 0.0, 0.0},
                .down = {0.0, -1.0, 0.0}, .forward = {0.0, 0.0, -1.0}, .scale = 100.0,
                .axis_px = {50.0, 50.0}, .near_m = 0.01, .reference_scale = 10.0};
    };
    const Vector reference(1e3, -2e3, 5e2);
    // On the view axis moving away, towards the eye and across; off it, moving out sideways
    // (receding in perspective only); at the eye
    const std::vector<Vector> positions = {{}, {}, {}, {10.0, 0.0, 0.0}, {0.0, 0.0, 10.0}};
    std::vector<Vector> velocities;
    for (const Vector v : {Vector(0.0, 0.0, -30.0), Vector(0.0, 0.0, 40.0), Vector(3.0, 4.0, 0.0),
                 Vector(10.0, 0.0, 0.0), Vector(0.0, 0.0, -7.0)}) {
        velocities.push_back(v + reference);
    }
    const std::vector<float> speeds = {30.f, 40.f, 5.f, 10.f, 7.f};
    const std::vector<float> perspective = {30.f, -40.f, 0.f, std::sqrt(50.f), 0.f};
    const std::vector<float> orthographic = {30.f, -40.f, 0.f, 0.f, 7.f};
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const std::vector<float>& receding =
                kind == Kind::PERSPECTIVE ? perspective : orthographic;
        // The speeds, then the lines of sight, each leaving the other coordinate
        sf::VertexArray bodies(sf::PrimitiveType::Points, positions.size());
        write_velocities(bodies, looking_down(kind), positions.data(), velocities.data(),
                reference, false);
        bool speeds_written = true;
        for (size_t i = 0; i < positions.size(); i++) {
            speeds_written &= std::abs(bodies[i].texCoords.x - speeds[i]) < 1e-4f
                              && bodies[i].texCoords.y == 0.f;
        }
        write_velocities(bodies, looking_down(kind), positions.data(), velocities.data(),
                reference, true);
        bool receding_written = true;
        for (size_t i = 0; i < positions.size(); i++) {
            receding_written &= std::abs(bodies[i].texCoords.x - speeds[i]) < 1e-4f
                                && std::abs(bodies[i].texCoords.y - receding[i]) < 1e-4f;
        }
        CHECK(speeds_written && receding_written);
    }

    // Many bodies through a turned camera whose positions are taken from an origin, in the loops'
    // vectors and their remainders: as one body through Projection::line_of_sight()
    std::mt19937 rng(3);
    std::uniform_real_distribution<double> uniform(-1.0, 1.0);
    const Vector forward = Vector(0.3, -0.5, -0.8).normalized();
    const Vector right = Vector(0.0, 0.0, 1.0).cross(forward).normalized();
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const Projection turned = {.kind = kind, .origin = {3e11, 2e11, -1e11},
                .eye = {1e11, -3e11, 4e11}, .right = right,
                .down = forward.cross(right), .forward = forward, .scale = 1000.0,
                .axis_px = {800.0, 450.0}, .near_m = 1e8, .reference_scale = 1e-9};
        const uint64_t n = 37;
        std::vector<Vector> random_positions, random_velocities;
        for (uint64_t i = 0; i < n; i++) {
            random_positions.push_back(1e11 * Vector(uniform(rng), uniform(rng), uniform(rng)));
            random_velocities.push_back(3e4 * Vector(uniform(rng), uniform(rng), uniform(rng)));
        }
        sf::VertexArray bodies(sf::PrimitiveType::Points, n);
        for (const bool line_of_sight : {false, true}) {
            write_velocities(bodies, turned, random_positions.data(), random_velocities.data(),
                    reference, line_of_sight);
        }
        bool agree = true;
        for (uint64_t i = 0; i < n; i++) {
            const Vector v = random_velocities[i] - reference;
            const double receding = v.dot(turned.line_of_sight(random_positions[i]));
            agree &= std::abs(bodies[i].texCoords.x - v.length()) < 1e-6 * v.length()
                     && std::abs(bodies[i].texCoords.y - receding) < 1e-6 * v.length();
        }
        CHECK(agree);
    }
}

// The velocity scale's quantile, of drawn bodies on screen only
void test_velocity_quantile() {
    const sf::Vector2f window(100.f, 50.f);
    const std::vector<uint8_t> visible = {1, 0};
    sf::VertexArray bodies(sf::PrimitiveType::Points);
    std::vector<float> samples;
    for (int k = 1; k <= 100; k++) {
        // Speed 5 k, approaching at 4 k
        sf::Vertex vertex({10.f, 10.f}, sf::Color(), {5.f * k, -4.f * k});
        BodyVertex::set_group(vertex, 0);
        bodies.append(vertex);
    }
    CHECK(velocity_quantile(bodies, visible, window, false, samples) == 5.f * 95.f);
    CHECK(velocity_quantile(bodies, visible, window, true, samples) == 4.f * 95.f);
    // Hidden or off-screen fast bodies don't count
    for (const sf::Vector2f pos : {sf::Vector2f(10.f, 10.f), {-1.f, 10.f}, {10.f, 50.f},
                 {100.f, 10.f}}) {
        for (int k = 0; k < 100; k++) {
            sf::Vertex vertex(pos, sf::Color(), {1e6f, 1e6f});
            BodyVertex::set_group(vertex, pos == sf::Vector2f(10.f, 10.f) ? 1 : 0);
            bodies.append(vertex);
        }
    }
    const float n = static_cast<float>(bodies.getVertexCount());
    CHECK(velocity_quantile(bodies, visible, window, false, samples) == 5.f * 95.f);
    CHECK(n == 500.f && samples.size() == 100);
    // Too few on screen: none
    sf::VertexArray few(sf::PrimitiveType::Points);
    for (int k = 0; k < 15; k++) {
        few.append(bodies[k]);
        few.append(bodies[200 + k]);  // off screen
    }
    CHECK(!velocity_quantile(few, visible, window, false, samples));
    // Fewer bodies in all: once they are all on screen
    sf::VertexArray three(sf::PrimitiveType::Points);
    for (int k = 0; k < 3; k++) {
        three.append(bodies[k]);
    }
    CHECK(velocity_quantile(three, visible, window, false, samples) == 5.f * 3.f);
    three[2].position = {-1.f, 10.f};
    CHECK(!velocity_quantile(three, visible, window, false, samples));
}
}  // namespace


void Tests::body_vertices() {
    RUN(test_trail_segments);
    RUN(test_write_velocities);
    RUN(test_velocity_quantile);
}
