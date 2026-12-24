#pragma once

#include <cstdint>
#include <vector>

#include "SFML/Graphics/Drawable.hpp"
#include "SFML/Graphics/Rect.hpp"
#include "SFML/Graphics/RenderStates.hpp"
#include "SFML/Graphics/RenderTexture.hpp"


// Float render targets, which SFML doesn't make: a render texture whose texture is re-specified
// as RGBA32F (RGBA16F stops counting at 2048 bodies a pixel), which the framebuffer SFML made
// keeps attached. Raw GL, so call resetGLStates() on the window afterwards: SFML's state cache
// could skip a texture bind.

// Sizes `target` and makes it an RGBA32F target cleared to 0, with a depth buffer of `depth_bits`
// if any, again after any resize(), which re-creates its texture as RGBA8. Throws
// std::runtime_error without float render targets.
void resize_float_target(sf::RenderTexture& target, sf::Vector2u size, uint32_t depth_bits = 0);
// One that draw_depth_tested() draws onto
void resize_depth_tested_target(sf::RenderTexture& target, sf::Vector2u size);
// Clears `target`, then draws onto it only what is nearer than what `drawable` drew there before
// it (or, with `ties`, as near), by the depths that its shader writes
void draw_depth_tested(sf::RenderTexture& target, const sf::Drawable& drawable,
        const sf::RenderStates& states, bool ties);
// Makes `texture` an RGBA32F texture of `size`, its texels `rgba` (4 floats each, rows in order),
// which shaders read with texelFetch()
void write_float_texture(sf::Texture& texture, sf::Vector2u size, const float* rgba);
// A rectangle of a target's float pixels (RGBA), rows top to bottom in SFML's (y down)
// coordinates. Stalls until the GPU is done: for tests and the exposure lock.
std::vector<float> read_pixels(sf::RenderTexture& target, sf::IntRect rect);
