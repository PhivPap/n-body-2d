#include "RenderTest.hpp"

#include "Logger/Logger.hpp"


int main(int argc, char** argv) {
    Log::verbosity = Log::Verbosity::ERROR;
    Run::start(argc, argv);
    Tests::colors();
    Tests::body_vertex();
    Tests::cue();
    Tests::body_radius();
    Tests::lighting();
    Tests::shadow();
    Tests::disc();
    Tests::render_groups();
    Tests::body_vertices();
    Tests::world_trails();
    Tests::grid();
    Tests::tone_math();
    return Run::result();
}
