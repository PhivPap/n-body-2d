#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/ToneMath.hpp"
#include "RendererGlTest.hpp"


namespace {
// Block maxima of `counts` bodies, one block each
std::vector<Body> blocks_of(const std::vector<uint32_t>& counts) {
    const uint32_t per_row = SIZE.x / Constants::Graphics::EXPOSURE_BLOCK_PX;
    std::vector<Body> bodies;
    for (uint32_t k = 0; k < counts.size(); k++) {
        const uint32_t x = (k % per_row) * Constants::Graphics::EXPOSURE_BLOCK_PX + 3;
        const uint32_t y = (k / per_row) * Constants::Graphics::EXPOSURE_BLOCK_PX + 5;
        const auto stacked = stack(x, y, counts[k]);
        bodies.insert(bodies.end(), stacked.begin(), stacked.end());
    }
    return bodies;
}

void test_exposure(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    // Log-uniform block maxima from 1 to ~1000 bodies
    std::mt19937 random(11);
    std::uniform_real_distribution<float> log2_count(0.f, 10.f);
    std::vector<uint32_t> counts(700);
    for (uint32_t& count : counts) {
        count = static_cast<uint32_t>(std::exp2(log2_count(random)));
    }
    std::vector<float> maxima(counts.begin(), counts.end());
    const float expected = ToneMath::quantile(maxima, AUTO_WHITE_QUANTILE);
    renderer.resize(SIZE);  // snaps
    renderer.draw(window, vertices(blocks_of(counts)), frame());
    const float measured = renderer.read_white_point();
    CHECK(std::abs(std::log2(measured / expected)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Nothing visible: kept
    renderer.draw(window, vertices({}), frame());
    CHECK(renderer.read_white_point() == measured);
    // Followed in log space: halfway after ln 2 time constants
    HdrRenderer::Frame slow = frame();
    slow.frame_time_s = std::chrono::duration<double>(EXPOSURE_ADAPT_TIME).count() * std::log(2.0);
    std::vector<uint32_t> bright(counts.size(), 4000);
    renderer.draw(window, vertices(blocks_of(bright)), slow);
    const float halfway = std::sqrt(measured * 4000.f);
    const auto octaves = [](float a, float b) { return std::abs(std::log2(a / b)); };
    CHECK(octaves(renderer.read_white_point(), halfway) <= 0.5f / EXPOSURE_BINS_PER_OCTAVE);
    // A resize snaps to the measured value
    renderer.resize(SIZE);
    renderer.draw(window, vertices(blocks_of(bright)), slow);
    CHECK(octaves(renderer.read_white_point(), 4000.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // This frame's light, not the trails' (which still hold the bright blocks)
    HdrRenderer::Frame trails = slow;
    trails.trails_fade_s = 100.0;
    trails.frame_time_s = 10.0;  // the white point follows at once
    renderer.draw(window, vertices(blocks_of(bright)), trails);
    renderer.draw(window, vertices(stack(50, 50, 3)), trails);
    CHECK(octaves(renderer.read_white_point(), 3.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.set_groups(std::vector{group(sf::Color::White, 0.1f)});
    renderer.resize(SIZE);
    renderer.draw(window, vertices(stack(50, 50, 3)), frame());
    CHECK(octaves(renderer.read_white_point(), 0.3f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Cued light far beyond a body's, a body 2^30 times as bright (its size cue)
    renderer.set_groups(std::vector{group(sf::Color::White)});
    renderer.resize(SIZE);
    renderer.draw(window, vertices({{.pos = {50.5f, 50.5f}, .size = Cue::size_code(30.f)}}),
            frame());
    CHECK(octaves(renderer.read_white_point(), std::exp2(30.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // A lit scene's stars aren't metered: the white point the light they give a body, 2^-20 of
    // a glowing body's
    const std::vector<Body> lit_scene{{.pos = {50.5f, 50.5f}, .size = Cue::size_code(10.f)},
            {.pos = {150.5f, 100.5f}, .size = Cue::size_code(-20.f)}};
    HdrRenderer::Frame unmetered = frame();
    unmetered.reflected = true;
    unmetered.unmetered_count = 1;
    unmetered.unmetered[0] = {50.5f, 50.5f, 3.f};
    renderer.resize(SIZE);
    renderer.draw(window, vertices(lit_scene), unmetered);
    CHECK(octaves(renderer.read_white_point(), std::exp2(-20.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(lit_scene), frame());
    CHECK(octaves(renderer.read_white_point(), std::exp2(10.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Kept in absolute terms: zoomed in, the gain 4 times as much (the frame's light a quarter in
    // absolute terms), the white point it had is a quarter of the frame's light, and it follows on
    // from there; a body far beyond the start gives a 64th, and sets it too
    HdrRenderer::Frame zoomed = frame();
    zoomed.frame_time_s = 1e-9;  // no following
    renderer.resize(SIZE);
    renderer.draw(window, vertices(stack(50, 50, 8)), zoomed);
    const float before_zoom = renderer.read_white_point();
    zoomed.exposure_gain = 4.0;
    renderer.draw(window, vertices(stack(50, 50, 8)), zoomed);
    CHECK(octaves(renderer.read_white_point(), before_zoom / 4.f) < 1e-3f);
    renderer.resize(SIZE);  // snaps
    renderer.draw(window, vertices({{.pos = {50.5f, 50.5f}, .size = Cue::size_code(-6.f)}}),
            zoomed);
    CHECK(octaves(renderer.read_white_point(), 1.f / 64.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Zoomed in 2^15 times, the gain 2^30: bodies that far beyond the target give 2^-30 of a
    // body's light at it, far below what the bins held when they started at a fixed level, and
    // the white point is still theirs, 8 bodies' in absolute terms; from a snap, and carried
    // over from the same light at the gain 1
    const std::vector<Body> far_stack(8, Body{.pos = {50.5f, 50.5f}, .size = Cue::size_code(-30.f)});
    HdrRenderer::Frame far_in = frame();
    far_in.exposure_gain = std::exp2(30.0);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(far_stack), far_in);
    CHECK(octaves(renderer.read_white_point(), 8.f * std::exp2(-30.f))
            <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(stack(50, 50, 8)), frame());
    const float at_start = renderer.read_white_point();
    far_in.frame_time_s = 1e-9;  // no following
    renderer.draw(window, vertices(far_stack), far_in);
    CHECK(octaves(renderer.read_white_point(), at_start * std::exp2(-30.f)) < 1e-3f);
    far_in.frame_time_s = 10.0;  // followed at once
    renderer.draw(window, vertices(far_stack), far_in);
    CHECK(octaves(renderer.read_white_point(), 8.f * std::exp2(-30.f))
            <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // The bins move with the gain: measured in the very frame it changes, the light is still in
    // them (4 bodies, where the last white point's bins, left where they were, start 2^7 above)
    renderer.resize(SIZE);
    renderer.draw(window, vertices(stack(50, 50, 8)), frame());
    const std::vector<Body> fewer(4, Body{.pos = {50.5f, 50.5f}, .size = Cue::size_code(-30.f)});
    renderer.draw(window, vertices(fewer), far_in);
    CHECK(octaves(renderer.read_white_point(), 4.f * std::exp2(-30.f))
            <= 1.f / EXPOSURE_BINS_PER_OCTAVE);

    // A body's light is measured the same wherever it is on the pixels, also across a block's
    // edge (pixel 56): all of it, where its brightest pixel holds a quarter to all of it
    float lowest = std::numeric_limits<float>::infinity(), highest = 0.f;
    for (const sf::Vector2f offset : {sf::Vector2f(0.f, 0.f), sf::Vector2f(0.5f, 0.f),
                 sf::Vector2f(0.5f, 0.5f), sf::Vector2f(0.3f, 0.8f), sf::Vector2f(5.4f, 0.5f),
                 sf::Vector2f(5.5f, 5.5f)}) {
        renderer.resize(SIZE);
        renderer.draw(window, vertices({{.pos = sf::Vector2f(50.5f, 50.5f) + offset}}), frame());
        lowest = std::min(lowest, renderer.read_white_point());
        highest = std::max(highest, renderer.read_white_point());
    }
    CHECK(highest / lowest < 1.02f && octaves(highest, 1.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // A smooth field counts what its pixels hold: 3 bodies on every pixel, not the 12 of their
    // 2x2 windows
    std::vector<Body> smooth;
    for (uint32_t y = 0; y < SIZE.y; y++) {
        for (uint32_t x = 0; x < SIZE.x; x++) {
            const auto stacked = stack(x, y, 3);
            smooth.insert(smooth.end(), stacked.begin(), stacked.end());
        }
    }
    renderer.resize(SIZE);
    renderer.draw(window, vertices(smooth), frame());
    CHECK(octaves(renderer.read_white_point(), 3.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Between the two, by how alone the brightest window is: a row of bodies of 64 times a body's
    // light across the window, one a pixel, whose windows hold two each and twice the mean of the
    // pixels around them, counts 4/3 of a window's mean (ToneMath::block_light()), not twice it
    std::vector<Body> row;
    for (uint32_t x = 0; x < SIZE.x; x++) {
        row.push_back({.pos = {x + 0.5f, 50.5f}, .size = Cue::size_code(6.f)});
    }
    renderer.resize(SIZE);
    renderer.draw(window, vertices(row), frame());
    CHECK(ToneMath::block_light(32.f, 16.f) < 43.f
            && octaves(renderer.read_white_point(), ToneMath::block_light(32.f, 16.f))
                       <= 1.f / EXPOSURE_BINS_PER_OCTAVE);

    // A lit scene's white point lets the brightest fiftieth of its blocks overexpose: with 3
    // blocks of 2^10 bodies among 200 of 4, it is the 4 bodies', where a scene of glowing bodies,
    // metered to its brightest thousandth, takes the 2^10
    std::vector<uint32_t> field(200, 4);
    field[17] = field[90] = field[151] = 1024;
    HdrRenderer::Frame lit_field = frame();
    lit_field.reflected = true;
    renderer.resize(SIZE);
    renderer.draw(window, vertices(blocks_of(field)), lit_field);
    CHECK(octaves(renderer.read_white_point(), 4.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(blocks_of(field)), frame());
    CHECK(octaves(renderer.read_white_point(), 1024.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // 5 such blocks are more than a fiftieth: the lit scene's white point is theirs too
    field[3] = field[120] = 1024;
    renderer.resize(SIZE);
    renderer.draw(window, vertices(blocks_of(field)), lit_field);
    CHECK(octaves(renderer.read_white_point(), 1024.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);

    // Light that jumps beyond the bins without a snap: the white point goes to their end, half
    // their range a frame, the next frame's bins with it, and is there within a few frames.
    // Down 30 octaves (a lit scene's star no longer metered: frame 2), then up 50 (frame 3).
    const float half_octaves = EXPOSURE_HISTOGRAM_BINS / EXPOSURE_BINS_PER_OCTAVE / 2.f;
    HdrRenderer::Frame at_once = frame();
    at_once.frame_time_s = 10.0;
    HdrRenderer::Frame lit = unmetered;
    lit.frame_time_s = 10.0;
    renderer.resize(SIZE);
    renderer.draw(window, vertices(lit_scene), at_once);
    CHECK(octaves(renderer.read_white_point(), std::exp2(10.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.draw(window, vertices(lit_scene), lit);
    const float first_down = std::log2(renderer.read_white_point());
    CHECK(first_down >= 10.f - half_octaves && first_down <= 10.f - half_octaves + 0.25f);
    renderer.draw(window, vertices(lit_scene), lit);
    CHECK(octaves(renderer.read_white_point(), std::exp2(-20.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    const std::vector<Body> bright_body{{.pos = {150.5f, 100.5f}, .size = Cue::size_code(30.f)}};
    renderer.draw(window, vertices(bright_body), lit);
    const float first_up = std::log2(renderer.read_white_point());
    CHECK(first_up > 0.f && first_up <= -20.f + half_octaves + 0.01f);
    renderer.draw(window, vertices(bright_body), lit);
    renderer.draw(window, vertices(bright_body), lit);
    CHECK(octaves(renderer.read_white_point(), std::exp2(30.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // And from a snap, there in one frame from anywhere: 2^30 from 2^-20, and back
    renderer.draw(window, vertices(lit_scene), lit);
    renderer.draw(window, vertices(lit_scene), lit);
    renderer.draw(window, vertices(lit_scene), lit);
    CHECK(octaves(renderer.read_white_point(), std::exp2(-20.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(bright_body), frame());
    CHECK(octaves(renderer.read_white_point(), std::exp2(30.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(lit_scene), unmetered);
    CHECK(octaves(renderer.read_white_point(), std::exp2(-20.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Nothing visible from the start: a body a pixel, from which it follows what comes
    HdrRenderer fresh(SIZE);
    fresh.set_groups(std::vector{group(sf::Color::White)});
    fresh.draw(window, vertices({}), frame());
    CHECK(fresh.read_white_point() == 1.f);
    fresh.draw(window, vertices(stack(50, 50, 8)), at_once);
    CHECK(octaves(fresh.read_white_point(), 8.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
}

// The white point with bodies at their real size: up to that of the light on them alone, by the
// frame's share, where the points around them outnumber their blocks
void test_disc_exposure(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    const Projection perspective = disc_projection();
    const Cue::Depth depth = Cue::depth(10.0, true);
    static const sf::VertexArray no_lines;
    const auto octaves = [](float a, float b) { return std::abs(std::log2(a / b)); };
    const float bin = 1.f / EXPOSURE_BINS_PER_OCTAVE;
    // A disc 6 px in radius off the window's centre (at (88, 80): coverage is looked up where its
    // light is), on four blocks, and a point in every other block but those around it, each 2^-20
    // of a body's light: 13 octaves below the disc's
    const auto scene = [&](uint8_t disc_size, float points_log2) {
        DiscScene discs;
        discs.add(perspective, depth, {-4.0, -1.6, 10.0}, 0.6, 0, false, disc_size);
        for (uint32_t y = 0; y < SIZE.y / EXPOSURE_BLOCK_PX; y++) {
            for (uint32_t x = 0; x < SIZE.x / EXPOSURE_BLOCK_PX; x++) {
                if (x < 9 || x > 12 || y < 8 || y > 11) {
                    discs.bodies.push_back({.pos = {x * EXPOSURE_BLOCK_PX + 3.5f,
                                                    y * EXPOSURE_BLOCK_PX + 5.5f},
                            .depth = depth.code(Projection::Vec(0.0, 0.0, 10.0)),
                            .size = Cue::size_code(points_log2)});
                }
            }
        }
        return discs;
    };
    const auto white = [&](const DiscScene& discs, float share, bool with_discs = true) {
        HdrRenderer::Frame lit = frame();
        lit.reflected = true;  // the brightest fiftieth may overexpose
        lit.disc_white_share = share;
        renderer.resize(SIZE);  // snaps
        if (with_discs) {
            renderer.draw(window, vertices(discs.bodies), lit, no_lines, discs.batch);
        }
        else {
            renderer.draw(window, vertices(discs.bodies), lit);
        }
        return renderer.read_white_point();
    };
    const DiscScene faint = scene(Cue::SIZE_NEUTRAL, -20.f);
    const auto per_px = static_cast<float>(faint.discs[0].light_per_px);
    const float points = std::exp2(-20.f);
    CHECK(faint.bodies.size() > 700 && per_px > 4096.f * points);
    // No share: the points', whose blocks outnumber the disc's fifty to one; all of it: the
    // disc's; half of it: halfway in log space
    CHECK(octaves(white(faint, 0.f), points) <= bin);
    CHECK(octaves(white(faint, 1.f), per_px) <= bin);
    CHECK(octaves(white(faint, 0.5f), std::sqrt(points * per_px)) <= bin);
    CHECK(octaves(white(faint, 0.25f), ToneMath::white_with_discs(points, per_px, 0.25f)) <= bin);
    // A point 64 times as bright as the disc's surface at its limb (pixel 94, where the disc
    // covers 1%): its block's brightest window touches the disc without being wholly on it, so
    // its light isn't the disc's
    DiscScene limb = faint;
    limb.bodies.push_back({.pos = {94.5f, 80.5f},
            .depth = depth.code(Projection::Vec(0.0, 0.0, 10.0)),
            .size = Cue::size_code(std::log2(64.f * per_px))});
    CHECK(octaves(white(limb, 1.f), per_px) <= bin);
    // Never down: points brighter than the disc keep theirs
    const DiscScene bright = scene(Cue::SIZE_NEUTRAL, 3.f);
    CHECK(octaves(white(bright, 1.f), 8.f) <= bin && octaves(white(bright, 0.f), 8.f) <= bin);
    // A disc without light (a black hole's) has no white point of its own
    const DiscScene dark = scene(Cue::SIZE_DARK, -20.f);
    CHECK(octaves(white(dark, 1.f), points) <= bin);
    // The disc alone: its own either way
    DiscScene only;
    only.add(perspective, depth, {-4.0, -1.6, 10.0}, 0.6);
    CHECK(octaves(white(only, 0.f), per_px) <= bin && octaves(white(only, 1.f), per_px) <= bin);
    // A small disc measured as its surface's light wherever it is on the pixels, or somewhat less
    // where no window of 2x2 holds all of it, and one that turns into its splat as the splat: a
    // step of the white point there dimmed or lit up the whole view
    const auto lone_white = [&](double radius_px, sf::Vector2f offset) {
        DiscScene lone;
        lone.add(perspective, depth, {0.1 * offset.x, 0.1 * offset.y, 10.0}, 0.1 * radius_px);
        renderer.resize(SIZE);
        renderer.draw(window, vertices(lone.bodies), frame(), no_lines, lone.batch);
        return renderer.read_white_point() / static_cast<float>(lone.discs[0].light_per_px);
    };
    for (const double radius_px : {0.505, 0.7, 1.0, 1.5, 3.0, 8.0}) {
        float lowest = std::numeric_limits<float>::infinity(), highest = 0.f;
        for (int k = 0; k < 9; k++) {
            const float white_px = lone_white(radius_px, {0.4f * (k % 3), 0.4f * (k / 3)});
            lowest = std::min(lowest, white_px);
            highest = std::max(highest, white_px);
        }
        CHECK(lowest > (radius_px < 0.6 || radius_px > 2.0 ? 0.9f : 0.6f)
                && highest < std::exp2(bin) + 1e-3f);
    }
    // Without discs drawn the share does nothing
    DiscScene none = faint;
    none.bodies.erase(none.bodies.begin());
    CHECK(octaves(white(none, 1.f, false), points) <= bin);
    // Followed like any white point: from the points' towards the disc's, halfway in log space
    // after ln 2 time constants
    HdrRenderer::Frame slow = frame();
    slow.reflected = true;
    renderer.resize(SIZE);
    renderer.draw(window, vertices(faint.bodies), slow, no_lines, faint.batch);
    const float before = renderer.read_white_point();
    slow.disc_white_share = 1.f;
    slow.frame_time_s = std::chrono::duration<double>(EXPOSURE_ADAPT_TIME).count() * std::log(2.0);
    renderer.draw(window, vertices(faint.bodies), slow, no_lines, faint.batch);
    CHECK(octaves(before, points) <= bin
            && octaves(renderer.read_white_point(), std::sqrt(points * per_px)) <= bin);
}
}  // namespace


void Tests::exposure_pass(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_exposure, renderer, window);
    RUN(test_disc_exposure, renderer, window);
}
