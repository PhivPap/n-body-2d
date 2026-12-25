#pragma once

#include <string>
#include <vector>

#include "Options/Options.hpp"
#include "Panel.hpp"
#include "SFML/Graphics/Color.hpp"


// Values as the legend and the messages show them
namespace LegendFormat {
std::string white(double bodies_per_px);  // a white point: "6.79", "401", "1016"
std::string stretch(int steps);           // of STRETCH_FACTOR: "x4", "x1/4"
std::string speed(double m_s);            // with three digits: "230 km/s", "4.5 m/s"
}  // namespace LegendFormat

// How bodies are coloured: the legend's groups (keys 1-9), and the velocity and density modes'
// gradient
struct LegendDisplayedData {
    struct Row {
        std::string name;  // the group's, as UTF-8
        uint32_t count;    // bodies
        sf::Color swatch;  // its colour at full brightness
        bool hidden;
    };

    std::vector<Row> rows;
    std::vector<sf::Color> gradient;  // left to right, if the mode has one
    std::string scale;                // the gradient's, e.g. "0 – 230 km/s"
};

// These, with the colour mode, the exposure, the stretch, the light and bloom, of the view's
// `options`
class LegendPanel : public DataPanel<LegendDisplayedData> {
public:
    LegendPanel(float width, const Options& options);

private:
    const Options& options;

    std::string_view subtitle() const override;
    void draw_contents() override;
};
