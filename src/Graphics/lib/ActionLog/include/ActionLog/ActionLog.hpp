#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>


// Short messages about what was done, which go by the frames' time
class ActionLog {
public:
    // A message, shown for ENTRY_DURATION
    struct Entry {
        std::string time;  // since the program started
        std::string text;
        double age_s;
    };
    static constexpr std::chrono::seconds ENTRY_DURATION{10};

    // The time that the messages logged from now on are stamped with, and that entries() are as old
    // as: seconds since the program started, every frame's before its events
    void set_time(double time_s);
    void log(std::string_view text);
    std::vector<Entry> entries() const;  // the live ones, oldest first

private:
    static constexpr uint8_t MAX_ENTRIES = 5;

    struct Action {
        double time_s;
        std::string text;
    };

    double time_s = 0.0;
    std::deque<Action> action_log;
};
