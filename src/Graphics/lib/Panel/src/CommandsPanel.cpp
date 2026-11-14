#include "Panel/CommandsPanel.hpp"

#include <iterator>
#include <span>
#include <string_view>

#include "Constants/Constants.hpp"
#include "Ui/Ui.hpp"
#include "Ui/Widgets.hpp"


namespace {
struct Command {
    std::string_view input;  // keys, as Ui::keys() takes them, or what the mouse does
    std::string_view action;
    bool mouse = false;
};

constexpr Command COMMANDS[] = {{"Esc", "Scenarios"}, {"Space", "Pause / run"},
        {"Tab", "Flight (W A S D Q E R F)"}, {"C / Z", "Centre / frame the selection"},
        {"Y / T", "Follow / track the selection"}, {"K", "Trails in space / followed"},
        {"P / U / Backspace", "Projection / top / reset view"},
        {"G / Enter", "Grid / find a body"}, {"H / J", "Selection highlight / CoM"},
        {"O / N", "Selection / named orbits"}, {"L / M", "Labels / mass sizes"},
        {"F1 – F6", "Panels"},
        {"Left / Right", "Timestep − / +"}, {"Up / Down", "Body size (Ctrl: stretch)"},
        {"Ctrl + Left / Right", "Trails − / +"}, {"Scroll", "Zoom", true},
        {"Left-drag", "Turn", true}, {"Shift / middle-drag", "Pan", true},
        {"Right-click (drag)", "Select body (bodies)", true}};

// In flight, as many rows: the flight keys, Shift speeds up and left-drag looks around. The other
// keys do what they do out of flight; the rows that make room are the panels' and the trails'.
constexpr Command FLIGHT_COMMANDS[] = {{"Esc", "Scenarios"}, {"Space", "Pause / run"},
        {"Tab", "Leave flight"}, {"W / S / A / D", "Forward / back / left / right"},
        {"Q / E / R / F", "Down / up / roll (both: level)"},
        {"C / Z", "Centre / frame the selection"}, {"Y / T", "Follow / track the selection"},
        {"K", "Trails in space / followed"},
        {"P / U / Backspace", "Projection / top / reset view"},
        {"G / Enter", "Grid / find a body"}, {"H / J", "Selection highlight / CoM"},
        {"O / N", "Selection / named orbits"}, {"L / M", "Labels / mass sizes"},
        {"Left / Right", "Timestep − / +"},
        {"Up / Down", "Body size (Ctrl: stretch)"}, {"Scroll", "Speed (Shift: faster)", true},
        {"Left-drag", "Look around", true}, {"Middle-drag", "Pan", true},
        {"Right-click (drag)", "Select body (bodies)", true}};
static_assert(std::size(FLIGHT_COMMANDS) == std::size(COMMANDS));
}  // namespace


CommandsPanel::CommandsPanel(float width) : Panel("Commands", "F1", width) {}

void CommandsPanel::set_flight(bool flight) {
    this->flight = flight;
}

std::string_view CommandsPanel::subtitle() const {
    return flight ? "Flight" : "";
}

void CommandsPanel::draw_contents() {
    if (!ImGui::BeginTable("##commands", 2,
                ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoPadOuterX)) {
        return;
    }
    ImGui::TableSetupColumn("input", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("action", ImGuiTableColumnFlags_WidthStretch);
    for (const Command& command : flight ? std::span<const Command>(FLIGHT_COMMANDS)
                                         : std::span<const Command>(COMMANDS)) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (command.mouse) {
            Ui::text(command.input, Ui::fonts().mono_small, Constants::Ui::DIM_TEXT);
        }
        else {
            Ui::keys(command.input);
        }
        ImGui::TableNextColumn();
        Ui::text(command.action, Ui::fonts().text, Constants::Ui::TEXT);
    }
    ImGui::EndTable();
}
