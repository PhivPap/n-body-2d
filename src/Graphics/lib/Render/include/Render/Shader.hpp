#pragma once

#include <string_view>
#include <vector>

#include "SFML/Graphics/Shader.hpp"


// The renderer's shaders are GLSL files in shaders/, embedded in the library as it is built (see
// its CMakeLists.txt). What they share with the C++ code, constants and functions, comes from
// Shader.cpp and tone.glsl.

// A program of these files: a stage each, by its extension (.vert, .geom, .frag: SFML's fixed
// pipeline does without the first two), with the declarations of a .glsl file, which stages share,
// in front of the next stage in `files`. `defines`: names, #defined in every stage. Throws
// std::runtime_error, naming the files and the defines, if it doesn't compile. The driver's
// message goes to sf::err(), its lines as the files count them: file 0 is the stage's own, 1
// tone.glsl and 2 the .glsl file in front of the stage.
sf::Shader load_shader(const std::vector<std::string_view>& files,
        const std::vector<std::string_view>& defines = {});
