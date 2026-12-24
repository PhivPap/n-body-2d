#include <limits>

#include "Render/BodyVertex.hpp"
#include "Render/Cue.hpp"
#include "RenderTest.hpp"


namespace {
void test_body_vertex() {
    sf::Vertex vertex;
    CHECK(BodyVertex::group(vertex) == 255);  // why every body's group is written at startup
    BodyVertex::set_depth(vertex, 0x1234);
    BodyVertex::set_size(vertex, 99);
    BodyVertex::set_group(vertex, 7);
    const sf::Color neutral(7, Cue::SIZE_NEUTRAL << 1, Cue::DEPTH_NEUTRAL >> 8,
            Cue::DEPTH_NEUTRAL & 0xff);
    CHECK(vertex.color == neutral && !BodyVertex::highlighted(vertex)
            && BodyVertex::depth(vertex) == Cue::DEPTH_NEUTRAL
            && BodyVertex::size(vertex) == Cue::SIZE_NEUTRAL);
    BodyVertex::set_highlight(vertex, true);
    CHECK(BodyVertex::highlighted(vertex) && BodyVertex::group(vertex) == 7
            && BodyVertex::size(vertex) == Cue::SIZE_NEUTRAL);
    BodyVertex::set_highlight(vertex, true);
    CHECK(BodyVertex::highlighted(vertex));
    BodyVertex::set_highlight(vertex, false);
    CHECK(!BodyVertex::highlighted(vertex) && vertex.color == neutral);
    // The cues' codes, each leaving the rest
    BodyVertex::set_highlight(vertex, true);
    for (const uint16_t code : {0, 1, 255, 256, 0x8000, 0xabcd, 0xffff}) {
        BodyVertex::set_depth(vertex, code);
        CHECK(BodyVertex::depth(vertex) == code && BodyVertex::group(vertex) == 7
                && BodyVertex::highlighted(vertex) && BodyVertex::size(vertex) == Cue::SIZE_NEUTRAL);
    }
    for (const uint8_t code : {0, 1, 64, 126, 127}) {
        BodyVertex::set_size(vertex, code);
        CHECK(BodyVertex::size(vertex) == code && BodyVertex::highlighted(vertex)
                && BodyVertex::depth(vertex) == 0xffff && BodyVertex::group(vertex) == 7);
    }
    BodyVertex::set_highlight(vertex, false);
    CHECK(BodyVertex::size(vertex) == 127 && !BodyVertex::highlighted(vertex));
    // A body with a radius: the depth code's top bit, which no positive float's code has
    CHECK(BodyVertex::sized(vertex)
            && Cue::depth_code(std::numeric_limits<float>::max()) < BodyVertex::SIZED);
    BodyVertex::set_depth(vertex, Cue::DEPTH_NEUTRAL);
    CHECK(!BodyVertex::sized(vertex));
    BodyVertex::set_depth(vertex, Cue::DEPTH_NEUTRAL | BodyVertex::SIZED);
    CHECK(BodyVertex::sized(vertex) && BodyVertex::size(vertex) == 127);
}
}  // namespace


void Tests::body_vertex() {
    RUN(test_body_vertex);
}
