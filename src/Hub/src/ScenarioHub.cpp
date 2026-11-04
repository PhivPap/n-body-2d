#define IMGUI_DEFINE_MATH_OPERATORS
#include "Hub/ScenarioHub.hpp"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <ranges>
#include <stdexcept>

#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Distance.hpp"
#include "Logger/Logger.hpp"
#include "Logger/Time.hpp"
#include "Ui/Format.hpp"
#include "Ui/Ui.hpp"
#include "Ui/Widgets.hpp"
#include "fmt/format.h"
#include "fmt/std.h"


namespace Hub {
namespace {
using SimType = Config::Simulation::SimType;

// The PC that the generator's speed estimates are for
constexpr std::string_view REFERENCE_PC = "Ryzen 9 9950X3D + RTX 5070 Ti";

std::string lower(std::string_view text) {
    std::string lowered(text);
    std::ranges::transform(lowered, lowered.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lowered;
}

// As Config matches algorithms: in any letter case
bool is_algorithm(std::string_view algorithm, SimType simtype) {
    return lower(algorithm) == lower(Config::Simulation::simtype_to_string(simtype));
}

// What the list calls the generator's groups
std::string group_title(const std::string& group) {
    if (group == "three-body") {
        return "Three-body";
    }
    if (group == "systems") {
        return "Systems";
    }
    if (group == "disks") {
        return "Disks & rings";
    }
    if (group == "galactic") {
        return "Galactic";
    }
    return group.empty() ? "Other configs" : group;
}

// A body count in at most four characters: "44", "1.5k", "250k", "1M"
std::string short_count(uint64_t n) {
    if (n < 1000) {
        return std::to_string(n);
    }
    return n < 999'500 ? fmt::format("{:.3g}k", static_cast<double>(n) / 1e3)
                       : fmt::format("{:.3g}M", static_cast<double>(n) / 1e6);
}

std::string file_size(uintmax_t bytes) {
    return Ui::Format::si(static_cast<double>(bytes)) + (bytes < 1000 ? " B" : "B");
}

// Why this build can't run the config, if it can't
std::optional<std::string> unsupported([[maybe_unused]] const Entry& entry) {
#ifndef NBODY_CUDA
    if (is_algorithm(entry.algorithm, SimType::BARNES_HUT_GPU)) {
        return "This build has no GPU algorithm (it was built without CUDA). To run the scenario "
               "on the CPU, set the config's algorithm to \"Barnes-Hut\" and its threads to the "
               "number of threads your CPU runs, as the README explains.";
    }
#endif
    return std::nullopt;
}

bool runnable(const Entry& entry) {
    return entry.status == Entry::Status::READY && !unsupported(entry);
}

void wrapped(std::string_view text, sf::Color color) {
    ImGui::PushTextWrapPos(0.f);
    Ui::text(text, Ui::fonts().text, color);
    ImGui::PopTextWrapPos();
}

// The config's realism options, with those chosen for its runs instead
Config::Simulation::Realism with_choice(Config::Simulation::Realism realism,
        const Config::RealismOverrides& choice) {
    realism.override_with(choice);  // the hub's choices are of the options that it knows
    return realism;
}

// `realism` with the option called `name` and those it refines on, every other off
Config::Simulation::Realism only(std::string_view name, Config::Simulation::Realism realism) {
    using Realism = Config::Simulation::Realism;
    for (const Realism::Option& option : Realism::OPTIONS) {
        realism.*option.on = false;
    }
    for (const Realism::Option* option = Realism::option(name); option;
            option = Realism::option(option->needs)) {
        realism.*option->on = true;
    }
    return realism;
}

// A turning arc, a line high, on a line of buttons
void spinner() {
    const float size = ImGui::GetTextLineHeight();
    const ImVec2 pos = ImGui::GetCursorScreenPos() + ImVec2(0.f, ImGui::GetStyle().FramePadding.y);
    const auto turn = static_cast<float>(ImGui::GetTime() * 6.0);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    draw_list->PathArcTo(pos + ImVec2(size, size) / 2.f, 0.35f * size, turn, turn + 4.5f, 24);
    draw_list->PathStroke(Ui::draw_color(Constants::Ui::ACCENT), ImDrawFlags_None, 2.f);
    ImGui::Dummy({size, size});
}
}  // namespace


fs::path repository_scenarios() {
    return fs::path(NBODY_SOURCE_DIR) / "scenarios";
}

ScenarioHub::ScenarioHub(fs::path folder)
        : folder(std::move(folder)),
          script(fs::path(NBODY_SOURCE_DIR) / "scripts" / "scenario-generator.py") {}

bool ScenarioHub::is_open() const {
    return open_;
}

void ScenarioHub::open(const std::optional<fs::path>& selection) {
    open_ = true;
    focus_search = true;
    scroll_to_selected = true;
    if (list_state == ListState::NOT_ASKED) {
        ask_generator();
    }
    entries = build_catalogue(folder, generator);
    if (selection) {
        selected = *selection;
        chosen = true;
    }
}

void ScenarioHub::close() {
    open_ = false;
}

Config::RealismOverrides ScenarioHub::realism(const fs::path& config) const {
    const auto choice = realism_choices.find(config);
    return choice != realism_choices.end() ? choice->second : Config::RealismOverrides{};
}

void ScenarioHub::choose_realism(const fs::path& config, Config::RealismOverrides realism) {
    realism_choices[config] = std::move(realism);
}

void ScenarioHub::set_load_error(const fs::path& config, std::optional<std::string> error) {
    if (error) {
        load_errors[config] = std::move(*error);
    }
    else {
        load_errors.erase(config);
    }
}

// Runs `python3 -u <generator> --list --json`, once
void ScenarioHub::ask_generator() {
    std::error_code ec;
    if (!fs::exists(script, ec)) {
        list_state = ListState::FAILED;
        list_notes = {fmt::format("The scenario generator isn't at {}", script)};
        return;
    }
    try {
        list_process.emplace(std::vector<std::string>{
                "python3", "-u", script.string(), "--list", "--json"});
        list_state = ListState::ASKING;
    }
    catch (const std::exception& e) {
        list_state = ListState::FAILED;
        list_notes = {"More scenarios need Python 3 with numpy and scipy: pip install numpy scipy",
                e.what()};
    }
}

void ScenarioHub::poll() {
    poll_generation();
    if (!list_process) {
        return;
    }
    for (std::string& line : list_process->poll()) {
        list_output.push_back(std::move(line));
    }
    if (list_process->finished()) {
        const int exit_code = list_process->exit_code().value_or(-1);
        list_process.reset();
        list_received(exit_code);
    }
}

// The generator's list is its output's last line: warnings may come before it
void ScenarioHub::list_received(int exit_code) {
    const auto reversed = list_output | std::views::reverse;
    const auto list = std::ranges::find_if(
            reversed, [](const std::string& line) { return line.starts_with('['); });
    try {
        if (exit_code != 0 || list == reversed.end()) {
            throw std::runtime_error(fmt::format("exit code {}", exit_code));
        }
        generator = parse_generator_list(*list);
        list_state = ListState::LISTED;
    }
    catch (const std::exception& e) {
        // Its last line says why, such as a missing module, unless it's the unreadable list
        const auto last = std::ranges::find_if(
                reversed, [](const std::string& line) { return !line.empty(); });
        list_state = ListState::FAILED;
        list_notes = {"More scenarios need Python 3 with numpy and scipy: pip install numpy scipy",
                last != reversed.end() && last != list ? *last : std::string(e.what())};
        Log::warning("The scenario generator didn't list its scenarios: {}", list_notes.back());
    }
    list_output.clear();
    entries = build_catalogue(folder, generator);
    if (!chosen) {
        selected.clear();  // the first of the full list
    }
}

bool ScenarioHub::generating() const {
    return generation && !generation->exit_code;
}

// Runs `python3 -u <generator> --out-dir <folder> <name>`. It writes the CSV, then the config: a
// cancelled run leaves no config, and the next one writes the CSV again.
void ScenarioHub::generate(const Entry& entry) {
    generation.emplace();
    generation->config = entry.config;
    generation->start = std::chrono::steady_clock::now();
    Log::info("Generating {} into {}", entry.name, folder);
    try {
        generation->process.emplace(std::vector<std::string>{"python3", "-u", script.string(),
                "--out-dir", folder.string(), entry.name});
    }
    catch (const std::exception& e) {
        generation->output.push_back(e.what());
        generation->exit_code = 127;  // as a shell says it found no command
    }
}

void ScenarioHub::poll_generation() {
    if (!generating() || !generation->process) {
        return;
    }
    Generation& g = *generation;
    for (std::string& line : g.process->poll()) {
        g.output.push_back(std::move(line));
        g.new_output = true;
    }
    if (!g.process->finished()) {
        return;
    }
    g.exit_code = g.process->exit_code();
    g.took = std::chrono::steady_clock::now() - g.start;
    g.process.reset();
    if (*g.exit_code != 0) {
        Log::warning("Generating {} {}: exit code {}", g.config.stem(),
                g.cancelled ? "was cancelled" : "failed", *g.exit_code);
        return;
    }
    // Ready to run
    Log::info("Generated {} [{:.1f} s]", g.config.stem(), g.took.count());
    entries = build_catalogue(folder, generator);
    selected = g.config;
    chosen = scroll_to_selected = true;
}

std::vector<size_t> ScenarioHub::shown_entries() const {
    const std::string query = lower(search);
    const auto matches = [&query](const Entry& entry) {
        return lower(entry.name).find(query) != std::string::npos
               || lower(entry.summary).find(query) != std::string::npos
               || (entry.info && lower(entry.info->description).find(query) != std::string::npos);
    };
    // Groups in the order they first come in
    std::vector<std::string> groups;
    for (const Entry& entry : entries) {
        if (std::ranges::find(groups, entry.group) == groups.end()) {
            groups.push_back(entry.group);
        }
    }
    std::vector<size_t> shown;
    for (const std::string& group : groups) {
        for (size_t i = 0; i < entries.size(); i++) {
            if (entries[i].group == group && matches(entries[i])) {
                shown.push_back(i);
            }
        }
    }
    return shown;
}

std::vector<std::string> ScenarioHub::notes() const {
    std::vector<std::string> notes;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        notes.push_back(fmt::format("There is no folder {}", folder));
    }
    if (list_state == ListState::ASKING) {
        notes.push_back("Looking for more scenarios…");
    }
    if (list_state == ListState::FAILED) {
        notes.insert(notes.end(), list_notes.begin(), list_notes.end());
    }
    return notes;
}

std::optional<fs::path> ScenarioHub::draw(sf::Vector2u window_size,
        const std::optional<fs::path>& running) {
    using namespace Constants::Ui;
    if (!open_) {
        return std::nullopt;
    }
    const sf::Vector2f window(window_size);
    const ImVec2 size(std::round(std::min(HUB_SIZE_PX.x, HUB_SIZE_SHARE.x * window.x)),
            std::round(std::min(HUB_SIZE_PX.y, HUB_SIZE_SHARE.y * window.y)));
    ImGui::SetNextWindowPos(
            {std::round((window.x - size.x) / 2.f), std::round((window.y - size.y) / 2.f)});
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Ui::u32(HUB_BG));
    // Closed by its button only while a scenario runs. Keys are handled here, not by navigation.
    constexpr ImGuiWindowFlags FLAGS = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove
                                       | ImGuiWindowFlags_NoResize
                                       | ImGuiWindowFlags_NoSavedSettings
                                       | ImGuiWindowFlags_NoNavInputs
                                       | ImGuiWindowFlags_NoScrollbar
                                       | ImGuiWindowFlags_NoScrollWithMouse;
    bool keep_open = true;
    const bool visible = ImGui::Begin("Scenarios", running ? &keep_open : nullptr, FLAGS);
    ImGui::PopStyleColor();
    std::optional<fs::path> picked;
    if (visible) {
        const std::vector<size_t> shown = shown_entries();
        // The selection is one of the entries shown, moved by Up and Down even while typing
        const auto is_selected = [this](size_t i) { return entries[i].config == selected; };
        auto current = std::ranges::find_if(shown, is_selected);
        if (current == shown.end() && !shown.empty()) {
            current = shown.begin();
            selected = entries[*current].config;
        }
        if (current != shown.end()) {
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && current + 1 != shown.end()) {
                selected = entries[*++current].config;
                chosen = scroll_to_selected = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && current != shown.begin()) {
                selected = entries[*--current].config;
                chosen = scroll_to_selected = true;
            }
            const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter)
                               || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
            const Entry& entry = entries[*current];
            if (enter && runnable(entry)) {
                picked = entry.config;
            }
            else if (enter && entry.status == Entry::Status::NOT_GENERATED && !generating()) {
                generate(entry);
            }
        }

        ImGui::BeginChild("##left", {HUB_LIST_WIDTH_PX, 0.f}, ImGuiChildFlags_None,
                ImGuiWindowFlags_NoNavInputs);
        if (focus_search) {
            ImGui::SetKeyboardFocusHere();
            focus_search = false;
        }
        // Selected whenever it's focused, so that typing replaces an earlier search
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##search", "Search", search, sizeof(search),
                ImGuiInputTextFlags_AutoSelectAll);
        if (const auto list_pick = draw_list(shown, running)) {
            picked = list_pick;
        }
        ImGui::EndChild();
        ImGui::SameLine(0.f, 2.f * WINDOW_PADDING.x);
        ImGui::BeginChild("##details", {0.f, 0.f}, ImGuiChildFlags_None,
                ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoScrollbar);
        if (current != shown.end()) {
            if (const auto details_pick = draw_details(entries[*current], running)) {
                picked = details_pick;
            }
        }
        else {
            wrapped(entries.empty() ? "No scenarios" : "No scenarios match the search",
                    DIM_TEXT);
        }
        ImGui::EndChild();
    }
    ImGui::End();
    if (!keep_open || picked) {
        close();
    }
    return picked;
}

// The entries shown, under their groups' titles, then the notes, at the bottom
std::optional<fs::path> ScenarioHub::draw_list(const std::vector<size_t>& shown,
        const std::optional<fs::path>& running) {
    using namespace Constants::Ui;
    const std::vector<std::string> note_lines = notes();
    const float width = ImGui::GetContentRegionAvail().x;
    float notes_height = 0.f;
    for (const std::string& note : note_lines) {
        notes_height += ImGui::CalcTextSize(note.c_str(), nullptr, false, width).y
                        + ImGui::GetStyle().ItemSpacing.y;
    }
    std::optional<fs::path> picked;
    ImGui::BeginChild("##list", {0.f, -notes_height}, ImGuiChildFlags_None,
            ImGuiWindowFlags_NoNavInputs);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    for (size_t k = 0; k < shown.size(); k++) {
        const Entry& entry = entries[shown[k]];
        if (k == 0 || entry.group != entries[shown[k - 1]].group) {
            if (k > 0) {
                ImGui::Spacing();
            }
            Ui::text(group_title(entry.group), Ui::fonts().text, DIM_TEXT);
        }
        // The name, and right-aligned how many bodies it has or why it can't run
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float right = pos.x + ImGui::GetContentRegionAvail().x;
        ImGui::PushID(static_cast<int>(shown[k]));
        const bool is_selected = entry.config == selected;
        if (ImGui::Selectable("##row", is_selected, ImGuiSelectableFlags_AllowDoubleClick)) {
            selected = entry.config;
            chosen = true;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && runnable(entry)) {
                picked = entry.config;
            }
        }
        ImGui::PopID();
        if (is_selected && scroll_to_selected) {
            ImGui::SetScrollHereY();
            scroll_to_selected = false;
        }
        std::string status;
        sf::Color status_color = DIM_TEXT;
        if (entry.config == running) {
            status = "running";
            status_color = ACCENT;
        }
        else if (entry.status == Entry::Status::NOT_GENERATED) {
            status = "not generated";
        }
        else if (entry.status == Entry::Status::BROKEN || load_errors.contains(entry.config)) {
            status = "broken";
        }
        else if (entry.info && entry.info->bodies) {
            status = short_count(*entry.info->bodies);
        }
        ImFont* font = Ui::fonts().text;
        const float status_width =
                font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.f, status.c_str()).x;
        draw_list->AddText(font, font->FontSize, pos, Ui::draw_color(TEXT), entry.name.c_str());
        draw_list->AddText(font, font->FontSize, {std::round(right - status_width), pos.y},
                Ui::draw_color(status_color), status.c_str());
    }
    ImGui::EndChild();
    for (const std::string& note : note_lines) {
        wrapped(note, DIM_TEXT);
    }
    return picked;
}

// What the entry is, scrolled if need be, above what can be done with it, which always shows
std::optional<fs::path> ScenarioHub::draw_details(const Entry& entry,
        const std::optional<fs::path>& running) {
    using namespace Constants::Ui;
    // As high as the part below it leaves, as tall as it was last drawn
    ImGui::BeginChild("##about", {0.f, -actions_height}, ImGuiChildFlags_None,
            ImGuiWindowFlags_NoNavInputs);
    draw_about(entry);
    ImGui::EndChild();

    const float actions_top = ImGui::GetCursorPosY();
    ImGui::Separator();
    ImGui::Spacing();
    const ScenarioInfo* info = entry.info ? &*entry.info : nullptr;
    const bool realism_offered = entry.status == Entry::Status::READY && info && entry.realism
                                 && !info->realism.empty();
    if (realism_offered) {
        draw_realism(entry);
        ImGui::Spacing();
    }
    if (info && info->expected_steps_per_s && info->simulated_s_per_s) {
        // The config's, at the realism options of the run
        const double speed = realism_offered
                                     ? realism_speed(info->realism,
                                               with_choice(*entry.realism, realism(entry.config)))
                                               / realism_speed(info->realism, *entry.realism)
                                     : 1.0;
        wrapped(fmt::format("About {} steps and {} simulated per second on the reference PC ({})",
                        Ui::Format::si(speed * *info->expected_steps_per_s),
                        Log::Time::from(speed * *info->simulated_s_per_s), REFERENCE_PC),
                DIM_TEXT);
        ImGui::Spacing();
    }

    std::optional<fs::path> picked;
    if (const auto error = load_errors.find(entry.config); error != load_errors.end()) {
        wrapped(fmt::format("{}: the terminal says why", error->second), ERROR_TEXT);
    }
    switch (entry.status) {
    case Entry::Status::READY: {
        const std::optional<std::string> why_not = unsupported(entry);
        ImGui::BeginDisabled(why_not.has_value());
        const char* action = entry.config == running ? "Restart" : "Run";
        if (ImGui::Button(action, {HUB_BUTTON_WIDTH_PX, 0.f})) {
            picked = entry.config;
        }
        ImGui::EndDisabled();
        if (why_not) {
            wrapped(*why_not, DIM_TEXT);
        }
        draw_generation(entry);
        break;
    }
    case Entry::Status::NOT_GENERATED:
        if (!generating() || generation->config != entry.config) {
            ImGui::BeginDisabled(generating());
            if (ImGui::Button("Generate", {HUB_BUTTON_WIDTH_PX, 0.f})) {
                generate(entry);
            }
            ImGui::EndDisabled();
            wrapped(generating() ? fmt::format("Generating {} first", generation->config.stem())
                                 : fmt::format("Writes {0}.json and {0}.csv into {1}", entry.name,
                                           folder),
                    DIM_TEXT);
        }
        draw_generation(entry);
        break;
    case Entry::Status::BROKEN:
        wrapped(entry.error, ERROR_TEXT);
        break;
    }
    actions_height = ImGui::GetCursorPosY() - actions_top;
    return picked;
}

void ScenarioHub::draw_about(const Entry& entry) {
    using namespace Constants::Ui;
    const ScenarioInfo* info = entry.info ? &*entry.info : nullptr;
    Ui::text(entry.name, Ui::fonts().heading, TEXT);
    if (!entry.summary.empty()) {
        wrapped(entry.summary, DIM_TEXT);
    }
    ImGui::Spacing();
    if (info && !info->description.empty()) {
        wrapped(info->description, TEXT);
        ImGui::Spacing();
    }
    if (info) {
        for (const std::string& tip : info->tips) {
            ImGui::Bullet();
            ImGui::SameLine();
            wrapped(tip, TEXT);
        }
        ImGui::Spacing();
    }

    if (entry.status != Entry::Status::NOT_GENERATED && Ui::begin_rows("##facts")) {
        if (info && info->bodies) {
            Ui::row("Bodies", Ui::Format::with_thousands(*info->bodies));
        }
        if (!entry.algorithm.empty()) {
            Ui::row("Algorithm", is_algorithm(entry.algorithm, SimType::ALL_PAIRS) || !entry.theta
                                         ? entry.algorithm
                                         : fmt::format("{}, theta {:g}", entry.algorithm,
                                                   *entry.theta));
        }
        if (entry.softening_length_m) {
            const double softening = *entry.softening_length_m;
            Ui::row("Softening",
                    softening > 0.0 ? Log::Distance::from(softening).to_string() : "none");
        }
        else if (entry.softening_factor) {
            Ui::row("Softening", fmt::format("{:g} of the mean distance", *entry.softening_factor));
        }
        if (entry.timestep_s) {
            std::string timestep = Log::Time::from(*entry.timestep_s).to_string();
            if (info && info->timestep_max_s) {
                timestep += fmt::format(", at most {}", Log::Time::from(*info->timestep_max_s));
                if (!info->timestep_limited_by.empty()) {
                    timestep += fmt::format(" ({})", info->timestep_limited_by);
                }
            }
            Ui::row("Timestep", timestep);
        }
        Ui::row("Config", entry.config.filename().string());
        if (entry.status == Entry::Status::READY) {
            Ui::row("Bodies file", fmt::format("{} ({})", entry.csv.filename().string(),
                                           file_size(entry.csv_bytes)));
        }
        Ui::end_rows();
    }
    // Never from here: configs may hold changes
    if (entry.status == Entry::Status::READY && !entry.group.empty()) {
        ImGui::Spacing();
        wrapped(fmt::format("To generate it again, losing any changes to its config, run in a "
                            "terminal: python3 {} --out-dir {} {}",
                        script, folder, entry.name),
                DIM_TEXT);
    }
}

// A row per option, with its cost at the chosen interval and its effect, then a row per interval,
// with the chosen options' cost there and its effect; Ctrl and a row's number sets it too
void ScenarioHub::draw_realism(const Entry& entry) {
    using namespace Constants::Ui;
    using Realism = Config::Simulation::Realism;
    const ScenarioInfo& info = *entry.info;
    const Realism& own = *entry.realism;
    Config::RealismOverrides choice = realism(entry.config);
    const Realism chosen = with_choice(own, choice);
    // The intervals offered, and the config's
    std::vector<IntervalOffer> intervals = info.intervals;
    if (!intervals.empty() && std::ranges::find(intervals, own.extra_force_interval,
                                      &IntervalOffer::interval) == intervals.end()) {
        intervals.insert(std::ranges::upper_bound(intervals, own.extra_force_interval, {},
                                 &IntervalOffer::interval),
                {.interval = own.extra_force_interval});
    }
    const bool any_force = std::ranges::any_of(Realism::OPTIONS,
            [&chosen](const Realism::Option& option) {
                return option.extra_force && chosen.acts(option);
            });
    const size_t rows = info.realism.size() + intervals.size();

    Ui::text("Realism", Ui::fonts().text, DIM_TEXT);
    Ui::hint_right(rows > 1 ? fmt::format("Ctrl + 1–{}", std::min<size_t>(rows, 9))
                            : std::string("Ctrl + 1"));
    if (!ImGui::BeginTable("##realism", 4,
                ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoPadOuterX)) {
        return;
    }
    ImGui::TableSetupColumn("key", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("setting", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("cost", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("effect", ImGuiTableColumnFlags_WidthStretch);
    bool changed = false;
    size_t row = 0;
    // Text in a row of checkboxes or radio buttons, on their labels' line
    const auto frame_line = []() {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetStyle().FramePadding.y);
    };
    // The next row's key (Ctrl + 1 to 9), and whether it was pressed
    const auto key_cell = [&row, &frame_line]() {
        const size_t index = row++;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (index < 9) {
            frame_line();
            Ui::keycap(std::to_string(index + 1));
        }
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(index));
        return index < 9 && ImGui::IsKeyChordPressed(
                                    ImGuiMod_Ctrl | static_cast<ImGuiKey>(ImGuiKey_1 + index));
    };
    const auto cost_and_effect = [&frame_line](double speed, const std::string& effect) {
        ImGui::PopID();
        ImGui::TableNextColumn();
        frame_line();
        Ui::text(fmt::format("×{:.2f}", speed), Ui::fonts().mono, TEXT);
        ImGui::TableNextColumn();
        frame_line();
        if (!effect.empty()) {
            wrapped(effect, DIM_TEXT);
        }
    };
    // An option's label, as offered
    const auto label_of = [&info](std::string_view name) {
        const auto offer = std::ranges::find(info.realism, name, &RealismOffer::option);
        return offer != info.realism.end() ? offer->label : std::string(name);
    };
    std::vector<std::string> labels;  // of the extra forces that the interval needs
    for (const RealismOffer& offer : info.realism) {
        const Realism::Option& option = *Realism::option(offer.option);
        // An option that refines another acts only with it
        const bool available =
                option.needs.empty() || chosen.acts(*Realism::option(option.needs));
        bool on = chosen.*option.on != (key_cell() && available);  // toggled by its key
        ImGui::BeginDisabled(!available);
        ImGui::Checkbox(offer.label.c_str(), &on);
        ImGui::EndDisabled();
        if (on != chosen.*option.on) {
            choice.options[offer.option] = on;
            changed = true;
        }
        cost_and_effect(realism_speed(info.realism, only(offer.option, chosen)),
                available ? offer.effect : fmt::format("Needs {} on", label_of(option.needs)));
        if (on != own.*option.on && !offer.caveat.empty()) {
            wrapped(offer.caveat, ERROR_TEXT);
        }
        if (option.extra_force && option.needs.empty()) {
            labels.push_back(offer.label);
        }
    }
    if (!intervals.empty()) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(1);
        Ui::text("Extra forces every", Ui::fonts().text, DIM_TEXT);
        if (!any_force) {  // which no interval changes
            ImGui::TableSetColumnIndex(3);
            std::string needs;
            for (size_t i = 0; i < labels.size(); i++) {
                needs += fmt::format("{}{}", i == 0 ? "" : i + 1 < labels.size() ? ", " : " or ",
                        labels[i]);
            }
            wrapped(fmt::format("Needs {} on", needs), DIM_TEXT);
        }
        ImGui::BeginDisabled(!any_force);
        for (const IntervalOffer& offer : intervals) {
            const bool key = key_cell() && any_force;
            const std::string label =
                    offer.interval == 1 ? "step" : fmt::format("{} steps", offer.interval);
            if (ImGui::RadioButton(label.c_str(), chosen.extra_force_interval == offer.interval)
                    || key) {
                choice.extra_force_interval = offer.interval;
                changed = true;
            }
            Realism at = chosen;
            at.extra_force_interval = offer.interval;
            cost_and_effect(realism_speed(info.realism, at), offer.effect);
        }
        ImGui::EndDisabled();
    }
    ImGui::EndTable();
    if (changed) {
        choose_realism(entry.config, std::move(choice));
    }
}

void ScenarioHub::draw_generation(const Entry& entry) {
    using namespace Constants::Ui;
    if (!generation || generation->config != entry.config) {
        return;
    }
    Generation& g = *generation;
    if (generating()) {
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - g.start;
        ImGui::AlignTextToFramePadding();  // with the Cancel button
        spinner();
        ImGui::SameLine();
        Ui::text(fmt::format("Generating… {:.0f} s", elapsed.count()), Ui::fonts().text, TEXT);
        ImGui::SameLine();
        if (ImGui::Button("Cancel") && g.process) {
            g.cancelled = true;
            g.process->terminate();  // the next poll() finds it ended
        }
    }
    else if (g.exit_code == 0) {
        wrapped(fmt::format("Generated in {:.1f} s", g.took.count()), DIM_TEXT);
    }
    else {
        wrapped(g.cancelled ? std::string("Cancelled")
                            : fmt::format("The generator failed (exit code {})", *g.exit_code),
                ERROR_TEXT);
    }
    // Its output, in a box that keeps its last lines in view, item spacing apart
    ImFont* font = Ui::fonts().mono_small;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float height = HUB_OUTPUT_LINES * (font->FontSize + style.ItemSpacing.y)
                         - style.ItemSpacing.y + 2.f * style.WindowPadding.y;
    ImGui::BeginChild("##output", {0.f, height}, ImGuiChildFlags_Borders,
            ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PushFont(font);
    for (const std::string& line : g.output) {
        ImGui::TextUnformatted(line.c_str());
    }
    ImGui::PopFont();
    if (g.new_output) {
        ImGui::SetScrollHereY(1.f);
        g.new_output = false;
    }
    ImGui::EndChild();
}
}  // namespace Hub
