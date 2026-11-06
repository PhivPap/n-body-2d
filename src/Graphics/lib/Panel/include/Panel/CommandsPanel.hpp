#pragma once

#include "Panel.hpp"


// The keys and what they do: in flight, the flight keys instead of those they take over
class CommandsPanel : public Panel {
public:
    CommandsPanel(float width);
    void set_flight(bool flight);

private:
    bool flight = false;

    void draw_contents() override;
    std::string_view subtitle() const override;
};
