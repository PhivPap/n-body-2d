#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "SFML/System/Vector2.hpp"


namespace Finder {
// A body to find: its index and its name, and dim beside it what it orbits, if anything
struct Item {
    uint32_t body;
    std::string_view name;
    std::string_view detail;
};

// A search box over the window that finds a body by its name: typing narrows the items down to
// the FINDER_ROWS best matches (matches()), Up and Down move along them, and Enter or a click
// picks one, which closes it. The caller keeps the app's keys from it while it is open, and closes
// it on Esc.
class BodyFinder {
public:
    // Opened with an empty search over `items`, in the order their matches are listed in
    void open(std::vector<Item> items);
    void close();
    bool is_open() const;
    // Draws it while it is open, over the window of `window_size`; the body picked, if one was
    std::optional<uint32_t> draw(sf::Vector2u window_size);

private:
    bool open_ = false;
    // The search box takes the keys at the next draw, which leaves the key that opened it alone
    bool focus = false;
    std::vector<Item> items;
    std::vector<std::string_view> names;
    char query[64] = {};
    uint32_t selected = 0;  // the selected match's row
};
}  // namespace Finder
