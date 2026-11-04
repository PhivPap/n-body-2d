#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Hub/Catalogue.hpp"
#include "Hub/Subprocess.hpp"
#include "SFML/System/Vector2.hpp"


namespace Hub {
// The repository's scenarios/ folder, the hub's without a config or --scenarios
fs::path repository_scenarios();

// The scenario hub: a Dear ImGui window, over the running scenario or alone, that lists the
// scenarios of a folder and those the generator makes, shows what they are, runs them, and has the
// generator make the missing ones. It asks the generator for its scenarios in the background, the
// first time it opens.
class ScenarioHub {
public:
    explicit ScenarioHub(fs::path folder);
    bool is_open() const;
    // Reads the folder again, and selects `selection`, if any: the running scenario's config
    void open(const std::optional<fs::path>& selection);
    void close();
    // That a config failed to load, with why, or loaded (nullopt)
    void set_load_error(const fs::path& config, std::optional<std::string> error);
    // The realism options that runs of `config` take instead of its own: those chosen in the hub
    // or by choose_realism(), for the session
    Config::RealismOverrides realism(const fs::path& config) const;
    void choose_realism(const fs::path& config, Config::RealismOverrides realism);
    // Reads what the generator wrote: every frame, open or not
    void poll();
    // Draws it if it is open, between Ui::Context::new_frame() and render(), over a window of
    // `window_size`: returns the config to run once one is picked. Keys and the mouse are its
    // while it is open, and it can only be closed while a scenario runs.
    std::optional<fs::path> draw(sf::Vector2u window_size,
            const std::optional<fs::path>& running);

private:
    enum class ListState { NOT_ASKED, ASKING, LISTED, FAILED };

    // The generator making a missing scenario, one at a time, and how that went
    struct Generation {
        fs::path config;  // the one it makes
        std::optional<Subprocess> process;
        std::vector<std::string> output;
        std::chrono::steady_clock::time_point start;
        std::chrono::duration<double> took{};
        std::optional<int> exit_code;  // once it ended
        bool cancelled = false;
        bool new_output = false;  // which the output box scrolls to
    };

    const fs::path folder;
    const fs::path script;  // the generator
    bool open_ = false;
    std::vector<GeneratorEntry> generator;
    ListState list_state = ListState::NOT_ASKED;
    std::optional<Subprocess> list_process;
    std::vector<std::string> list_output;
    std::vector<std::string> list_notes;  // why the generator didn't list its scenarios
    std::vector<Entry> entries;
    std::map<fs::path, std::string> load_errors;
    std::map<fs::path, Config::RealismOverrides> realism_choices;
    fs::path selected;      // a config
    bool chosen = false;    // whether the selection is the user's or the running scenario's
    char search[128] = {};
    bool focus_search = false;
    bool scroll_to_selected = false;
    float actions_height = 0.f;  // of the details' part below what the entry is, last drawn
    std::optional<Generation> generation;  // the last one

    void ask_generator();
    void list_received(int exit_code);
    bool generating() const;
    void generate(const Entry& entry);
    void poll_generation();
    // How the entry's generation goes or went, if it is the last one
    void draw_generation(const Entry& entry);
    // The entries that match the search, grouped as listed
    std::vector<size_t> shown_entries() const;
    std::optional<fs::path> draw_list(const std::vector<size_t>& shown,
            const std::optional<fs::path>& running);
    std::optional<fs::path> draw_details(const Entry& entry,
            const std::optional<fs::path>& running);
    // What the entry is: what draw_details() shows above what can be done with it
    void draw_about(const Entry& entry);
    // The entry's realism options and its extra forces' intervals, with their costs and effects,
    // which the user sets here for its runs
    void draw_realism(const Entry& entry);
    std::vector<std::string> notes() const;
};
}  // namespace Hub
