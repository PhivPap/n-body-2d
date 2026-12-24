#pragma once

#include "Camera/Projection.hpp"
#include "Render/Shader.hpp"
#include "SFML/Graphics.hpp"


// Lines drawn over a frame with discs, hidden behind them (HdrRenderer::draw_lines(), line.frag)
class LinePass {
public:
    explicit LinePass(const sf::Texture& nearest_discs);  // DiscPass::nearest()
    void draw(sf::RenderTarget& window, const sf::VertexArray& lines,
            const Projection& projection);

private:
    sf::Shader shader = load_shader({"line.vert", "line.frag"});
};
