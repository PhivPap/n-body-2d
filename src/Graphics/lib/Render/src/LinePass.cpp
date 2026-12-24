#include "Render/LinePass.hpp"


LinePass::LinePass(const sf::Texture& nearest_discs) {
    shader.setUniform("nearest", nearest_discs);
}

void LinePass::draw(sf::RenderTarget& window, const sf::VertexArray& lines,
        const Projection& projection) {
    shader.setUniform("view",
            sf::Glsl::Vec4(static_cast<float>(projection.axis_px.x),
                    static_cast<float>(projection.axis_px.y),
                    static_cast<float>(projection.scale),
                    projection.kind == Projection::Kind::ORTHOGRAPHIC ? 1.f : 0.f));
    window.draw(lines, drawn_with(shader, sf::BlendAlpha));
}
