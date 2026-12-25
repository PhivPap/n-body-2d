#include <cstdint>
#include <numeric>
#include <vector>

#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Graphics/Trails.hpp"

using namespace Constants::Graphics;
using Indices = std::vector<uint32_t>;


namespace {
Indices next_sampled(Trails& trails) {
    const std::span<const uint32_t> sampled = trails.next_sampled();
    return Indices(sampled.begin(), sampled.end());
}

Indices first(uint32_t count) {
    Indices indices(count);
    std::iota(indices.begin(), indices.end(), 0u);
    return indices;
}

const Indices NAMED = {9, 3};
const std::vector<Cue::SizedBody> SIZED = {{.index = 5, .size_code = 0, .size_log2 = 0.f,
                                                   .radius_m = 1.0},
        {.index = 9, .size_code = 0, .size_log2 = 0.f, .radius_m = 1.0}};

// Every body of a small universe has a world trail; of a bigger one the named ones, those with a
// radius and the selected ones, unless they are many: each once
void test_who() {
    Trails small(WORLD_TRAILS_ALL_MAX, NAMED, SIZED);
    CHECK(next_sampled(small) == first(WORLD_TRAILS_ALL_MAX));
    small.select(Indices{3, 700});
    next_sampled(small);
    CHECK(next_sampled(small) == first(WORLD_TRAILS_ALL_MAX));

    Trails trails(WORLD_TRAILS_ALL_MAX + 1, NAMED, SIZED);
    CHECK(next_sampled(trails) == (Indices{3, 5, 9}));
    trails.select(Indices{3, 700, 20});
    next_sampled(trails);
    CHECK(next_sampled(trails) == (Indices{3, 5, 9, 20, 700}));
    trails.select(first(WORLD_TRAILS_SELECTION_MAX));
    next_sampled(trails);
    CHECK(next_sampled(trails) == first(WORLD_TRAILS_SELECTION_MAX));
    trails.select(first(WORLD_TRAILS_SELECTION_MAX + 1));
    next_sampled(trails);
    CHECK(next_sampled(trails) == (Indices{3, 5, 9}));
}

// The bodies that no longer have one are sampled once more, by the next frame, also after two
// changes at once
void test_last_sample() {
    Trails trails(WORLD_TRAILS_ALL_MAX + 1, NAMED, SIZED);
    trails.select(Indices{20});
    CHECK(next_sampled(trails) == (Indices{3, 5, 9, 20, 3, 5, 9}));
    CHECK(next_sampled(trails) == (Indices{3, 5, 9, 20}));
    trails.select(Indices{30});
    trails.select({});
    CHECK(next_sampled(trails) == (Indices{3, 5, 9, 3, 5, 9, 30, 3, 5, 9, 20}));
    CHECK(next_sampled(trails) == (Indices{3, 5, 9}));
}

// Every start is counted, and the renderer told once a frame
void test_restarts() {
    Trails trails(10, NAMED, SIZED);
    CHECK(trails.restarts() == 0 && !trails.take_restart());
    trails.restart();
    trails.restart();
    CHECK(trails.restarts() == 2 && trails.take_restart() && !trails.take_restart());
    trails.shift({1.0, 0.0, 0.0});
    trails.clear();
    CHECK(trails.restarts() == 2 && !trails.take_restart());
}
}  // namespace

int main() {
    test_who();
    test_last_sample();
    test_restarts();
    return Check::result();
}
