#pragma once

#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "SFML/System/Vector2.hpp"
#include "SFML/System/Vector3.hpp"
#include "fmt/format.h"
#include "fmt/ranges.h"
#include "nlohmann/json.hpp"


// Reads, checks and prints the config's sections, each from one list of its keys: a function that
// hands `key` a line for each, with its path in the section's JSON, the member it fills and, unless
// every value is valid, which ones are:
//
//     static void keys(Config::Simulation& sim, auto&& key) {
//         key("timestep", sim.timestep, within(TIMESTEP_RANGE));
//         key("realism.tides", sim.realism.tides);
//     }
//
// `key` is a Reader, a Checker or a Printer (at the end of this file), each of which does its part
// with every line. A key is required unless its member is a std::optional or its line says
// OPTIONAL. One whose member is a std::map holds an object of entries by id, whose type has a list
// of its own. Rules between keys are not in the lists, but in the code that runs the Checker.
namespace ConfigKeys {
namespace fs = std::filesystem;
using json = nlohmann::json;

// The JSON object in the file at `path`. Throws a std::runtime_error that says why if it has none.
json read_object(const fs::path& path);

// Which values are valid: functions that return what is wrong with one, to follow its key's name in
// a message, or "" if nothing is.

// Within a range of Constants.hpp
template <typename T>
auto within(const Range<T>& range) {
    return [range](const T& x) -> std::string {
        return x >= range.first && x <= range.second
                       ? ""
                       : fmt::format("{} not within allowed range [{}, {}]", x, range.first,
                                 range.second);
    };
}
std::string shown(const sf::Vector2<uint16_t>& size);
inline auto within(const Range<uint16_t>& width, const Range<uint16_t>& height) {
    return [width, height](const sf::Vector2<uint16_t>& size) -> std::string {
        return within(width)(size.x).empty() && within(height)(size.y).empty()
                       ? ""
                       : fmt::format("{} not within allowed range [{}, {}]x[{}, {}]", shown(size),
                                 width.first, width.second, height.first, height.second);
    };
}

// Finite, and at least 0 or above it. The message is for any other number, which is its {}.
using Message = fmt::format_string<const double&>;
inline auto at_least_0(Message message) {
    return [message](const double& x) -> std::string {
        return std::isfinite(x) && x >= 0.0 ? "" : fmt::format(message, x);
    };
}
inline auto above_0(Message message) {
    return [message](const double& x) -> std::string {
        return std::isfinite(x) && x > 0.0 ? "" : fmt::format(message, x);
    };
}

// From 0, or from above it, to `max`
inline auto from_0_to(double max) {
    return [max](double x) -> std::string {
        return x >= 0.0 && x <= max ? "" : fmt::format("{} must be >= 0 and <= {}", x, max);
    };
}
inline auto above_0_to(double max) {
    return [max](double x) -> std::string {
        return x > 0.0 && x <= max ? "" : fmt::format("{} must be > 0 and <= {}", x, max);
    };
}

// Any value, or none: the key may be left out
struct Optional {
    std::string operator()(const auto&) const { return ""; }
};
inline constexpr Optional OPTIONAL;

// An enum's names are an array of these, one for each of its values: configs give them in any
// letter case, and they are printed as the array has them.
template <typename E>
using Name = std::pair<E, std::string_view>;

template <typename E>
std::string_view name_of(E value, const auto& names) {
    for (const auto& [known, name] : names) {
        if (known == value) {
            return name;
        }
    }
    assert(false);
    return {};
}

std::string to_lower(std::string_view sv);

// Sets `value` to the one called `name`, and `name` to how the array writes it. Returns false, and
// changes neither, if there is none.
template <typename E>
bool parse_name(std::string& name, E& value, const auto& names) {
    for (const auto& [known, known_name] : names) {
        if (to_lower(name) == to_lower(known_name)) {
            name = known_name;
            value = known;
            return true;
        }
    }
    return false;
}

// One of the names is valid, and sets `value`
template <typename E>
auto one_of(const auto& names, E& value) {
    return [&names, &value](std::string& name) -> std::string {
        return parse_name(name, value, names)
                       ? ""
                       : fmt::format("`{}` is not one of `{}`", name,
                                 fmt::join(names | std::views::values, "`, `"));
    };
}

// The types that members may have: what a key's value must be for one, as messages say it, how it
// is read, which throws if it is anything else, and how it is printed.

using Tesseral = std::vector<std::vector<std::array<double, 2>>>;

template <typename T>
inline constexpr std::string_view TYPE_NAME = std::is_arithmetic_v<T> ? "a number" : "";
template <typename T>
inline constexpr std::string_view TYPE_NAME<std::optional<T>> = TYPE_NAME<T>;
template <>
inline constexpr std::string_view TYPE_NAME<bool> = "true or false";
template <>
inline constexpr std::string_view TYPE_NAME<uint16_t> = "a whole number from 0 to 65535";
template <>
inline constexpr std::string_view TYPE_NAME<uint32_t> = "a whole number from 0 to 4294967295";
template <>
inline constexpr std::string_view TYPE_NAME<uint64_t> = "a whole number of 0 or more";
template <>
inline constexpr std::string_view TYPE_NAME<std::chrono::duration<double>> = "a number";
template <>
inline constexpr std::string_view TYPE_NAME<std::string> = "a string";
template <>
inline constexpr std::string_view TYPE_NAME<fs::path> = "a string";
template <>
inline constexpr std::string_view TYPE_NAME<sf::Vector2<uint16_t>> =
        "[width, height], whole numbers from 0 to 65535";
template <>
inline constexpr std::string_view TYPE_NAME<sf::Vector3<double>> = "[x, y, z]";
template <>
inline constexpr std::string_view TYPE_NAME<std::vector<double>> = "an array of numbers";
template <>
inline constexpr std::string_view TYPE_NAME<Tesseral> = "an array of arrays of [C, S] pairs";

void read(const json& j, auto& member) {
    j.get_to(member);
}
// Only a number that the member can hold: get_to() takes true for 1, cuts fractions off and wraps
// what is out of the type's range into it (an fps of 65636 was 100)
template <typename T>
    requires(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>)
void read(const json& j, T& member) {
    bool holds = j.is_number();
    if constexpr (std::is_integral_v<T>) {
        static_assert(std::is_unsigned_v<T>);
        if (j.is_number_unsigned()) {
            holds = j.get<uint64_t>() <= std::numeric_limits<T>::max();
        }
        else if (holds) {  // below 0, or written with a point or an exponent: 1e10
            const double x = j.get<double>();
            holds = x >= 0.0 && x < std::ldexp(1.0, std::numeric_limits<T>::digits)
                    && x == std::floor(x);
        }
    }
    if (!holds) {
        throw std::runtime_error("Not a number that the member can hold");
    }
    j.get_to(member);
}
void read(const json& j, std::chrono::duration<double>& seconds);
void read(const json& j, sf::Vector2<uint16_t>& size);
void read(const json& j, sf::Vector3<double>& v);
void read(const json& j, std::optional<sf::Vector3<double>>& direction);
void read(const json& j, Tesseral& tesseral);
// Has a value even if it throws: the key is there, which the rules between keys go by
template <typename T>
void read(const json& j, std::optional<T>& member) {
    read(j, member.emplace());
}

std::string shown(const auto& number) {
    return fmt::format("{}", number);
}
std::string shown(const std::string& text);
std::string shown(const fs::path& path);
std::string shown(const std::chrono::duration<double>& seconds);
std::string shown(const sf::Vector3<double>& v);
template <typename T>
std::string shown(const std::optional<T>& member) {
    return member ? shown(*member) : "-";
}
template <typename Entry>
std::string shown(const std::map<std::string, Entry>& entries) {
    return shown(entries.size());
}

// What messages call a key: "render.bloom" of Config::Graphics is Config::Graphics::render::bloom,
// and "pole" of an entry, Config::Bodies `Sun`: pole. Without a path, it is the section's name.
std::string full_name(std::string_view section, std::string_view path);
// The name of an entry, as a section, of the object at `path`
std::string entry_name(std::string_view section, std::string_view path, std::string_view id);

// The keys that couldn't be read, by their full names, for the checks to leave out
class Unread {
public:
    // Adds the key and logs what is wrong with it, if given, unless it is there already
    void add(const std::string& name, std::string_view what = "");
    // The same for one whose value isn't of `type`, a TYPE_NAME
    void add_mistyped(const std::string& name, std::string_view type, const json& value);
    bool contains(const std::string& name) const { return names.contains(name); }
    bool empty() const { return names.empty(); }

private:
    std::set<std::string> names;
};

// Reads a section's keys from its JSON
class Reader {
public:
    Reader(json section, std::string name, Unread& unread)
            : section(std::move(section)), name(std::move(name)), unread(unread) {}

    template <typename T, typename... Valid>
    void operator()(std::string_view path, T& member, const Valid&...) {
        static_assert(!TYPE_NAME<T>.empty(),
                "This type of member needs a TYPE_NAME, a read() and a shown()");
        constexpr bool optional =
                requires { member.has_value(); } || (std::is_same_v<Valid, Optional> || ...);
        if (const json* value = find(path, optional)) {
            try {
                read(*value, member);
            }
            catch (const std::exception&) {
                unread.add_mistyped(full_name(name, path), TYPE_NAME<T>, *value);
            }
        }
    }
    template <typename Entry>
    void operator()(std::string_view path, std::map<std::string, Entry>& entries) {
        const json* value = find(path, false);
        if (value && !value->is_object()) {
            unread.add_mistyped(full_name(name, path), "an object", *value);
        }
        else if (value) {
            for (const auto& [id, entry] : value->items()) {
                keys(entries[id], Reader(entry, entry_name(name, path, id), unread));
            }
        }
    }

private:
    const json section;
    const std::string name;
    Unread& unread;

    // The value at `path`, or nullptr if there is none, which is an error unless it's optional
    const json* find(std::string_view path, bool optional);
};

// Checks the values of a section's keys, but those that couldn't be read
class Checker {
public:
    bool ok = true;  // every key could be read, and nothing is wrong with any

    Checker(std::string name, const Unread& unread) : name(std::move(name)), unread(unread) {}

    void operator()(std::string_view path, const auto&) { ok &= was_read(path); }
    void operator()(std::string_view path, auto& member, const auto& valid) {
        if (!was_read(path)) {
            ok = false;
        }
        else if (const std::string wrong = valid(member); !wrong.empty()) {
            error(path, "{}", wrong);
        }
    }
    void operator()(std::string_view path, std::chrono::duration<double>& member,
            const auto& valid) {
        const double seconds = member.count();
        (*this)(path, seconds, valid);
    }
    template <typename T>
    void operator()(std::string_view path, std::optional<T>& member, const auto& valid) {
        member ? (*this)(path, *member, valid) : (*this)(path, member);
    }
    template <typename Entry>
    void operator()(std::string_view path, std::map<std::string, Entry>& entries) {
        ok &= was_read(path);
        for (auto& [id, entry] : entries) {
            Checker key(entry_name(name, path, id), unread);
            keys(entry, key);
            ok &= key.ok;
        }
    }

    bool was_read(std::string_view path) const { return !unread.contains(full_name(name, path)); }
    // Logs what is wrong with a key, or with the section if it has no path
    template <typename... Args>
    void error(std::string_view path, fmt::format_string<Args...> what, Args&&... args) {
        ok = false;
        Log::error("{} {}", full_name(name, path), fmt::format(what, std::forward<Args>(args)...));
    }

private:
    const std::string name;
    const Unread& unread;
};

// Prints a section's keys with their values, one to a line
class Printer {
public:
    std::string text;

    explicit Printer(std::string_view section) : text(fmt::format("\n  {}:", section)) {}

    void operator()(std::string_view path, const auto& member, const auto&...) {
        text += fmt::format("\n    {:<30} {}", fmt::format("{}:", path), shown(member));
    }
};
}  // namespace ConfigKeys
