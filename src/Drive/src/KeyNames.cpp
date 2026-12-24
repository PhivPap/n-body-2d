#include "Drive/KeyNames.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>

#include "fmt/format.h"


namespace Drive {
namespace {
using Code = sf::Keyboard::Key;
using Scan = sf::Keyboard::Scancode;

struct NamedKey {
    std::string_view name;  // in lower case
    Key key;
};

constexpr NamedKey NAMED_KEYS[] = {{"up", {Code::Up, Scan::Up}}, {"down", {Code::Down, Scan::Down}},
        {"left", {Code::Left, Scan::Left}}, {"right", {Code::Right, Scan::Right}},
        {"enter", {Code::Enter, Scan::Enter}}, {"esc", {Code::Escape, Scan::Escape}},
        {"escape", {Code::Escape, Scan::Escape}}, {"space", {Code::Space, Scan::Space}},
        {"tab", {Code::Tab, Scan::Tab}}, {"backspace", {Code::Backspace, Scan::Backspace}},
        {"delete", {Code::Delete, Scan::Delete}}, {"home", {Code::Home, Scan::Home}},
        {"end", {Code::End, Scan::End}}, {"pageup", {Code::PageUp, Scan::PageUp}},
        {"pagedown", {Code::PageDown, Scan::PageDown}}, {"[", {Code::LBracket, Scan::LBracket}},
        {"]", {Code::RBracket, Scan::RBracket}}, {"-", {Code::Hyphen, Scan::Hyphen}},
        {"shift", {Code::LShift, Scan::LShift}}, {"rshift", {Code::RShift, Scan::RShift}},
        {"ctrl", {Code::LControl, Scan::LControl}}, {"rctrl", {Code::RControl, Scan::RControl}},
        {"alt", {Code::LAlt, Scan::LAlt}}};

// The key `offset` places after `first`: letters, digits and F keys are in sequence
template <typename E>
constexpr E after(E first, int offset) {
    return static_cast<E>(static_cast<int>(first) + offset);
}
}  // namespace


std::optional<Key> key_named(std::string_view name) {
    std::string lower(name);
    std::ranges::transform(lower, lower.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.size() == 1 && lower[0] >= 'a' && lower[0] <= 'z') {
        return Key{after(Code::A, lower[0] - 'a'), after(Scan::A, lower[0] - 'a')};
    }
    if (lower.size() == 1 && lower[0] >= '0' && lower[0] <= '9') {
        const int digit = lower[0] - '0';  // the scancodes' go from 1 to 9, then 0
        return Key{after(Code::Num0, digit), after(Scan::Num1, (digit + 9) % 10)};
    }
    for (int k = 1; k <= 12; k++) {
        if (lower == fmt::format("f{}", k)) {
            return Key{after(Code::F1, k - 1), after(Scan::F1, k - 1)};
        }
    }
    const auto named = std::ranges::find(NAMED_KEYS, std::string_view(lower), &NamedKey::name);
    return named != std::end(NAMED_KEYS) ? std::optional(named->key) : std::nullopt;
}

std::vector<Key> parse_chord(std::string_view chord) {
    std::vector<Key> keys;
    for (size_t begin = 0; begin <= chord.size();) {
        const size_t end = std::min(chord.find('+', begin), chord.size());
        const std::string_view name = chord.substr(begin, end - begin);
        const std::optional<Key> key = key_named(name);
        if (!key) {
            throw std::runtime_error(fmt::format("no key is called `{}`", name));
        }
        keys.push_back(*key);
        begin = end + 1;
    }
    return keys;
}
}  // namespace Drive
