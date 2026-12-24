#include "ActionLog/ActionLog.hpp"

#include "StopWatch/StopWatch.hpp"


void ActionLog::set_time(double time_s) {
    this->time_s = time_s;
}

void ActionLog::log(std::string_view text) {
    action_log.push_back({time_s, std::string(text)});
    if (action_log.size() > MAX_ENTRIES) {
        action_log.pop_front();
    }
}

std::vector<ActionLog::Entry> ActionLog::entries() const {
    using Seconds = std::chrono::duration<double>;
    std::vector<Entry> entries;
    for (const Action& action : action_log) {
        const double age_s = time_s - action.time_s;
        if (Seconds(age_s) < ENTRY_DURATION) {
            entries.push_back({StopWatch::to_string(Seconds(action.time_s)), action.text, age_s});
        }
    }
    return entries;
}
