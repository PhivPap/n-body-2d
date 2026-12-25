#pragma once

#include <vector>

#include "Panel.hpp"
#include "Ui/Layout.hpp"

class PanelManager {
public:
    using Position = Ui::Corner;

    PanelManager() = default;
    PanelManager(const PanelManager&) = delete;
    PanelManager& operator=(const PanelManager&) = delete;
    // Panels are stacked in their corners in the order they were registered. One is shown while
    // `*on`, if it has contents.
    void register_panel(Panel* panel, Position position, const bool* on);
    // Draws the shown panels that fit in the window this frame, placed by their sizes in the last
    // frame they were drawn, and measures the others out of sight
    void draw(sf::Vector2f window_size);

private:
    struct Entry {
        Panel* panel;
        Position position;
        const bool* on;

        bool shown() const {
            return *on && panel->has_contents();
        }
    };

    std::vector<Entry> panels;
    std::vector<Ui::PanelSlot> slots;
};
