#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <vector>

#include "Render/Cue.hpp"
#include "Render/Lighting.hpp"
#include "RenderTest.hpp"


namespace {
// Sunlit: the Lambert phase function (1 full, 1/pi half, 0 new, against its integral over the
// disc), a body's reflected light (albedo (R / r)^2 Phi summed over the stars; orthographic eyes
// along the view), and the loop's codes against it to within a code, dark on the night side
void test_lighting() {
    using Vec = Projection::Vec;
    constexpr double PI = std::numbers::pi;
    CHECK_NEAR(Lighting::lambert_phase(1.0), 1.0, 1e-15);
    CHECK_NEAR(Lighting::lambert_phase(0.0), 1.0 / PI, 1e-15);
    CHECK_NEAR(Lighting::lambert_phase(-1.0), 0.0, 1e-15);
    // The phase function as the mean of 1.5 max(0, n.l) over the disc a sphere shows
    for (const double alpha : {0.3, 1.2, 2.5}) {
        const Vec l(std::sin(alpha), 0.0, -std::cos(alpha));  // the eye along -z
        double sum = 0.0;
        int count = 0;
        for (double x = -1.0; x <= 1.0; x += 0.002) {
            for (double y = -1.0; y <= 1.0; y += 0.002) {
                if (x * x + y * y < 1.0) {
                    const Vec n(x, y, -std::sqrt(1.0 - x * x - y * y));
                    sum += 1.5 * std::max(n.dot(l), 0.0);
                    count++;
                }
            }
        }
        CHECK_NEAR(sum / count, Lighting::lambert_phase(std::cos(alpha)), 2e-3);
    }
    // From the origin, down +z, a star of 1e9 m 1e11 m from a body: full phase with the star
    // behind the eye, half with it to the side, the two summed; orthographic, the view's axis
    const Projection persp = eye_view(Projection::Kind::PERSPECTIVE);
    const Projection ortho = eye_view(Projection::Kind::ORTHOGRAPHIC);
    const Vec body(0.0, 0.0, 1e12);
    const std::vector<Lighting::Star> behind{
            {.position = body - Vec(0.0, 0.0, 1e11), .radius_m = 1e9}};
    const std::vector<Lighting::Star> side{
            {.position = body + Vec(1e11, 0.0, 0.0), .radius_m = 1e9}};
    CHECK_NEAR(Lighting::reflected(body, behind, 0.5, persp) / (0.5 * 1e-4), 1.0, 1e-9);
    CHECK_NEAR(Lighting::reflected(body, side, 0.5, persp) / (0.5 * 1e-4 / PI), 1.0, 1e-9);
    const std::vector<Lighting::Star> both{behind[0], side[0]};
    CHECK_NEAR(Lighting::reflected(body, both, 0.5, persp) / (0.5 * 1e-4 * (1.0 + 1.0 / PI)), 1.0,
            1e-9);
    CHECK_NEAR(Lighting::reflected(Vec(5e11, 0.0, 1e12), side, 0.5, ortho)
                    / Lighting::reflected(Vec(5e11, 0.0, 1e12), side, 0.5, persp),
            1.0 / (PI * Lighting::lambert_phase(0.4472135955)), 1e-6);
    // The loop's codes, bodies across several chunks round two stars, against reflected(); the
    // night side dark
    std::mt19937 random(5);
    std::uniform_real_distribution<double> u(-2e11, 2e11);
    std::vector<sf::Vector3<double>> positions;
    for (int i = 0; i < 700; i++) {
        positions.emplace_back(u(random), u(random), 1e12 + u(random));
    }
    positions.push_back(body - Vec(0.0, 0.0, 2e11));  // between the eye and the star: new
    const std::vector<Lighting::Star> stars{{.position = body, .radius_m = 7e8},
            {.position = body + Vec(3e11, 1e11, 0.0), .radius_m = 3e8}};
    std::vector<uint8_t> codes(positions.size());
    for (const Projection& projection : {persp, ortho}) {
        Lighting::reflected_codes(positions.data(), static_cast<uint32_t>(positions.size()),
                std::vector<Lighting::Star>{stars[0]}, 0.3, projection, codes.data());
        CHECK(codes.back() == Cue::SIZE_DARK);
        Lighting::reflected_codes(positions.data(), static_cast<uint32_t>(positions.size()), stars,
                0.3, projection, codes.data());
        int worst = 0, off = 0;
        for (size_t i = 0; i + 1 < positions.size(); i++) {
            const double light = Lighting::reflected(positions[i], stars, 0.3, projection);
            const int expected = Cue::size_code(static_cast<float>(std::log2(light)));
            worst = std::max(worst, std::abs(codes[i] - expected));
            off += codes[i] != expected;
        }
        CHECK(worst <= 1 && off < 30);  // a code off where the light is within ~1% of a half step
    }
}
}  // namespace


void Tests::lighting() {
    RUN(test_lighting);
}
