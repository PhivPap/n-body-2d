#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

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
// without); every action has a key, and every option that is on or off, each step up and down and
// each row of the legend, exactly one; the keys with a Ctrl variant, and no other, do something
// else with Ctrl
void test_keys() {
    using Scan = sf::Keyboard::Scan;
    using Key = Flight::Key;
    const std::pair<sf::Keyboard::Scancode, Key> flight[] = {{Scan::W, Key::FORWARD},
            {Scan::S, Key::BACK}, {Scan::A, Key::LEFT}, {Scan::D, Key::RIGHT},
            {Scan::Q, Key::DOWN}, {Scan::E, Key::UP}, {Scan::R, Key::ROLL_LEFT},
            {Scan::F, Key::ROLL_RIGHT}, {Scan::LShift, Key::FAST}, {Scan::RShift, Key::FAST}};
    for (const auto& [code, key] : flight) {
        CHECK(Keys::flight_key(code) == key);
    }
    std::vector<Press> plain, variants;  // what the keys do, and with Ctrl those that do another
    int flight_keys = 0;
    for (int k = 0; k < static_cast<int>(sf::Keyboard::ScancodeCount); k++) {
        const auto code = static_cast<sf::Keyboard::Scancode>(k);
        const Press press = Keys::press(code, false), control = Keys::press(code, true);
        if (Keys::flight_key(code)) {
            flight_keys++;
            CHECK(press == Press() && control == Press());
        }
        // Ctrl changes a key's job or leaves it: it never gives a job to a key without one
        CHECK(press.action != Action::NONE || control == Press());
        if (press.action != Action::NONE) {
            plain.push_back(press);
        }
        if (control != press) {
            CHECK(control.value == press.value);
            variants.push_back(control);
        }
    }
    CHECK(flight_keys == 10);
    CHECK(Keys::press(Scan::Unknown, false) == Press());

    // Every job there is
    std::vector<Press> jobs, ctrl_jobs;
    for (const Toggle& toggle : TOGGLES) {
        jobs.push_back({.action = Action::TOGGLE, .option = toggle.on});
    }
    for (int a = 1; a < static_cast<int>(Action::COUNT); a++) {
        const auto action = static_cast<Action>(a);
        // The Ctrl variants: the trails', the stretch's and the legend's solo
        std::vector<Press>& with = action == Action::TRAILS_LENGTH || action == Action::STRETCH
                                                   || action == Action::SOLO_GROUP
                                           ? ctrl_jobs
                                           : jobs;
        switch (action) {
        case Action::TOGGLE:
            break;
        case Action::TIMESTEP:
        case Action::EXPOSURE:
        case Action::STRETCH:
        case Action::BODY_SIZE:
        case Action::TRAILS_LENGTH:
            with.push_back({action, 1});
            with.push_back({action, -1});
            break;
        case Action::TOGGLE_GROUP:
        case Action::SOLO_GROUP:
            for (int row = 0; row < 9; row++) {
                with.push_back({action, row});
            }
            break;
        default:
            with.push_back({action});
        }
    }
    CHECK(plain.size() == jobs.size() && variants.size() == ctrl_jobs.size());
    for (const Press& job : jobs) {
        CHECK(std::ranges::count(plain, job) == 1);
    }
    for (const Press& job : ctrl_jobs) {
        CHECK(std::ranges::count(variants, job) == 1);
    }
    // The legend's rows, from key 1
    CHECK(Keys::press(Scan::Num1, false) == (Press{Action::TOGGLE_GROUP, 0}));
    CHECK(Keys::press(Scan::Num9, true) == (Press{Action::SOLO_GROUP, 8}));
    // A few by name: what the commands panel says
    CHECK(Keys::press(Scan::Y, false).action == Action::FOLLOW);
    CHECK(Keys::press(Scan::T, false).action == Action::TRACK);
    CHECK(Keys::press(Scan::Z, false).action == Action::FRAME);
    CHECK(Keys::press(Scan::Backspace, false).action == Action::RESET_VIEW);
    CHECK(Keys::press(Scan::Tab, true).action == Action::FLIGHT);
    CHECK(Keys::press(Scan::Enter, false).action == Action::FIND);
    CHECK(Keys::press(Scan::G, true) == Keys::toggle(&Options::grid));
    CHECK(Keys::press(Scan::Right, true) == (Press{Action::TRAILS_LENGTH, 1}));
}

// The options that are on or off start as the config has them, or as declared
void test_options() {
    Config::Graphics cfg{};
    const Options off(cfg);
    for (const Toggle& toggle : TOGGLES) {
        CHECK(off.*toggle.on == (toggle.on == &Options::sunlit));
        CHECK(!toggle.name.empty());
        CHECK(std::ranges::count(TOGGLES, toggle.on, &Toggle::on) == 1);
        CHECK(std::ranges::count(TOGGLES, toggle.name, &Toggle::name) == 1);
        if (toggle.config) {
            CHECK(std::ranges::count(TOGGLES, toggle.config, &Toggle::config) == 1);
            cfg.*toggle.config = true;
            const Options on(cfg);
            CHECK(on.*toggle.on);
            cfg.*toggle.config = false;
        }
    }
}
}  // namespace

int main() {
    test_timestep();
    test_keys();
    test_options();
    return Check::result();
}
