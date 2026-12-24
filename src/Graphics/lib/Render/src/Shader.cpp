#include "Render/Shader.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

#include "Constants/Constants.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "Render/Lighting.hpp"
#include "fmt/format.h"
#include "fmt/ranges.h"


namespace {
// The files of shaders/, by name
constexpr std::pair<std::string_view, std::string_view> SHADER_FILES[] = {
#include "shader_files.inc"
};

std::string_view shader_file(std::string_view name) {
    const auto file = std::find_if(std::begin(SHADER_FILES), std::end(SHADER_FILES),
            [name](const auto& embedded) { return embedded.first == name; });
    if (file == std::end(SHADER_FILES)) {
        throw std::runtime_error(fmt::format("No shader file {}", name));
    }
    return file->second;
}

// The constants the shaders share with Constants.hpp
std::string shared_constants() {
    using namespace Constants::Graphics;
    return fmt::format("#define MAX_RENDER_GROUPS {}\n"
                       "#define MAX_RAMP_STOPS {}\n"
                       "#define DENSITY_STOPS {}\n"
                       "#define BLOCK {}\n"
                       "#define HISTOGRAM_BINS {}\n"
                       "#define BINS_PER_OCTAVE {:.6f}\n"
                       "#define AUTO_WHITE_SMALLEST {:.9e}\n"
                       "#define SELECT_COVERAGE_GAIN {:.6f}\n"
                       "#define TRAIL_TAKEOVER_MIN {:.6f}\n"
                       "#define TRAIL_HUE_TOLERANCE {:.6f}\n"
                       "#define CUE_SIZE_NEUTRAL {:.1f}\n"
                       "#define CUE_SIZE_STEPS_PER_OCTAVE {:.6f}\n"
                       "#define CUE_DEPTH_LOG2_MAX {:.6f}\n"
                       "#define SELECT_RIM_PX {:.6f}\n"
                       "#define LIGHTS_MAX {}\n"
                       "#define UNMETERED_MAX {}\n"
                       "#define DISC_SHADOWS {}\n"
                       "#define RING_BINS {}\n"
                       "#define RING_MU_MIN {:.9e}\n"
                       "#define PI 3.14159265\n",
                   MAX_RENDER_GROUPS, MAX_RAMP_STOPS, std::size(DENSITY_STOPS), EXPOSURE_BLOCK_PX,
                   EXPOSURE_HISTOGRAM_BINS, EXPOSURE_BINS_PER_OCTAVE, AUTO_WHITE_SMALLEST,
                   SELECT_COVERAGE_GAIN, TRAIL_TAKEOVER_MIN, TRAIL_HUE_TOLERANCE,
                   static_cast<float>(Cue::SIZE_NEUTRAL), CUE_SIZE_STEPS_PER_OCTAVE,
                   Cue::depth_log2_max(), DISC_SELECT_RIM_PX, Lighting::LIGHTS_MAX,
                   Lighting::UNMETERED_MAX, Disc::DATA_TEXELS, RING_BINS, RING_MU_MIN)
           + fmt::format("#define GRID_SPACING_FACTOR {:.6f}\n"
                         "#define GRID_LOG2_FACTOR {:.9f}\n"
                         "#define GRID_MIN_SPACING_PX {:.6f}\n"
                         "#define GRID_LOG2_FULL_OVER_MIN {:.9f}\n"
                         "#define GRID_LEVELS {}\n"
                         "#define GRID_LEVEL_SPAN {}\n"
                         "#define GRID_HALF_WIDENING_PX {:.6f}\n"
                         "#define GRID_EDGE_ON_MIN {:.6f}\n"
                         "#define GRID_EDGE_ON_FULL {:.6f}\n",
                   GRID_SPACING_FACTOR, std::log2(GRID_SPACING_FACTOR), GRID_MIN_SPACING_PX,
                   std::log2(GRID_FULL_SPACING_PX / GRID_MIN_SPACING_PX), GRID_LEVELS,
                   GRID_FINER_LEVELS + GRID_COARSER_LEVELS, (GRID_FULL_WIDTH_PX - 1.f) / 2.f,
                   GRID_EDGE_ON_SINES.first, GRID_EDGE_ON_SINES.second);
}

// A stage's source: GLSL 1.50 (OpenGL 3.2, for the geometry shader) with the compatibility
// profile's built-ins, which SFML's drawing feeds, `defines`, the shared constants and then the
// files: tone.glsl, `shared` if there is one, and the stage's own
std::string shader_source(std::string_view file, std::string_view shared,
        const std::vector<std::string_view>& defines) {
    std::string source = "#version 150 compatibility\n";
    for (const std::string_view define : defines) {
        source += fmt::format("#define {}\n", define);
    }
    source += shared_constants();
    // In GLSL 1.50, the line after #line 0 is 1
    source += fmt::format("#line 0 1\n{}", shader_file("tone.glsl"));
    if (!shared.empty()) {
        source += fmt::format("#line 0 2\n{}", shader_file(shared));
    }
    return source + fmt::format("#line 0 0\n{}", shader_file(file));
}
}  // namespace


sf::Shader load_shader(const std::vector<std::string_view>& files,
        const std::vector<std::string_view>& defines) {
    if (!sf::Shader::isGeometryAvailable()) {
        throw std::runtime_error("HDR rendering needs OpenGL 3.2 (geometry shaders)");
    }
    std::string vertex, geometry, fragment;
    std::string_view shared;
    for (const std::string_view file : files) {
        if (file.ends_with(".glsl")) {
            shared = file;
            continue;
        }
        std::string& stage = file.ends_with(".vert")   ? vertex
                             : file.ends_with(".geom") ? geometry
                                                       : fragment;
        stage = shader_source(file, std::exchange(shared, {}), defines);
    }
    sf::Shader shader;
    if (!shader.loadFromMemory(vertex, geometry, fragment)) {  // it leaves out the empty stages
        throw std::runtime_error(fmt::format("Failed to load the shader of {}{}{}",
                fmt::join(files, ", "), defines.empty() ? "" : " with ",
                fmt::join(defines, ", ")));
    }
    return shader;
}


ShaderVariants::ShaderVariants(const std::vector<std::string_view>& files,
        const std::vector<std::string_view>& options,
        const std::vector<std::string_view>& always) {
    for (size_t variant = 0; variant < size_t{1} << options.size(); variant++) {
        std::vector<std::string_view> defines = always;
        for (size_t bit = 0; bit < options.size(); bit++) {
            if (variant >> bit & 1) {
                defines.push_back(options[bit]);
            }
        }
        shaders.push_back(load_shader(files, defines));
    }
}

std::vector<sf::Shader*> ShaderVariants::with(size_t options) {
    std::vector<sf::Shader*> found;
    for (size_t variant = 0; variant < shaders.size(); variant++) {
        if ((variant & options) == options) {
            found.push_back(&shaders[variant]);
        }
    }
    return found;
}
