#include <algorithm>
#include <cmath>
#include <iterator>
#include <numeric>
#include <optional>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "Render/WorldTrails.hpp"
#include "RenderTest.hpp"

using ColorMode = Config::Graphics::ColorMode;


namespace {
// A world trail's line: its ends in the window, its group and highlight, the velocity its mode
// shows and its age, half its width and its light on a pixel
struct WorldLine {
    sf::Vector2f from, to;
    uint8_t group;
    bool highlighted;
    float velocity, age;
    float half_width, light;
};

std::vector<WorldLine> world_lines(const WorldTrails& trails, ColorMode mode) {
    const sf::VertexArray& segments = trails.segments();
    const bool doppler = mode == ColorMode::DOPPLER;
    std::vector<WorldLine> lines;
    for (size_t k = 0; k + 1 < segments.getVertexCount(); k += 2) {
        const sf::Vertex& a = segments[k];
        const sf::Vertex& b = segments[k + 1];
        lines.push_back({a.position, b.position, BodyVertex::group(b), BodyVertex::highlighted(b),
                doppler ? b.texCoords.y : b.texCoords.x, doppler ? b.texCoords.x : b.texCoords.y,
                a.texCoords.x, a.texCoords.y});
    }
    return lines;
}

// Looking down the z axis from 100 m above `under`, which is at window pixel (400, 300): at 1 px/m
// in orthographic, with a focal length of 100 px and the near plane 1 m away in perspective
Projection top_view(Projection::Kind kind, Vector under = {}) {
    using Kind = Projection::Kind;
    return {.kind = kind, .eye = under + Vector(0.0, 0.0, 100.0), .right = {1.0, 0.0, 0.0},
            .down = {0.0, -1.0, 0.0}, .forward = {0.0, 0.0, -1.0},
            .scale = kind == Kind::PERSPECTIVE ? 100.0 : 1.0, .axis_px = {400.0, 300.0},
            .near_m = 1.0, .reference_scale = 1.0};
}

// Bodies through a projection as WorldTrails::build() takes them: splats 1 px wide
Disc::View looks(const Projection& projection) {
    return {.projection = projection, .body_diameter_px = 1.0};
}

bool near_point(sf::Vector2f a, sf::Vector2f b, float tolerance = 1e-3f) {
    return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance;
}

// World trails: a sample a frame at least WORLD_TRAIL_SAMPLE_INTERVAL apart, none while paused,
// kept for the fade time; drawn newest first up to the phosphor's last start, which takes a
// sample, and not once that faded; the velocities and the selection as they were; cut at the near
// plane and clipped to the window; a body no longer tracked keeps its trail until it fades;
// following moves them; trails off forgets them; many trails share WORLD_TRAIL_SAMPLES_MAX,
// further apart
void test_world_trails() {
    using namespace Constants::Graphics;
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    const float margin = 3.f;
    const uint32_t n = 4;
    std::vector<Vector> positions(n), velocities(n);
    sf::VertexArray vertices(sf::PrimitiveType::Points, n);
    for (uint32_t i = 0; i < n; i++) {
        BodyVertex::set_group(vertices[i], static_cast<uint8_t>(i));
    }
    Vector reference;
    WorldTrails trails;
    const auto frame = [&](double frame_time_s, double fade_s, ColorMode mode = ColorMode::GROUPS,
                               const Projection& projection = top_view(Kind::ORTHOGRAPHIC)) {
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = reference, .frame_time_s = frame_time_s, .fade_s = fade_s});
        trails.build(vertices, looks(projection), window, margin, mode, {});
        return world_lines(trails, mode);
    };
    const auto max_age = [](const std::vector<WorldLine>& lines) {
        float oldest = 0.f;
        for (const WorldLine& line : lines) {
            oldest = std::max(oldest, line.age);
        }
        return oldest;
    };

    // Body 1 moves 1 m a frame of 10 ms along x, at (3, 4, -12) m/s against (0, 0, -1): 13 m/s,
    // 12 receding, its last samples highlighted. The phosphor draws its trail until it starts anew.
    trails.track({1});
    velocities[1] = {3.0, 4.0, -13.0};
    reference = {0.0, 0.0, -1.0};
    std::vector<WorldLine> lines;
    for (int k = 0; k <= 150; k++) {
        positions[1] = {1.0 * k, 0.0, 0.0};
        BodyVertex::set_highlight(vertices[1], k > 140);
        lines = frame(0.01, 1.0);
        CHECK(lines.empty());
    }
    // Then it shows up to that frame, newest first and continuous, for the fade time
    trails.restart();
    positions[1] = {151.0, 0.0, 0.0};
    lines = frame(0.01, 1.0);
    bool ordered = true, continuous = true;
    for (size_t k = 1; k < lines.size(); k++) {
        ordered &= lines[k].age >= lines[k - 1].age;
        continuous &= lines[k].to == lines[k - 1].from;
    }
    CHECK(lines.size() >= 99 && lines.size() <= 101 && ordered && continuous);
    CHECK(near_point(lines.front().to, {551.f, 300.f}) && lines.front().age == 0.f
            && near_point(lines.front().from, {550.f, 300.f}) && lines.front().group == 1);
    CHECK(lines.back().age < 1.f && lines.back().age > 0.98f);
    CHECK(lines[1].highlighted && lines[10].highlighted && !lines[11].highlighted);
    for (const ColorMode mode : {ColorMode::SPEED, ColorMode::DOPPLER, ColorMode::GROUPS}) {
        lines = frame(0.0, 1.0, mode);
        const float expected = mode == ColorMode::SPEED ? 13.f : mode == ColorMode::DOPPLER ? 12.f
                                                                                         : 0.f;
        CHECK(lines.size() > 90 && lines[5].velocity == expected && lines[5].age > 0.f);
    }
    // Paused: nothing sampled, nothing older
    const uint64_t kept = trails.sample_count();
    const std::vector<WorldLine> paused = frame(0.0, 1.0);
    CHECK(trails.sample_count() == kept && paused.back().age == lines.back().age);
    // Following: the trails move with the view, so they stay put in the window
    trails.shift({5.0, -7.0, 0.0});
    trails.build(vertices, looks(top_view(Kind::ORTHOGRAPHIC, {5.0, -7.0, 0.0})), window, margin,
            ColorMode::GROUPS, {});
    const std::vector<WorldLine> followed = world_lines(trails, ColorMode::GROUPS);
    bool still = followed.size() == paused.size();
    for (size_t k = 0; still && k < followed.size(); k++) {
        still &= near_point(followed[k].from, paused[k].from)
                 && near_point(followed[k].to, paused[k].to);
    }
    CHECK(still);
    // ...and seen by the same camera, they move by as much
    trails.build(vertices, looks(top_view(Kind::ORTHOGRAPHIC)), window, margin, ColorMode::GROUPS,
            {});
    const std::vector<WorldLine> moved = world_lines(trails, ColorMode::GROUPS);
    const sf::Vector2f by(5.f, 7.f);
    CHECK(moved.size() == paused.size() && near_point(moved[3].from, paused[3].from + by)
            && near_point(moved[3].to, paused[3].to + by));
    trails.shift({-5.0, 7.0, 0.0});
    // As the body moves on, nothing newer than the restart; aged, and gone in the fade time
    for (int k = 152; k <= 260; k++) {
        positions[1] = {1.0 * k, 0.0, 0.0};
        lines = frame(0.01, 1.0);
        if (k == 201) {
            CHECK(lines.size() >= 49 && lines.size() <= 51
                    && near_point(lines.front().to, {551.f, 300.f})
                    && std::abs(lines.front().age - 0.5f) < 1e-3f);
            // Kept from the frame the phosphor started (the view the same), as drawn anew
            const Projection ortho = top_view(Kind::ORTHOGRAPHIC);
            trails.build(vertices, looks(ortho), window, margin + 1.f, ColorMode::GROUPS, {});
            trails.build(vertices, looks(ortho), window, margin, ColorMode::GROUPS, {});
            const std::vector<WorldLine> anew = world_lines(trails, ColorMode::GROUPS);
            bool same = anew.size() == lines.size();
            for (size_t i = 0; same && i < anew.size(); i++) {
                same &= anew[i].from == lines[i].from && anew[i].to == lines[i].to
                        && anew[i].age == lines[i].age;
            }
            CHECK(same);
        }
    }
    CHECK(lines.empty() && trails.sample_count() > 90);

    // Body 1 no longer tracked keeps its trail, up to then, until it fades; body 0 starts one
    const auto restarted = [&](const Projection& projection) {
        trails.restart();
        return frame(0.01, 1.0, ColorMode::GROUPS, projection);
    };
    const auto of_body = [](const std::vector<WorldLine>& from, uint8_t group) {
        return std::count_if(from.begin(), from.end(),
                [group](const WorldLine& line) { return line.group == group; });
    };
    trails.track({0});
    for (int k = 261; k <= 310; k++) {
        positions[0] = {0.0, k - 261.0, 0.0};
        positions[1] = {1.0 * k, 0.0, 0.0};
        frame(0.01, 1.0);
    }
    lines = restarted(top_view(Kind::ORTHOGRAPHIC));
    CHECK(of_body(lines, 1) >= 45 && of_body(lines, 1) <= 52 && of_body(lines, 0) >= 45
            && of_body(lines, 0) <= 52);
    for (int k = 312; k <= 362; k++) {
        positions[0] = {0.0, k - 261.0, 0.0};
        frame(0.01, 1.0);
    }
    lines = restarted(top_view(Kind::ORTHOGRAPHIC));
    CHECK(of_body(lines, 1) == 0 && of_body(lines, 0) >= 99 && trails.sample_count() <= 103);

    // In perspective, a line cut where it crosses the near plane (1 m from the eye), and none
    // behind it; in orthographic, clipped to the window grown by the margin
    trails.track({2});
    const Projection perspective = top_view(Kind::PERSPECTIVE);
    positions[2] = {0.001, 0.0, 0.0};
    restarted(perspective);
    positions[2] = {0.001, 0.0, 200.0};
    lines = restarted(perspective);
    CHECK(of_body(lines, 2) == 1 && near_point(lines[0].from, {400.001f, 300.f})
            && near_point(lines[0].to, {400.1f, 300.f}));
    positions[2] = {0.001, 0.0, 300.0};
    CHECK(of_body(restarted(perspective), 2) == 1);
    positions[2] = {-2000.0, 50.0, 0.0};
    restarted(top_view(Kind::ORTHOGRAPHIC));
    positions[2] = {2000.0, 50.0, 0.0};
    lines = restarted(top_view(Kind::ORTHOGRAPHIC));
    CHECK(lines[0].group == 2 && near_point(lines[0].from, {-margin, 250.f})
            && near_point(lines[0].to, {window.x + margin, 250.f}));

    // Trails off: every trail forgotten; back on, they start anew
    frame(0.01, 0.0);
    CHECK(trails.sample_count() == 0);
    CHECK(restarted(top_view(Kind::ORTHOGRAPHIC)).empty() && trails.sample_count() == 1);

    // Frames of 1 ms: a sample every WORLD_TRAIL_SAMPLE_INTERVAL (4 ms)
    WorldTrails fast;
    fast.track({3});
    for (int k = 0; k < 100; k++) {
        fast.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = 0.001, .fade_s = 1.0});
    }
    CHECK(fast.sample_count() >= 20 && fast.sample_count() <= 26);
    // The camera moving every frame of 1 ms, the phosphor starting anew each time: the newest
    // sample moves up to the body, and the trail still spans the fade time; paused, as many
    // restarts keep it as it was
    WorldTrails turning;
    turning.track({3});
    const auto turned = [&](double frame_time_s) {
        turning.restart();
        turning.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = frame_time_s, .fade_s = 1.0});
        turning.build(vertices, looks(top_view(Kind::ORTHOGRAPHIC)), window, margin,
                ColorMode::GROUPS, {});
        return world_lines(turning, ColorMode::GROUPS);
    };
    for (int k = 0; k <= 1500; k++) {
        positions[3] = {0.1 * k, 50.0, 0.0};
        lines = turned(0.001);
    }
    CHECK(near_point(lines.front().to, {550.f, 250.f}) && lines.front().age == 0.f
            && max_age(lines) > 0.99f && max_age(lines) < 1.f
            && turning.sample_count() <= 1.0 / 0.004 + 2);
    std::vector<WorldLine> still_paused;
    for (int k = 0; k < 1000; k++) {
        still_paused = turned(0.0);
    }
    bool kept_paused = still_paused.size() == lines.size();
    for (size_t k = 0; kept_paused && k < lines.size(); k++) {
        kept_paused = still_paused[k].from == lines[k].from && still_paused[k].to == lines[k].to
                      && still_paused[k].age == lines[k].age;
    }
    CHECK(kept_paused);

    // 600 trails of 30 s: WORLD_TRAIL_SAMPLES_MAX samples in all, far enough apart to span it
    const uint32_t many = 600;
    std::vector<Vector> many_positions(many), many_velocities(many);
    sf::VertexArray many_vertices(sf::PrimitiveType::Points, many);
    std::vector<uint32_t> all(many);
    std::iota(all.begin(), all.end(), 0u);
    WorldTrails crowded;
    crowded.track(all);
    for (int k = 0; k < 2000; k++) {
        for (uint32_t i = 0; i < many; i++) {
            many_positions[i] = {0.01 * k, 0.1 * i, 0.0};
        }
        if (k == 1999) {
            crowded.restart();
        }
        crowded.update(many_vertices, {.positions = many_positions.data(),
                .velocities = many_velocities.data(), .reference = {}, .frame_time_s = 0.02,
                .fade_s = 30.0});
    }
    crowded.build(many_vertices, looks(top_view(Kind::ORTHOGRAPHIC)), window, margin,
            ColorMode::GROUPS, {});
    const float oldest = max_age(world_lines(crowded, ColorMode::GROUPS));
    CHECK(crowded.sample_count() <= WORLD_TRAIL_SAMPLES_MAX && oldest > 29.f && oldest < 30.f);
}

// World trails' cues: every line's newer end with the depth code of its sample's distance from the
// eye (at least its body's radius away; in orthographic its depth behind the front plane), its
// older end with its own (neutral codes while they aren't worked out: Cue::Depth::active), and
// there the line's width and light: a body's without a radius its splat's and its vertex's, none
// if it's unlit; one's with a radius as wide as it is on screen within the limits
// (Disc::trail_radius_px()) and at full brightness
void test_world_trails_cues() {
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    std::vector<Vector> positions(3), velocities(3);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 3);
    for (uint8_t i = 0; i < 3; i++) {
        BodyVertex::set_group(vertices[i], i);
    }
    BodyVertex::set_size(vertices[1], Cue::size_code(-7.f));  // a lit particle's
    WorldTrails trails;
    trails.track({0, 1, 2});
    // Body 0 has a radius of 150 m (the eye inside it, or a disc 150 px in radius in orthographic),
    // body 2 of 0.1 m (a point), body 1 none; they move along x, 100 m below the eye
    const std::vector<Cue::SizedBody> sized{
            {.index = 0, .size_code = Cue::size_code(4.f), .size_log2 = 4.f, .radius_m = 150.0},
            {.index = 2, .size_code = Cue::size_code(-3.f), .size_log2 = -3.f, .radius_m = 0.1}};
    const auto update = [&] {
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = 0.01, .fade_s = 1.0, .sized = sized});
    };
    for (int k = 0; k <= 50; k++) {
        positions[0] = {2.0 * k, 0.0, 0.0};
        positions[1] = {-3.0 * k, 0.0, 0.0};
        positions[2] = {-2.0 * k, 1.0, 0.0};
        update();
    }
    trails.restart();
    update();
    const auto check_lines = [&](const Projection& projection, const Cue::Depth& cue,
                                     double diameter_px = 1.0) {
        const Disc::View view{.projection = projection, .body_diameter_px = diameter_px};
        trails.build(vertices, view, window, 3.f, ColorMode::GROUPS, cue);
        const sf::VertexArray& lines = trails.segments();
        // A line end's sample, from its window position: 1 px a metre at the plane's depth
        const auto camera = [&](const sf::Vertex& end) {
            return Vector(end.position.x - 400.0, 300.0 - end.position.y, 100.0);
        };
        const double radii_m[3] = {150.0, 0.0, 0.1};
        const auto expected_depth = [&](const sf::Vertex& end) {
            return cue.active ? cue.code(camera(end), radii_m[BodyVertex::group(end)])
                              : Cue::DEPTH_NEUTRAL;
        };
        const auto splat_px = static_cast<float>(diameter_px);
        const float half_widths[3] = {
                std::max(Constants::Graphics::TRAIL_WIDTH_MAX_PX, splat_px) / 2.f, splat_px / 2.f,
                splat_px / 2.f};
        const float lights[3] = {-1.f, std::exp2(-7.f), -1.f};
        bool all = lines.getVertexCount() > 280;
        for (size_t k = 0; k + 1 < lines.getVertexCount(); k += 2) {
            const sf::Vertex& older = lines[k];
            const sf::Vertex& newer = lines[k + 1];
            const uint8_t body = BodyVertex::group(newer);
            all &= BodyVertex::depth(newer) == expected_depth(newer)
                   && BodyVertex::depth(older) == expected_depth(older)
                   && BodyVertex::size(newer) == Cue::SIZE_NEUTRAL
                   && older.texCoords.x == half_widths[body]
                   && std::abs(older.texCoords.y / lights[body] - 1.f) < 1e-6f;
        }
        return all;
    };
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(100.0, true)));
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(100.0, false)));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::Depth{}));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::orthographic_depth(100.0, 50.0)));
    // A new view of the depths draws them anew, and so does another size of the splats
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(50.0, true)));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::Depth{}, 4.0));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::Depth{}, 9.0));
    // An unlit particle leaves no trail, which would hide others, but for the selection's
    const auto particle_shows = [&](uint8_t size, bool highlighted) {
        BodyVertex::set_size(vertices[1], size);
        BodyVertex::set_highlight(vertices[1], highlighted);
        trails.restart();
        update();
        trails.build(vertices, {.projection = top_view(Kind::ORTHOGRAPHIC),
                .body_diameter_px = 1.0}, window, 3.f, ColorMode::GROUPS, {});
        const std::vector<WorldLine> lines = world_lines(trails, ColorMode::GROUPS);
        return std::any_of(lines.begin(), lines.end(),
                [](const WorldLine& line) { return line.group == 1; });
    };
    CHECK(particle_shows(Cue::size_code(-7.f), false) && !particle_shows(Cue::SIZE_DARK, false)
            && particle_shows(Cue::SIZE_DARK, true));
}

// The trails of the bodies with a radius: drawn every frame up to where they are, whatever the
// phosphor does, also between samples and as a run pauses, while those that stand in for its show
// up to its last start; as wide as the body is on screen where it was, and at full brightness
// whatever its light, a black hole's too; all of it gone in the fade time
void test_world_trails_sized() {
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    std::vector<Vector> positions(2), velocities(2);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 2);
    BodyVertex::set_group(vertices[0], 0);
    BodyVertex::set_group(vertices[1], 1);
    // Body 0 has a radius of 2 m, 2 px on the plane; body 1 none
    std::vector<Cue::SizedBody> sized{
            {.index = 0, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 2.0}};
    const auto of_body = [](const std::vector<WorldLine>& lines, uint8_t group) {
        std::vector<WorldLine> its;
        std::copy_if(lines.begin(), lines.end(), std::back_inserter(its),
                [group](const WorldLine& line) { return line.group == group; });
        return its;
    };
    WorldTrails trails;
    trails.track({0, 1});
    std::vector<WorldLine> lines;
    const auto frame = [&](double frame_time_s, double diameter_px = 1.0,
                               const Projection& projection = top_view(Kind::ORTHOGRAPHIC)) {
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = frame_time_s, .fade_s = 1.0, .sized = sized});
        trails.build(vertices, {.projection = projection, .body_diameter_px = diameter_px}, window,
                5.f, ColorMode::GROUPS, {});
        lines = world_lines(trails, ColorMode::GROUPS);
    };
    const auto place = [&](double x) {
        positions[0] = {x, 0.0, 0.0};
        positions[1] = {x, 40.0, 0.0};
    };
    // A still view: body 0's trail to where it is at every frame, 2.5 ms apart, though samples are
    // due every 4 ms (from the second one on: the first goes with the body until then), and none
    // of body 1's; no sample more than they are
    bool up_to_now = true;
    for (int k = 0; k <= 200; k++) {
        place(0.5 * k);
        frame(0.0025);
        up_to_now &= of_body(lines, 1).empty();
        if (k > 1) {
            up_to_now &= !lines.empty() && lines.front().age == 0.f
                         && near_point(lines.front().to, {400.f + 0.5f * k, 300.f})
                         && near_point(lines.back().from, {400.5f, 300.f});
        }
    }
    CHECK(up_to_now && trails.sample_count() <= 2 * (0.5 / 0.004 + 2));
    CHECK(std::all_of(lines.begin(), lines.end(), [](const WorldLine& line) {
        return line.half_width == 2.f && line.light == -1.f;
    }));
    // Paused a little further on: to there too, all along no older
    const float oldest = lines.back().age;
    place(101.5);
    frame(0.0);
    CHECK(near_point(lines.front().to, {501.5f, 300.f}) && lines.back().age == oldest);
    // Another size of the splats: all of it at once; and as bright though the body gives no light
    BodyVertex::set_size(vertices[0], Cue::SIZE_DARK);
    frame(0.0, 5.0);
    CHECK(!lines.empty() && std::all_of(lines.begin(), lines.end(), [](const WorldLine& line) {
        return line.half_width == 2.5f && line.light == -1.f;
    }));
    // The camera moving: body 1's up to then, with body 0's after them; then only body 0's goes on
    trails.restart();
    frame(0.0025);
    const size_t with_both = lines.size();
    CHECK(!of_body(lines, 1).empty() && lines.front().group == 1 && lines.back().group == 0
            && near_point(of_body(lines, 1).front().to, {501.5f, 260.f}));
    for (int k = 0; k < 40; k++) {
        place(102.0 + 0.5 * k);
        frame(0.0025);
    }
    CHECK(near_point(of_body(lines, 1).front().to, {501.5f, 260.f})
            && near_point(of_body(lines, 0).front().to, {521.5f, 300.f})
            && of_body(lines, 0).size() > with_both / 2);

    // In perspective as wide as it was there: from 100 m to 25 m from the eye, 2 to 3 px in radius
    // (its limit) of 2 to 8
    trails.clear();
    for (int k = 0; k <= 30; k++) {
        positions[0] = {0.1 * k, 0.0, 2.5 * k};
        frame(0.01, 1.0, top_view(Kind::PERSPECTIVE));
    }
    bool as_wide = lines.size() == 30;
    for (size_t k = 0; k < lines.size(); k++) {
        const double d = std::hypot(100.0 - 2.5 * (30.0 - k), 0.1 * (30.0 - k));
        const double radius_px = 100.0 * 2.0 / std::sqrt(d * d - 4.0);
        as_wide &= std::abs(lines[k].half_width - std::min(radius_px, 3.0)) < 1e-5;
    }
    CHECK(as_wide && lines.front().half_width == 3.f && lines.back().half_width < 2.1f);
    // Gone once faded, the body standing still
    for (int k = 0; k < 110; k++) {
        frame(0.01);
    }
    CHECK(lines.empty());
}

// Which trails of bodies with a radius lie over which, the first over the next: the selection's,
// then the bigger bodies', and those of bodies alike by age. And a body too close on screen to the
// bigger one it goes round to be told apart from it has none: by how far apart they are, not by how
// far apart they look from here, and whatever other body passes by
void test_world_trails_apart() {
    using Kind = Projection::Kind;
    // A planet, its two moons, the second the bigger, and another planet like it, 1 px a metre
    const std::vector<Cue::SizedBody> sized{
            {.index = 0, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 1.0},
            {.index = 1, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 10.0},
            {.index = 2, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 2.0},
            {.index = 3, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 10.0}};
    std::vector<Vector> positions(4), velocities(4);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 4);
    for (uint8_t i = 0; i < 4; i++) {
        BodyVertex::set_group(vertices[i], i);
    }
    // The lines after all have moved along x for 0.1 s, the moons at these offsets from the planet
    const auto lines_of = [&](Vector moon, Vector bigger_moon, double scale = 1.0) {
        WorldTrails trails;
        trails.track({0, 1, 2, 3});
        for (int k = 0; k <= 10; k++) {
            positions[1] = {static_cast<double>(k), 0.0, 0.0};
            positions[0] = positions[1] + moon;
            positions[2] = positions[1] + bigger_moon;
            positions[3] = positions[1] + Vector(0.0, 200.0, 0.0);
            trails.update(vertices, {.positions = positions.data(),
                    .velocities = velocities.data(), .reference = {}, .frame_time_s = 0.01,
                    .fade_s = 1.0, .sized = sized});
        }
        Projection view = top_view(Kind::ORTHOGRAPHIC);
        view.scale *= scale;
        trails.build(vertices, {.projection = view, .body_diameter_px = 1.0}, {800.f, 600.f}, 5.f,
                ColorMode::GROUPS, {});
        return world_lines(trails, ColorMode::GROUPS);
    };
    // The bodies in the order of their lines, each once a run of them
    const auto order = [](const std::vector<WorldLine>& lines) {
        std::vector<int> bodies;
        for (const WorldLine& line : lines) {
            if (bodies.empty() || bodies.back() != line.group) {
                bodies.push_back(line.group);
            }
        }
        return bodies;
    };
    // How bright a body's trail starts, if it has one
    const auto level = [](const std::vector<WorldLine>& lines, uint8_t body) {
        const auto its = std::find_if(lines.begin(), lines.end(),
                [body](const WorldLine& line) { return line.group == body; });
        return its != lines.end() ? std::optional(-its->light) : std::nullopt;
    };
    const Vector far_off(0.0, 50.0, 0.0);
    // The planets' in turn, 10 lines each, then the bigger moon's, then the smaller's
    const std::vector<int> planets{1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3};
    std::vector<int> expected = planets;
    expected.insert(expected.end(), {2, 0});
    std::vector<WorldLine> lines = lines_of({0.0, -30.0, 0.0}, far_off);
    CHECK(lines.size() == 40 && order(lines) == expected && level(lines, 0) == 1.f);
    // The selection's before them
    BodyVertex::set_highlight(vertices[0], true);
    expected = {0};
    expected.insert(expected.end(), planets.begin(), planets.end());
    expected.push_back(2);
    CHECK(order(lines_of({0.0, -30.0, 0.0}, far_off)) == expected);
    // Told apart from the planet from 3 px on, wholly from 8, unless it's selected: also straight
    // behind it, and as close as that to the other moon; zoomed in too
    CHECK(level(lines_of({0.0, -1.0, 0.0}, far_off), 0) == 1.f);
    BodyVertex::set_highlight(vertices[0], false);
    CHECK(!level(lines_of({0.0, -2.9, 0.0}, far_off), 0)
            && level(lines_of({0.0, -4.25, 0.0}, far_off), 0) == 0.15625f
            && level(lines_of({0.0, -5.5, 0.0}, far_off), 0) == 0.5f
            && level(lines_of({0.0, -8.0, 0.0}, far_off), 0) == 1.f);
    CHECK(level(lines_of({0.0, 0.0, 20.0}, far_off), 0) == 1.f
            && level(lines_of({0.0, -20.0, 0.0}, {0.0, -25.0, 0.0}), 0) == 1.f);
    CHECK(!level(lines_of({0.0, -20.0, 0.0}, far_off, 0.1), 0)
            && level(lines_of({0.0, -1.0, 0.0}, far_off, 10.0), 0) == 1.f);
}

// World trails while the view follows body 0, which moves 1 m a frame along x, with body 1 10 m
// above it rising 0.5 m a frame. Fixed in space, they start anew every frame the view moves and
// show the paths through space up to the bodies, continuous; in the followed selection's frame
// they move with the view (shift()), showing body 1's motion around body 0 and none of body 0's.
// clear() forgets every trail at once, and every shift: then the samples are the positions
// themselves, and a trail 1.5e11 m out, seen from an ulp away, ends on its body to the bit.
void test_world_trails_following() {
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    const float margin = 3.f;
    std::vector<Vector> positions(2), velocities(2);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 2);
    BodyVertex::set_group(vertices[0], 0);
    BodyVertex::set_group(vertices[1], 1);
    const auto place = [&](int k) {
        positions[0] = {1.0 * k, 0.0, 0.0};
        positions[1] = {1.0 * k, 10.0 + 0.5 * k, 0.0};
    };
    const auto frame = [&](WorldTrails& trails, const Projection& projection) {
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = 0.01, .fade_s = 1.0});
        trails.build(vertices, looks(projection), window, margin, ColorMode::GROUPS, {});
        return world_lines(trails, ColorMode::GROUPS);
    };
    // A body's lines, newest first: continuous, from `tail` to `head`
    const auto trail_of = [](const std::vector<WorldLine>& lines, uint8_t group) {
        std::vector<WorldLine> of_body;
        std::copy_if(lines.begin(), lines.end(), std::back_inserter(of_body),
                [group](const WorldLine& line) { return line.group == group; });
        return of_body;
    };
    const auto runs = [](const std::vector<WorldLine>& lines, sf::Vector2f tail, sf::Vector2f head,
                              size_t count) {
        bool continuous = lines.size() == count;
        for (size_t k = 1; continuous && k < lines.size(); k++) {
            continuous = lines[k].to == lines[k - 1].from;
        }
        return continuous && near_point(lines.front().to, head)
               && near_point(lines.back().from, tail);
    };

    // Fixed in space: the camera's target on body 0, the trails starting anew every frame
    WorldTrails in_space;
    in_space.track({0, 1});
    std::vector<WorldLine> lines;
    for (int k = 0; k <= 50; k++) {
        place(k);
        in_space.restart();
        lines = frame(in_space, top_view(Kind::ORTHOGRAPHIC, positions[0]));
    }
    CHECK(runs(trail_of(lines, 0), {350.f, 300.f}, {400.f, 300.f}, 50));
    CHECK(runs(trail_of(lines, 1), {350.f, 290.f}, {400.f, 265.f}, 50));

    // In the followed frame: moved with the view, shown once the phosphor starts anew
    WorldTrails followed;
    followed.track({0, 1});
    for (int k = 0; k <= 50; k++) {
        place(k);
        if (k > 0) {
            followed.shift({1.0, 0.0, 0.0});
        }
        if (k == 50) {
            followed.restart();
        }
        lines = frame(followed, top_view(Kind::ORTHOGRAPHIC, positions[0]));
        if (k == 49) {
            CHECK(lines.empty());
        }
    }
    CHECK(trail_of(lines, 0).empty());
    CHECK(runs(trail_of(lines, 1), {400.f, 290.f}, {400.f, 265.f}, 50));

    // Cleared: no line left, the tracked bodies start anew
    followed.clear();
    CHECK(followed.segments().getVertexCount() == 0);
    place(51);
    followed.restart();
    CHECK(frame(followed, top_view(Kind::ORTHOGRAPHIC, positions[0])).empty()
            && followed.sample_count() == 2);

    // 1.5e11 m out, moving an ulp (2^-15 m) a frame, seen 10 px an ulp from a camera whose
    // positions are taken from its target on the body: after a long follow in the followed frame
    // (samples 3.5e11 m from its origin, of twice the ulp), cleared
    WorldTrails far;
    far.track({0});
    far.shift({-2e11, 0.0, 0.0});
    far.clear();
    const double ulp = std::ldexp(1.0, -15);
    for (int k = 0; k <= 20; k++) {
        positions[0] = {1.5e11 + k * ulp, 0.0, 0.0};
        far.restart();
        Projection projection = top_view(Kind::ORTHOGRAPHIC);
        projection.origin = positions[0];
        projection.scale = projection.reference_scale = 10.0 / ulp;
        lines = frame(far, projection);
    }
    CHECK(runs(trail_of(lines, 0), {200.f, 300.f}, {400.f, 300.f}, 20));
    bool even = true;
    for (size_t k = 0; k < lines.size(); k++) {
        even &= lines[k].to == sf::Vector2f(400.f - 10.f * k, 300.f);
    }
    CHECK(even);
}
}  // namespace


void Tests::world_trails() {
    RUN(test_world_trails);
    RUN(test_world_trails_cues);
    RUN(test_world_trails_sized);
    RUN(test_world_trails_apart);
    RUN(test_world_trails_following);
}
