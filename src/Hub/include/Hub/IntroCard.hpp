#pragma once

#include <optional>

#include "Hub/Catalogue.hpp"
#include "SFML/System/Vector2.hpp"


namespace Hub {
// A scenario's name, description and tips, from its config's Scenario block, over the scenario
// when it starts. It fades out after a while, and a key or a click dismisses it at once.
class IntroCard {
public:
    // No card without a Scenario block
    explicit IntroCard(std::optional<ScenarioInfo> info);
    void dismiss();
    // Draws it while it shows, over a window of `window_size`, between Ui::Context::new_frame()
    // and render(). `time_s`: the frame's, which it shows from the first of
    void draw(sf::Vector2u window_size, double time_s);

private:
    std::optional<ScenarioInfo> info;
    std::optional<double> start_s;  // the first frame's
};
}  // namespace Hub
