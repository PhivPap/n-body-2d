#include "Panel/LegendPanel.hpp"

#include <cmath>

#include "Constants/Constants.hpp"
#include "Ui/Format.hpp"
#include "Ui/Ui.hpp"
#include "Ui/Widgets.hpp"
#include "fmt/format.h"


namespace {
constexpr size_t NAME_MAX_CHARS = 14;
constexpr float SWATCH_WIDTH_PX = 14.f;
constexpr float GRADIENT_WIDTH_PX = 120.f;

// `name`, cut to NAME_MAX_CHARS characters with "…" if it is longer
std::string short_name(std::string_view name) {
    size_t chars = 0;
    size_t cut = name.size();  // where the "…" goes
    for (size_t i = 0; i < name.size(); i++) {
        if ((static_cast<uint8_t>(name[i]) & 0xC0) != 0x80) {  // a character's first byte
            if (chars == NAME_MAX_CHARS - 1) {
                cut = i;
            }
            if (++chars > NAME_MAX_CHARS) {
                return std::string(name.substr(0, cut)) + "…";
            }
        }
    }
    return std::string(name);
}

// A number with three significant digits, without an exponent from 1000 on: "4.5", "401", "1016"
std::string three_digits(double x) {
    return x < 999.5 ? fmt::format("{:.3g}", x) : fmt::format("{:.0f}", x);  // not "1e+03"
}

// Filled, or hollow while hidden
void swatch(sf::Color color, bool hidden) {
    const auto [min, max] = Ui::capitals_box(SWATCH_WIDTH_PX);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    if (hidden) {
        draw_list->AddRect(min, max, Ui::draw_color(color));
    }
    else {
        draw_list->AddRectFilled(min, max, Ui::draw_color(color));
    }
}

void gradient_bar(const std::vector<sf::Color>& gradient) {
    const auto [min, max] = Ui::capitals_box(GRADIENT_WIDTH_PX);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const float step = GRADIENT_WIDTH_PX / static_cast<float>(gradient.size() - 1);
    for (size_t k = 0; k + 1 < gradient.size(); k++) {
        const ImU32 left = Ui::draw_color(gradient[k]);
        const ImU32 right = Ui::draw_color(gradient[k + 1]);
        draw_list->AddRectFilledMultiColor({min.x + step * static_cast<float>(k), min.y},
                {min.x + step * static_cast<float>(k + 1), max.y}, left, right, right, left);
    }
}
}  // namespace


std::string LegendFormat::white(double bodies_per_px) {
    return three_digits(bodies_per_px);
}

std::string LegendFormat::stretch(int steps) {
    const auto factor = static_cast<int>(
            std::lround(std::pow(Constants::Graphics::STRETCH_FACTOR, std::abs(steps))));
    return steps >= 0 ? fmt::format("x{}", factor) : fmt::format("x1/{}", factor);
}

std::string LegendFormat::speed(double m_s) {
    const bool km = m_s >= 999.5;
    return three_digits(km ? m_s / 1000.0 : m_s) + (km ? " km/s" : " m/s");
}

LegendPanel::LegendPanel(float width, const Options& options)
        : DataPanel("Colours", "V", width), options(options) {}

std::string_view LegendPanel::subtitle() const {
    return Config::Graphics::color_mode_to_string(options.color_mode);
}

void LegendPanel::draw_contents() {
    using namespace Constants::Ui;
    const LegendDisplayedData& d = displayed_data;
    if (!d.rows.empty()
            && ImGui::BeginTable("##groups", 5,
                    ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoPadOuterX)) {
        // The counts right-aligned in the column that takes the rest of the width: a column that
        // fits its contents would keep the width they were aligned to
        ImGui::TableSetupColumn("swatch", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("key", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("count", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("hidden", ImGuiTableColumnFlags_WidthFixed);
        for (size_t k = 0; k < d.rows.size(); k++) {
            const LegendDisplayedData::Row& row = d.rows[k];
            const sf::Color color = row.hidden ? DIM_TEXT : TEXT;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            swatch(row.swatch, row.hidden);
            ImGui::TableNextColumn();
            Ui::keycap(std::to_string(k + 1));
            ImGui::TableNextColumn();
            Ui::text(short_name(row.name), Ui::fonts().text, color);
            ImGui::TableNextColumn();
            Ui::text_right(Ui::Format::with_thousands(row.count), Ui::fonts().mono, color);
            ImGui::TableNextColumn();
            if (row.hidden) {
                Ui::text("hidden", Ui::fonts().text, DIM_TEXT);
            }
        }
        ImGui::EndTable();
    }
    if (d.gradient.size() >= 2) {
        gradient_bar(d.gradient);
        ImGui::SameLine();
        Ui::text(d.scale, Ui::fonts().mono, TEXT);
    }
    if (Ui::begin_rows("##settings")) {
        const double ev = options.exposure_ev;
        Ui::row("Exposure", options.locked_white
                                    ? fmt::format("Locked at {}/px {:+.1f} EV",
                                              LegendFormat::white(*options.locked_white), ev)
                                    : fmt::format("Auto {:+.1f} EV", ev));
        Ui::hint_right("X [ ]");
        // One row: one more and galaxy-collision's legend, with a gradient, doesn't fit under the
        // stats at 1600x900
        Ui::row("Stretch / light",
                fmt::format("{} / {}", LegendFormat::stretch(options.stretch_steps),
                        options.sunlit ? "Sunlit" : "Camera"));
        Ui::hint_right("Ctrl Up/Down · I");
        Ui::flag_row("Bloom", options.bloom);
        Ui::hint_right("B");
        Ui::end_rows();
    }
    if (!d.rows.empty()) {
        Ui::text("1–9 toggle · Ctrl solo · 0 all", Ui::fonts().text, DIM_TEXT);
    }
}
