#include "RendererGlTest.hpp"

#include <GL/gl.h>
#include <cstdlib>
#include <stdexcept>

#include "Logger/Logger.hpp"
#include "Render/FloatTarget.hpp"
#include "SFML/Window/Context.hpp"


int main(int argc, char** argv) {
    Log::verbosity = Log::Verbosity::WARNING;
    Run::start(argc, argv);
    if (!std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY")) {
        fmt::println("Skipped: no display (neither DISPLAY nor WAYLAND_DISPLAY is set)");
        return 77;
    }
    sf::Context context;
    if (!context.setActive(true)) {
        fmt::println("Skipped: no OpenGL context");
        return 77;
    }
    // What the renderer needs of the driver; a shader that doesn't compile is a failure
    if (!sf::Shader::isGeometryAvailable()) {
        fmt::println("Skipped: no geometry shaders");
        return 77;
    }
    try {
        sf::RenderTexture target;
        resize_float_target(target, SIZE);
    }
    catch (const std::runtime_error& e) {
        fmt::println("Skipped: {}", e.what());
        return 77;
    }
    sf::RenderTexture window;
    if (!window.resize(SIZE)) {
        fmt::println("Skipped: no render texture");
        return 77;
    }
    fmt::println("OpenGL {}.{}: {}", context.getSettings().majorVersion,
            context.getSettings().minorVersion,
            reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    HdrRenderer renderer(SIZE);
    Tests::float_target(renderer, window);
    Tests::light_shader(renderer, window);
    Tests::phosphor_pass(renderer, window);
    Tests::world_trail_pass(renderer, window);
    Tests::disc_pass(renderer, window);
    Tests::line_pass(renderer, window);
    Tests::hdr_renderer(renderer, window);
    Tests::bloom_pass(renderer, window);
    Tests::exposure_pass(renderer, window);
    Tests::tonemap_pass(renderer, window);
    Tests::grid(renderer, window);
    return Run::result();
}
