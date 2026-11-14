#include <algorithm>
#include <array>
#include <optional>

#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Controller/Keys.hpp"
#include "Controller/Timestep.hpp"

using namespace Constants::Simulation;


namespace {
// The keys' timestep: a factor a press within the range, and up to a scenario's largest
void test_timestep() {
    // Without a scenario's limit: the factor, and the range's ends
    CHECK(Timestep::longer(10.0, std::nullopt) == 10.0 * TIMESTEP_CHANGE_FACTOR);
    CHECK(Timestep::shorter(10.0) == 10.0 / TIMESTEP_CHANGE_FACTOR);
    CHECK(Timestep::longer(TIMESTEP_RANGE.second / 1.01, std::nullopt) == TIMESTEP_RANGE.second);
    CHECK(Timestep::longer(TIMESTEP_RANGE.second, std::nullopt) == TIMESTEP_RANGE.second);
    CHECK(Timestep::shorter(TIMESTEP_RANGE.first * 1.01) == TIMESTEP_RANGE.first);
    CHECK(Timestep::shorter(TIMESTEP_RANGE.first) == TIMESTEP_RANGE.first);

    // A scenario's largest timestep stops it: reached exactly, then kept
    const std::optional<double> max_s = 91.92;
    CHECK(Timestep::longer(10.0, max_s) == 10.0 * TIMESTEP_CHANGE_FACTOR);
    CHECK(Timestep::longer(90.0, max_s) == 91.92);
    CHECK(Timestep::longer(91.92, max_s) == 91.92);
    double timestep = 9.51;
    int presses = 0;
    while (Timestep::longer(timestep, max_s) != timestep) {
        const double longer = Timestep::longer(timestep, max_s);
        CHECK(longer > timestep && longer <= *max_s);
        timestep = longer;
        presses++;
    }
    CHECK(timestep == *max_s && presses == 24);  // 9.51 * 1.1^23 = 85.2
    // Back down and up again, to the same limit
    timestep = Timestep::shorter(Timestep::shorter(timestep));
    CHECK_NEAR(timestep, 91.92 / TIMESTEP_CHANGE_FACTOR / TIMESTEP_CHANGE_FACTOR, 1e-12);
    timestep = Timestep::longer(Timestep::longer(Timestep::longer(timestep, max_s), max_s), max_s);
    CHECK(timestep == *max_s);

    // A timestep already beyond the scenario's stays, and can come back down
    CHECK(Timestep::longer(200.0, max_s) == 200.0);
    CHECK(Timestep::shorter(200.0) == 200.0 / TIMESTEP_CHANGE_FACTOR);
    // A scenario's limit beyond the range doesn't extend it
    CHECK(Timestep::longer(TIMESTEP_RANGE.second, 2.0 * TIMESTEP_RANGE.second)
            == TIMESTEP_RANGE.second);
}

// The keys: flight's are its own (W, S, A, D, Q, E, R, F and Shift do nothing else, with Ctrl or
// without); every action has a key, and but for the legend's rows exactly one; the keys with a
// Ctrl variant, and no other, do something else with Ctrl
void test_keys() {
    using Keys::Action;
    using Scan = sf::Keyboard::Scan;
    using Key = Flight::Key;
    constexpr size_t ACTIONS = static_cast<size_t>(Action::COUNT);
    const std::pair<sf::Keyboard::Scancode, Key> flight[] = {{Scan::W, Key::FORWARD},
            {Scan::S, Key::BACK}, {Scan::A, Key::LEFT}, {Scan::D, Key::RIGHT},
            {Scan::Q, Key::DOWN}, {Scan::E, Key::UP}, {Scan::R, Key::ROLL_LEFT},
            {Scan::F, Key::ROLL_RIGHT}, {Scan::LShift, Key::FAST}, {Scan::RShift, Key::FAST}};
    for (const auto& [code, key] : flight) {
        CHECK(Keys::flight_key(code) == key);
    }
    std::array<int, ACTIONS> plain{}, with_control{};
    int flight_keys = 0, variants = 0;
    for (int k = 0; k < static_cast<int>(sf::Keyboard::ScancodeCount); k++) {
        const auto code = static_cast<sf::Keyboard::Scancode>(k);
        const Keys::Press press = Keys::press(code, false), control = Keys::press(code, true);
        plain[static_cast<size_t>(press.action)]++;
        with_control[static_cast<size_t>(control.action)]++;
        if (Keys::flight_key(code)) {
            flight_keys++;
            CHECK(press.action == Action::NONE && control.action == Action::NONE);
        }
        // Ctrl changes a key's job or leaves it: it never gives a job to a key without one
        CHECK(press.action != Action::NONE || control.action == Action::NONE);
        variants += control.action != press.action;
        CHECK(press.row == control.row && (press.row == 0 || press.action == Action::TOGGLE_GROUP));
    }
    CHECK(flight_keys == 10);
    CHECK(Keys::press(Scan::Unknown, false).action == Action::NONE);
    // The Ctrl variants: the trails', the stretch's and the legend's solo
    const Action ctrl_only[] = {Action::TRAILS_SHORTER, Action::TRAILS_LONGER, Action::STRETCH_UP,
            Action::STRETCH_DOWN, Action::SOLO_GROUP};
    CHECK(variants == 4 + 9);
    for (size_t a = 1; a < ACTIONS; a++) {
        const auto action = static_cast<Action>(a);
        const bool ctrl = std::find(std::begin(ctrl_only), std::end(ctrl_only), action)
                          != std::end(ctrl_only);
        const int rows = action == Action::TOGGLE_GROUP || action == Action::SOLO_GROUP ? 9 : 1;
        CHECK(plain[a] == (ctrl ? 0 : rows));
        // With Ctrl held, the keys without a variant still do their job
        const bool replaced = action == Action::TIMESTEP_DOWN || action == Action::TIMESTEP_UP
                              || action == Action::BODY_SIZE_UP || action == Action::BODY_SIZE_DOWN
                              || action == Action::TOGGLE_GROUP;
        CHECK(with_control[a] == (replaced ? 0 : rows));
    }
    // The legend's rows, from key 1
    CHECK(Keys::press(Scan::Num1, false).row == 0 && Keys::press(Scan::Num9, true).row == 8);
    CHECK(Keys::press(Scan::Num9, true).action == Action::SOLO_GROUP);
    // A few by name: what the commands panel says
    CHECK(Keys::press(Scan::Y, false).action == Action::FOLLOW);
    CHECK(Keys::press(Scan::T, false).action == Action::TRACK);
    CHECK(Keys::press(Scan::Z, false).action == Action::FRAME);
    CHECK(Keys::press(Scan::Backspace, false).action == Action::RESET_VIEW);
    CHECK(Keys::press(Scan::Tab, true).action == Action::FLIGHT);
    CHECK(Keys::press(Scan::Enter, false).action == Action::FIND);
}
}  // namespace

int main() {
    test_timestep();
    test_keys();
    return Check::result();
}
