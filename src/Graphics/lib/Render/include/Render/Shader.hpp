#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "SFML/Graphics/BlendMode.hpp"
#include "SFML/Graphics/RenderStates.hpp"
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

// A program compiled apart for every combination of its options: #defines for what only some
// frames need, so that the others don't pay for it
class ShaderVariants {
public:
    // `options`: a bit each of a variant's index, in their order; `always`: what they all define
    ShaderVariants(const std::vector<std::string_view>& files,
            const std::vector<std::string_view>& options,
            const std::vector<std::string_view>& always = {});

    sf::Shader& operator[](size_t options) {
        return shaders[options];
    }
    // Those that have some options, which declare uniforms the others don't
    std::vector<sf::Shader*> with(size_t options);
    auto begin() {
        return shaders.begin();
    }
    auto end() {
        return shaders.end();
    }

private:
    std::vector<sf::Shader> shaders;
};

// How the passes blend light
namespace Blend {
// Light adds up. Not sf::BlendAdd, which multiplies by the source's alpha: deposits have none.
inline const sf::BlendMode additive(sf::BlendMode::Factor::One, sf::BlendMode::Factor::One);
// Trail segments keep the brightest light: trails that cross don't add up
inline const sf::BlendMode brightest(sf::BlendMode::Factor::One, sf::BlendMode::Factor::One,
        sf::BlendMode::Equation::Max);
}  // namespace Blend

inline sf::RenderStates drawn_with(const sf::Shader& shader, const sf::BlendMode& blend) {
    sf::RenderStates states(blend);
    states.shader = &shader;
    return states;
}
