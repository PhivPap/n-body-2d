#include "Finder/BodyFinder.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "Constants/Constants.hpp"
#include "Finder/Match.hpp"
#include "Ui/Ui.hpp"
#include "Ui/Widgets.hpp"
#include "imgui.h"


void Finder::BodyFinder::open(std::vector<Item> items) {
    this->items = std::move(items);
    names.clear();
    for (const Item& item : this->items) {
        names.push_back(item.name);
    }
    open_ = true;
    focus = true;
    query[0] = '\0';
    selected = 0;
}

void Finder::BodyFinder::close() {
    open_ = false;
}

bool Finder::BodyFinder::is_open() const {
    return open_;
}

std::optional<uint32_t> Finder::BodyFinder::draw(sf::Vector2u window_size) {
    using namespace Constants::Ui;
    if (!open_) {
        return std::nullopt;
    }
    const std::vector<uint32_t> found = matches(names, query, FINDER_ROWS);
    selected = std::min(selected, found.empty() ? 0u : static_cast<uint32_t>(found.size()) - 1);
    // Up and Down move along the matches even while typing; Enter picks, but not the press that
    // opened the finder, which it sees in its first frame
    std::optional<uint32_t> picked;
    if (!focus) {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && selected + 1 < found.size()) {
            selected++;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && selected > 0) {
            selected--;
        }
        const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false)
                           || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        if (enter && !found.empty()) {
            picked = items[found[selected]].body;
        }
    }

    const sf::Vector2f window(window_size);
    ImGui::SetNextWindowPos({std::round(window.x / 2.f), std::round(FINDER_TOP * window.y)},
            ImGuiCond_Always, {0.5f, 0.f});
    ImGui::SetNextWindowSize(
            {std::round(std::min(FINDER_WIDTH_PX, HUB_SIZE_SHARE.x * window.x)), 0.f});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Ui::u32(HUB_BG));
    constexpr ImGuiWindowFlags FLAGS = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
                                       | ImGuiWindowFlags_NoSavedSettings
                                       | ImGuiWindowFlags_NoNavInputs;
    if (focus) {
        ImGui::SetNextWindowFocus();
    }
    if (ImGui::Begin("##finder", nullptr, FLAGS)) {
        if (focus) {
            ImGui::SetKeyboardFocusHere();
            focus = false;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputTextWithHint("##name", "Find a body by its name", query, sizeof(query))) {
            selected = 0;  // the best match of what is typed now
        }
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        ImFont* font = Ui::fonts().text;
        for (uint32_t row = 0; row < found.size(); row++) {
            const Item& item = items[found[row]];
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const float right = pos.x + ImGui::GetContentRegionAvail().x;
            ImGui::PushID(static_cast<int>(row));
            if (ImGui::Selectable("##row", row == selected)) {
                picked = item.body;
            }
            ImGui::PopID();
            const std::string name(item.name);
            const std::string detail(item.detail);
            const float detail_width =
                    font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.f, detail.c_str()).x;
            draw_list->AddText(font, font->FontSize, pos, Ui::draw_color(TEXT), name.c_str());
            draw_list->AddText(font, font->FontSize, {std::round(right - detail_width), pos.y},
                    Ui::draw_color(DIM_TEXT), detail.c_str());
        }
        if (found.empty()) {
            Ui::text("No body by that name", Ui::fonts().text, DIM_TEXT);
        }
        ImGui::Spacing();
        Ui::text("Enter: select it, then Z: go to it · Esc: close", Ui::fonts().text, DIM_TEXT);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    if (picked) {
        close();
    }
    return picked;
}
