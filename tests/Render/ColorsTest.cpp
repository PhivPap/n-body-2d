#include <array>
#include <cmath>

#include "Constants/Constants.hpp"
#include "Render/Colors.hpp"
#include "RenderTest.hpp"


namespace {
void test_srgb() {
    bool round_trips = true;  // every 8-bit value
    for (int c = 0; c < 256; c++) {
        round_trips &= std::lround(255.f * Colors::to_srgb(Colors::to_linear(c / 255.f))) == c;
    }
    CHECK(round_trips);
    CHECK(Colors::to_linear(0.f) == 0.f && Colors::to_srgb(0.f) == 0.f);
    CHECK_NEAR(Colors::to_linear(1.f), 1.0, 1e-6);
    CHECK_NEAR(Colors::to_srgb(1.f), 1.0, 1e-6);
    CHECK_NEAR(Colors::to_linear(0.5f), 0.214041, 1e-6);
    CHECK(Colors::to_srgb(-1.f) == 0.f && Colors::to_srgb(2.f) == Colors::to_srgb(1.f));
    const sf::Color color(12, 200, 255);
    CHECK(Colors::to_srgb(Colors::to_linear(color)) == color);
}

void test_unit_luminance() {
    const sf::Vector3f color(0.2f, 0.5f, 0.1f);
    const sf::Vector3f unit = Colors::unit_luminance(color);
    CHECK_NEAR(Colors::luminance(unit), 1.0, 1e-6);
    CHECK_NEAR(unit.x / unit.y, color.x / color.y, 1e-6);
    CHECK_NEAR(unit.z / unit.y, color.z / color.y, 1e-6);
    CHECK(Colors::unit_luminance({}) == sf::Vector3f());
    CHECK_NEAR(Colors::luminance(Colors::to_linear(sf::Color::White)), 1.0, 1e-6);
}

void test_display_hue() {
    const sf::Vector3f green = Colors::to_linear(sf::Color(0x19, 0x9e, 0x70));
    CHECK(Colors::display_hue(green) == sf::Color(0x2f, 0xff, 0xb7));  // brightened
    CHECK(Colors::display_hue(0.3f * green) == Colors::display_hue(green));
    const sf::Color blue(0x7f, 0xb2, 0xff);  // already at full brightness
    CHECK(Colors::display_hue(Colors::to_linear(blue)) == blue);
    CHECK(Colors::display_hue({}) == sf::Color::Black);
}

void test_ramps() {
    using Constants::Graphics::DENSITY_STOPS, Constants::Graphics::SPEED_STOPS;
    const auto speed = [](float t) { return Colors::to_srgb(Colors::ramp_linear(SPEED_STOPS, t)); };
    CHECK(speed(0.f) == SPEED_STOPS[0] && speed(1.f) == SPEED_STOPS[3]);
    CHECK(speed(1.f / 3.f) == SPEED_STOPS[1] && speed(2.f / 3.f) == SPEED_STOPS[2]);
    CHECK(Colors::ramp_display(DENSITY_STOPS, 0.f) == DENSITY_STOPS[0]);
    CHECK(Colors::ramp_display(DENSITY_STOPS, 0.5f) == DENSITY_STOPS[8]);
    CHECK(Colors::ramp_display(DENSITY_STOPS, 1.f) == DENSITY_STOPS[16]);
    // Midway, in linear RGB or in sRGB values
    const std::array<sf::Color, 2> black_white = {sf::Color::Black, sf::Color::White};
    CHECK(Colors::ramp_linear(black_white, 0.5f) == sf::Vector3f(0.5f, 0.5f, 0.5f));
    CHECK(Colors::ramp_display(black_white, 0.5f) == sf::Color(128, 128, 128));
    CHECK(speed(-1.f) == speed(0.f) && speed(2.f) == speed(1.f));  // clamped
    CHECK(Colors::ramp_display(DENSITY_STOPS, 5.f) == DENSITY_STOPS[16]);
}
}  // namespace


void Tests::colors() {
    RUN(test_srgb);
    RUN(test_unit_luminance);
    RUN(test_display_hue);
    RUN(test_ramps);
}
