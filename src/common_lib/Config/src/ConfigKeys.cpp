#include "ConfigKeys.hpp"

#include <cctype>
#include <fstream>
#include <stdexcept>


namespace ConfigKeys {
json read_object(const fs::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error(fmt::format("Can't open `{}`", path.string()));
    }
    json j;
    try {
        j = json::parse(file);
    }
    catch (const std::exception& e) {
        // Without nlohmann::json's "[json.exception.parse_error.101] "
        const std::string_view what = e.what();
        const size_t start = what.starts_with("[json.exception.") ? what.find("] ") + 2 : 0;
        throw std::runtime_error(
                fmt::format("`{}` is not JSON: {}", path.string(), what.substr(start)));
    }
    if (!j.is_object()) {
        throw std::runtime_error(fmt::format("`{}` is not a JSON object", path.string()));
    }
    return j;
}

std::string to_lower(std::string_view sv) {
    std::string s;
    s.reserve(sv.size());
    for (char c : sv) {
        s += std::tolower(static_cast<unsigned char>(c));
    }
    return s;
}

void read(const json& j, std::chrono::duration<double>& seconds) {
    seconds = std::chrono::duration<double>(j.get<double>());
}

// More numbers than a size or a point has are ignored, but a direction has 3 and a pair of
// coefficients 2
void read(const json& j, sf::Vector2<uint16_t>& size) {
    read(j.at(0), size.x);
    read(j.at(1), size.y);
}

void read(const json& j, sf::Vector3<double>& v) {
    v = {j.at(0), j.at(1), j.at(2)};
}

void read(const json& j, std::optional<sf::Vector3<double>>& direction) {
    read(j, direction.emplace());
    if (j.size() != 3) {
        throw std::runtime_error("Not [x, y, z]");
    }
}

void read(const json& j, Tesseral& tesseral) {
    Tesseral degrees;
    for (const json& j_degree : j) {
        std::vector<std::array<double, 2>>& orders = degrees.emplace_back();
        for (const json& j_pair : j_degree) {
            if (j_pair.size() != 2) {
                throw std::runtime_error("Not a [C, S] pair");
            }
            orders.push_back({j_pair.at(0), j_pair.at(1)});
        }
    }
    tesseral = std::move(degrees);
}

std::string shown(const std::string& text) {
    return fmt::format("`{}`", text);
}

std::string shown(const fs::path& path) {
    return shown(path.string());
}

std::string shown(const std::chrono::duration<double>& seconds) {
    return shown(seconds.count());
}

std::string shown(const sf::Vector2<uint16_t>& size) {
    return fmt::format("{}x{}", size.x, size.y);
}

std::string shown(const sf::Vector3<double>& v) {
    return fmt::format("({}, {}, {})", v.x, v.y, v.z);
}

std::string full_name(std::string_view section, std::string_view path) {
    std::string name(section);
    if (!path.empty()) {
        name += section.ends_with(':') ? " " : "::";  // an entry's section ends with a colon
    }
    for (const char& c : path) {
        name += c == '.' ? "::" : std::string_view(&c, 1);
    }
    return name;
}

std::string entry_name(std::string_view section, std::string_view path, std::string_view id) {
    return fmt::format("{} `{}`:", full_name(section, path), id);
}

void Unread::add(const std::string& name, std::string_view what) {
    if (names.insert(name).second && !what.empty()) {
        Log::error("{} {}", name, what);
    }
}

void Unread::add_mistyped(const std::string& name, std::string_view type, const json& value) {
    std::string text = value.dump(-1, ' ', true);  // ASCII, so that a cut leaves whole characters
    if (text.size() > 60) {
        text = text.substr(0, 60) + "...";
    }
    add(name, fmt::format("must be {}, not {}", type, text));
}

const json* Reader::find(std::string_view path, bool optional) {
    const json* value = &section;
    std::string value_name = name;
    for (const auto part : std::views::split(path, '.')) {
        const std::string_view key(part.begin(), part.end());
        if (!value->is_object()) {
            // Logged once for all of its keys
            unread.add_mistyped(value_name, "an object", *value);
            unread.add(full_name(name, path));
            return nullptr;
        }
        const auto it = value->find(key);
        if (it == value->end()) {
            if (!optional) {
                unread.add(full_name(name, path), "is missing");
            }
            return nullptr;
        }
        value = &*it;
        value_name = full_name(value_name, key);
    }
    return value;
}
}  // namespace ConfigKeys
