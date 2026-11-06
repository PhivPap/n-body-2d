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

constexpr Command COMMANDS[] = {{"Esc", "Scenarios"}, {"Space", "Pause / run"}, {"G", "Grid"},
        {"S", "Selection highlight"}, {"D", "Selection centre of mass"},
        {"F / Shift + F", "Follow / trails' frame"},
        {"C / Shift + C", "Centre / frame the selection"}, {"Tab", "Flight"},
        {"P / R / T", "Projection / reset / top view"}, {"O / A", "Selection / named orbits"},
        {"L / M", "Labels / mass sizes"}, {"F1 – F6", "Panels"},
        {"Left / Right", "Timestep − / +"}, {"Up / Down", "Body size (Shift: depth cue)"},
        {"Ctrl + Left / Right", "Trails − / +"}, {"Scroll", "Zoom", true},
        {"Left-drag", "Turn", true}, {"Shift / middle-drag", "Pan", true},
        {"Right-click (drag)", "Select body (bodies)", true}};

// In flight, as many rows: W, A, S, D, Q and E fly, Shift speeds up and left-drag looks around
constexpr Command FLIGHT_COMMANDS[] = {{"Esc", "Scenarios"}, {"Space", "Pause / run"},
        {"Tab", "Leave flight"}, {"W / S", "Forward / back (Shift: faster)"},
        {"A / D / Q / E", "Left / right / down / up"}, {"G", "Grid"},
        {"F / Shift + F", "Follow / trails' frame"},
        {"C / Shift + C", "Centre / frame the selection"},
        {"P / R / T", "Projection / reset / top view"}, {"O", "Selection orbit"},
        {"L / M", "Labels / mass sizes"}, {"F1 – F6", "Panels"},
        {"Left / Right", "Timestep − / +"}, {"Up / Down", "Body size (Shift: depth cue)"},
        {"Ctrl + Left / Right", "Trails − / +"}, {"Scroll", "Zoom, and so speed", true},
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
