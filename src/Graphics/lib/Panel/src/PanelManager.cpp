#include "Panel/PanelManager.hpp"


void PanelManager::register_panel(Panel* panel, Position position, const bool* on) {
    panels.push_back({panel, position, on});
}

void PanelManager::draw(sf::Vector2f window_size) {
    slots.clear();
    for (const Entry& entry : panels) {
        slots.push_back({entry.position, entry.panel->get_size(), entry.shown()});
    }
    const auto positions = Ui::place_panels(window_size, slots);
    for (size_t i = 0; i < panels.size(); i++) {
        Panel& panel = *panels[i].panel;
        if (positions[i] && panel.get_size() != sf::Vector2f()) {
            panel.draw(*positions[i]);
        }
        // Out of the window, only to be measured: a panel that doesn't fit may fit once its
        // contents shrink, and a new session's panels have no size yet
        else if (panels[i].shown()) {
            panel.draw(window_size);
        }
    }
}
