#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "SFML/Window/Keyboard.hpp"


// The keys by the names that scripts give them, in any letter case: "G", "7", "F1", "[", "Up",
// "Enter", "Esc", "Ctrl", "Shift"
namespace Drive {
struct Key {
    sf::Keyboard::Key code;
    sf::Keyboard::Scancode scancode;
};

// The key of a name, if it is one
std::optional<Key> key_named(std::string_view name);
// The keys of a chord in the order they are pressed: "Ctrl+Up", or a key alone. Throws
// std::runtime_error for a name that is no key's.
std::vector<Key> parse_chord(std::string_view chord);
}  // namespace Drive
