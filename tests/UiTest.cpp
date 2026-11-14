#include <chrono>
#include <limits>
#include <optional>
#include <vector>

#include "Check.hpp"
#include "Finder/Match.hpp"
#include "Panel/ConfigPanel.hpp"
#include "Ui/Format.hpp"
#include "Ui/Layout.hpp"

using Ui::Corner;
using Position = std::optional<sf::Vector2f>;


namespace {
constexpr sf::Vector2f WINDOW{1600.f, 900.f};

void test_stacking() {
    const std::vector<Ui::PanelSlot> panels = {{Corner::TOP_LEFT, {340.f, 400.f}, true},
            {Corner::TOP_LEFT, {300.f, 200.f}, true}, {Corner::TOP_RIGHT, {370.f, 380.f}, true},
            {Corner::TOP_RIGHT, {430.f, 300.f}, true},
            {Corner::BOTTOM_RIGHT, {370.f, 120.f}, true},
            {Corner::BOTTOM_LEFT, {340.f, 250.f}, true}};
    const std::vector<Position> positions = Ui::place_panels(WINDOW, panels);
    CHECK(positions.size() == panels.size());
    CHECK(positions[0] == sf::Vector2f(10.f, 10.f));
    CHECK(positions[1] == sf::Vector2f(10.f, 420.f));                 // under the first
    CHECK(positions[2] == sf::Vector2f(1600.f - 370.f - 10.f, 10.f));  // right-aligned
    CHECK(positions[3] == sf::Vector2f(1600.f - 430.f - 10.f, 400.f));
    CHECK(positions[4] == sf::Vector2f(1600.f - 370.f - 10.f, 900.f - 120.f - 10.f));
    // Under the top-left stack, which ends at 620, by a margin: 900 - 250 - 10 = 640
    CHECK(positions[5] == sf::Vector2f(10.f, 640.f));
}

void test_bottom_stacks() {
    // Panels stacked from a bottom corner are 2 margins apart
    const std::vector<Ui::PanelSlot> panels = {{Corner::BOTTOM_LEFT, {200.f, 100.f}, true},
            {Corner::BOTTOM_LEFT, {200.f, 100.f}, true},
            {Corner::BOTTOM_RIGHT, {200.f, 50.f}, true}};
    const std::vector<Position> positions = Ui::place_panels(WINDOW, panels);
    CHECK(positions[0] == sf::Vector2f(10.f, 790.f));
    CHECK(positions[1] == sf::Vector2f(10.f, 670.f));
    CHECK(positions[2] == sf::Vector2f(1390.f, 840.f));
}

void test_not_fitting() {
    // The second panel would reach past the bottom-left one: skipped, and the third, smaller,
    // still fits under the first
    const std::vector<Ui::PanelSlot> panels = {{Corner::BOTTOM_LEFT, {340.f, 300.f}, true},
            {Corner::TOP_LEFT, {340.f, 500.f}, true}, {Corner::TOP_LEFT, {340.f, 600.f}, true},
            {Corner::TOP_LEFT, {340.f, 50.f}, true}};
    const std::vector<Position> positions = Ui::place_panels(WINDOW, panels);
    CHECK(positions[0] == sf::Vector2f(10.f, 590.f));
    CHECK(positions[1] == sf::Vector2f(10.f, 10.f));
    CHECK(!positions[2]);
    CHECK(positions[3] == sf::Vector2f(10.f, 520.f));
}

void test_hidden() {
    // A hidden panel takes no room and has no position
    const std::vector<Ui::PanelSlot> panels = {{Corner::TOP_LEFT, {340.f, 400.f}, false},
            {Corner::TOP_LEFT, {340.f, 200.f}, true}, {Corner::TOP_RIGHT, {370.f, 300.f}, false}};
    const std::vector<Position> positions = Ui::place_panels(WINDOW, panels);
    CHECK(!positions[0]);
    CHECK(positions[1] == sf::Vector2f(10.f, 10.f));
    CHECK(!positions[2]);
}

void test_small_window() {
    // Opposite stacks never overlap: in 640 px, the right panel doesn't fit beside the left one,
    // nor does anything wider than the window
    const sf::Vector2f window{640.f, 400.f};
    const std::vector<Ui::PanelSlot> panels = {{Corner::TOP_LEFT, {340.f, 300.f}, true},
            {Corner::TOP_RIGHT, {370.f, 100.f}, true},
            {Corner::BOTTOM_RIGHT, {270.f, 80.f}, true},
            {Corner::BOTTOM_LEFT, {340.f, 100.f}, true}, {Corner::TOP_RIGHT, {700.f, 50.f}, true}};
    const std::vector<Position> positions = Ui::place_panels(window, panels);
    CHECK(positions[0] == sf::Vector2f(10.f, 10.f));
    CHECK(!positions[1]);
    CHECK(positions[2] == sf::Vector2f(360.f, 310.f));  // beside the left stack, 10 px apart
    CHECK(!positions[3]);                                // the left stack reaches 310
    CHECK(!positions[4]);
}
}  // namespace


// The date of an epoch and a simulated time: calendar days, leap years, to the minute, rounded
// down, before the epoch, and none out of range
void test_date() {
    using namespace std::chrono;
    const sys_seconds j2000 = sys_days(2000y / January / 1) + 12h;
    const sys_seconds y1976 = sys_days(1976y / October / 23);
    CHECK(Ui::Format::date(j2000, 0.0) == "2000-01-01 12:00 TDB");
    CHECK(Ui::Format::date(y1976, 131'486'400 * 12.0) == "2026-10-23 00:00 TDB");
    CHECK(Ui::Format::date(y1976, 365 * 86'400.0) == "1977-10-23 00:00 TDB");
    CHECK(Ui::Format::date(sys_days(2000y / February / 28), 86'400.0) == "2000-02-29 00:00 TDB");
    CHECK(Ui::Format::date(sys_days(1900y / February / 28), 86'400.0) == "1900-03-01 00:00 TDB");
    CHECK(Ui::Format::date(j2000 + 30s, 29.9) == "2000-01-01 12:00 TDB");
    CHECK(Ui::Format::date(j2000 + 30s, 30.0) == "2000-01-01 12:01 TDB");
    CHECK(Ui::Format::date(y1976, -1.0) == "1976-10-22 23:59 TDB");
    CHECK(Ui::Format::date(j2000, std::numeric_limits<double>::quiet_NaN()) == "-");
    CHECK(Ui::Format::date(j2000, std::numeric_limits<double>::infinity()) == "-");
    CHECK(Ui::Format::date(j2000, 2'921'939 * 86'400.0) == "9999-12-31 12:00 TDB");
    CHECK(Ui::Format::date(j2000, 2'921'940 * 86'400.0) == "-");
    CHECK(Ui::Format::date(j2000, -2000.0 * 365.25 * 86'400.0) == "-");
    CHECK(Ui::Format::date(j2000, 1e13) == "-");
}

// The config panel's timestep warns from the scenario's largest on, if it has one
void test_timestep_warning() {
    ConfigDisplayedData data{};
    data.timestep_s = 91.92;
    CHECK(!data.timestep_limited());
    data.timestep_max_s = 91.92;
    CHECK(data.timestep_limited());
    data.timestep_s = 200.0;
    CHECK(data.timestep_limited());
    data.timestep_s = 91.92 / 1.1;
    CHECK(!data.timestep_limited());
}

// The finder's matches: the name itself, then those starting with it, those with a word that is
// it, those with a word starting with it, then those holding it; each kind in the names' order
void test_find() {
    const std::vector<std::string_view> names = {"Sun", "Jupiter", "Saturn", "Earth", "Moon",
            "Titan", "Titania", "Kepler-16b", "S2", "S29", "Mars", "Phobos", "Halley", "S2a"};
    const auto found = [&names](std::string_view query, size_t limit = 20) {
        std::vector<std::string_view> result;
        for (const uint32_t i : Finder::matches(names, query, limit)) {
            result.push_back(names[i]);
        }
        return result;
    };
    using Names = std::vector<std::string_view>;
    // Every name in order, as many as the limit
    CHECK(found("").size() == names.size());
    CHECK((found("", 3) == Names{"Sun", "Jupiter", "Saturn"}));
    CHECK((found("  ", 2) == Names{"Sun", "Jupiter"}));
    // The name before the names that start with it, in either case, spaces around left out
    CHECK((found("titan") == Names{"Titan", "Titania"}));
    CHECK((found(" TiTaN  ") == Names{"Titan", "Titania"}));
    CHECK((found("S2") == Names{"S2", "S29", "S2a"}));
    CHECK((found("s2", 2) == Names{"S2", "S29"}));
    // Words: runs of letters or of digits
    CHECK((found("16") == Names{"Kepler-16b"}));
    CHECK((found("16b") == Names{"Kepler-16b"}));
    CHECK((found("b") == Names{"Kepler-16b", "Phobos"}));  // a word, then inside a word
    CHECK((found("a") == Names{"S2a", "Saturn", "Earth", "Titan", "Titania", "Mars", "Halley"}));
    CHECK((found("an") == Names{"Titan", "Titania"}));
    CHECK((found("ar") == Names{"Earth", "Mars"}));
    CHECK((found("Kepler-") == Names{"Kepler-16b"}));
    // None
    CHECK(found("Pluto").empty());
    CHECK(found("Titanium").empty());
    CHECK(Finder::matches({}, "Moon", 5).empty());
}

int main() {
    test_find();
    test_timestep_warning();
    test_stacking();
    test_bottom_stacks();
    test_not_fitting();
    test_hidden();
    test_small_window();
    test_date();
    return Check::result();
}
