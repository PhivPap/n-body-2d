#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>


// Finding a body by its name
namespace Finder {
// The names that `query` matches, as indices into `names`, the best first, at most `limit`: the
// name that is the query, then those that start with it, those with a word that is it, those with
// a word that starts with it, and those that hold it anywhere, each kind in the names' order (the
// caller's priority). A word is a run of letters or of digits: "Kepler", "16" and "b" in
// "Kepler-16b". Letters match in either case (ASCII's), spaces around the query don't count, and
// an empty query matches every name.
std::vector<uint32_t> matches(std::span<const std::string_view> names, std::string_view query,
        size_t limit);
}  // namespace Finder
