#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "RendererGlTest.hpp"


namespace {
// Lines over the image (orbits) and the discs: a line behind a disc is hidden over it by as much
// as the disc covers its pixels and drawn beside it; one in front of it is drawn over it; one
// that runs from behind it to in front of it is hidden up to where it comes out of the sphere;
// in both projections, where an orthographic line in front of the discs' front plane shows too;
// and without discs in the frame every line is drawn, whatever its depth
void test_lines(HdrRenderer& renderer, sf::RenderTexture& window) {
    using Kind = Projection::Kind;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    HdrRenderer::Frame plain = frame(ColorMode::WHITE);
    plain.locked_white = 1.f;
    static const sf::VertexArray no_lines;
    const sf::Color color(0, 200, 100);
    constexpr uint32_t ROW = 96, FIRST = 102, LAST = 154;
    // The window's row of a line along it, from x = 100.5 to 156.5, with its ends' depth codes,
    // over a frame with the discs of `scene` (dark ones: no light), or without discs
    const auto row = [&](const Projection& projection, const DiscScene* scene, float code_left,
                             float code_right) {
        window.clear(sf::Color::Black);
        if (scene) {
            renderer.draw(window, vertices(scene->bodies), plain, no_lines, scene->batch);
        }
        else {
            renderer.draw(window, vertices(stack(10, 10, 1)), plain);
        }
        sf::VertexArray lines(sf::PrimitiveType::Lines);
        lines.append({{100.5f, ROW + 0.5f}, color, {code_left, 0.f}});
        lines.append({{156.5f, ROW + 0.5f}, color, {code_right, 0.f}});
        renderer.draw_lines(window, lines, projection);
        window.display();
        const sf::Image image = window.getTexture().copyToImage();
        std::vector<int> green(SIZE.x);
        for (uint32_t x = 0; x < SIZE.x; x++) {
            green[x] = image.getPixel({x, ROW}).g;
        }
        return green;
    };
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const bool perspective = kind == Kind::PERSPECTIVE;
        const Projection projection = disc_projection(kind);
        const Cue::Depth depth =
                perspective ? Cue::depth(10.0, true) : Cue::orthographic_depth(10.0, 8.0);
        // A depth's code: d_t over it, or how far behind the front plane it is over d_t
        const auto code = [&](double depth_m) {
            return static_cast<float>(perspective ? 10.0 / depth_m : (depth_m - 8.0) / 10.0);
        };
        // A dark sphere 10 m away on the axis with a radius of 1 m: about 10 px on screen
        DiscScene scene;
        scene.add(projection, depth, {0.0, 0.0, 10.0}, 1.0, 0, false, Cue::SIZE_DARK);
        const std::vector<int> behind = row(projection, &scene, code(15.0), code(15.0));
        const std::vector<float> nearest =
                renderer.read_nearest_discs({{0, static_cast<int>(ROW)}, {256, 1}});
        const std::vector<int> in_front = row(projection, &scene, code(8.5), code(8.5));
        // From behind the sphere on the left to in front of it on the right, coming out of it
        // left of its centre
        const float left = code(perspective ? 12.0 : 10.5), right = code(perspective ? 7.0 : 8.0);
        const std::vector<int> through = row(projection, &scene, left, right);
        const std::vector<int> before_plane = row(projection, &scene, code(7.0), code(7.0));
        bool hidden = true, over = true, emerging = true;
        int covered = 0, partly = 0, inside = 0, outside = 0;
        for (uint32_t x = FIRST; x <= LAST; x++) {
            const float coverage = nearest[4 * x + 1];
            covered += coverage == 1.f;
            partly += coverage > 0.f && coverage < 1.f;
            hidden &= std::abs(behind[x] - color.g * (1.f - coverage)) <= 1.f;
            over &= in_front[x] == color.g;
            // The line's code there, between its ends', and with it its distance as the disc's is
            // measured: skipped within a percent or two of the sphere's surface
            const double s = (x + 0.5 - 100.5) / 56.0;
            const double line_code = left + s * (right - left);
            const sf::Vector2<double> px(x + 0.5, ROW + 0.5);
            const double line_ratio = perspective
                                              ? std::hypot((px.x - 128.0) / 100.0,
                                                        (px.y - 96.0) / 100.0, 1.0)
                                                        / line_code
                                              : line_code;
            const std::optional<double> hit = Disc::hit(scene.discs[0], projection, px);
            const double disc_ratio =
                    hit ? perspective ? *hit / 10.0 : (*hit - 8.0) / 10.0 : 1e30;
            if (std::abs(line_ratio / disc_ratio - 1.0) > 0.015 && (coverage == 0.f || hit)) {
                const bool behind_it = line_ratio > disc_ratio;
                emerging &= std::abs(through[x] - color.g * (behind_it ? 1.f - coverage : 1.f))
                            <= 1.f;
                inside += behind_it && coverage == 1.f;
                outside += !behind_it && coverage == 1.f;
            }
        }
        CHECK(hidden && covered >= 16 && partly >= 1);
        CHECK(over);
        CHECK(emerging && inside >= 4 && outside >= 4);
        if (!perspective) {
            CHECK(std::all_of(before_plane.begin() + FIRST, before_plane.begin() + LAST + 1,
                    [&](int g) { return g == color.g; }));
        }
        // No discs in the frame: nothing hides the line, whatever its depth
        const std::vector<int> alone = row(projection, nullptr, code(15.0), code(15.0));
        CHECK(std::all_of(alone.begin() + FIRST, alone.begin() + LAST + 1,
                [&](int g) { return g == color.g; }));
        CHECK(renderer.disc_cover() == nullptr);
    }
}
}  // namespace


void Tests::line_pass(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_lines, renderer, window);
}
