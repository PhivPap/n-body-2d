#include "Finder/Match.hpp"

#include <algorithm>
#include <array>
#include <string>


namespace {
enum class Match : uint8_t { NAME, START, WORD, WORD_START, INSIDE, NONE };
enum class Kind : uint8_t { LETTER, DIGIT, OTHER };

char lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// Bytes beyond ASCII are parts of letters (UTF-8)
Kind kind(char c) {
    if (c >= '0' && c <= '9') {
        return Kind::DIGIT;
    }
    return (lower(c) >= 'a' && lower(c) <= 'z') || static_cast<unsigned char>(c) >= 0x80
                   ? Kind::LETTER
                   : Kind::OTHER;
}

// How `query`, in lower case and not empty, matches `name` best
Match match(std::string_view name, std::string_view query) {
    Match best = Match::NONE;
    for (size_t start = 0; start + query.size() <= name.size(); start++) {
        bool same = true;
        for (size_t k = 0; k < query.size() && same; k++) {
            same = lower(name[start + k]) == query[k];
        }
        if (!same) {
            continue;
        }
        const size_t end = start + query.size();
        if (start == 0) {
            return end == name.size() ? Match::NAME : Match::START;
        }
        const bool word_starts = kind(name[start - 1]) != kind(name[start]);
        const bool word_ends = end == name.size() || kind(name[end]) != kind(name[end - 1]);
        const Match found = !word_starts ? Match::INSIDE
                            : word_ends  ? Match::WORD
                                         : Match::WORD_START;
        best = std::min(best, found);
    }
    return best;
}
}  // namespace


std::vector<uint32_t> Finder::matches(std::span<const std::string_view> names,
        std::string_view query, size_t limit) {
    while (!query.empty() && query.front() == ' ') {
        query.remove_prefix(1);
    }
    while (!query.empty() && query.back() == ' ') {
        query.remove_suffix(1);
    }
    std::string wanted(query);
    for (char& c : wanted) {
        c = lower(c);
    }
    std::array<std::vector<uint32_t>, static_cast<size_t>(Match::NONE)> by_match;
    for (uint32_t i = 0; i < names.size(); i++) {
        const Match found = wanted.empty() ? Match::NAME : match(names[i], wanted);
        if (found != Match::NONE) {
            by_match[static_cast<size_t>(found)].push_back(i);
        }
    }
    std::vector<uint32_t> best;
    for (const std::vector<uint32_t>& found : by_match) {
        for (size_t k = 0; k < found.size() && best.size() < limit; k++) {
            best.push_back(found[k]);
        }
    }
    return best;
}
