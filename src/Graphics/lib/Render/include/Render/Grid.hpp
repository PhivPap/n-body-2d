#pragma once

#include <optional>

#include "Camera/Projection.hpp"
#include "Render/Cue.hpp"
#include "SFML/Graphics.hpp"


// The reference grid's rules, which its shader (shaders/grid.frag) follows. Positions along an
// axis of the plane are in units, the spacing of the finest level any pixel takes (unit_m()), and
// level k is GRID_SPACING_FACTOR^k units apart.
namespace GridMath {
// The part of the plane that may show: a square around `centre`, `radius_m` to each side, and
// the plane's scale there (px/m, of a surface facing the camera), which the levels count from
struct Extent {
    Projection::Vec centre;  // in the plane
    double radius_m;
    double scale;
};
// In perspective around the point under the eye, as far as the plane is seen at more than the
// angle it has faded out at (GRID_EDGE_ON_SINES' first), at the scale under the eye: the lines
// depend on the eye and the pixel alone, not on the camera's target, which in flight is only a
// point ahead. In orthographic around the point under the view's axis, as far as the window
// (`window_size`) reaches, at the projection's scale. None where nothing shows: the eye in the
// plane, a view along it, a window without size, or all of the square nearer than the near plane.
std::optional<Extent> extent(const Projection& projection, sf::Vector2<double> window_size);
// The plane's scale (px/m) where the camera looks at it: where the view's axis meets it in front
// of the eye at more than that angle, else under the eye; none with the eye in the plane
std::optional<double> view_scale(const Projection& projection);
// The shader's unit (m) for an extent's scale: GRID_FINER_LEVELS levels finer than the finest
// level shown there
double unit_m(double scale);
// The finest level whose lines are more than GRID_MIN_SPACING_PX apart where lines a unit apart
// are `unit_px` (> 0) apart: up to GRID_SPACING_FACTOR times that
int finest_level(double unit_px);
// The finest level whose lines are at full weight there, at least GRID_FULL_SPACING_PX apart: up
// to GRID_SPACING_FACTOR times that
int full_level(double unit_px);
// How bright lines `spacing_px` apart on screen are: 0 up to GRID_MIN_SPACING_PX, rising with the
// spacing's logarithm to 1 at GRID_FULL_SPACING_PX
float line_weight(float spacing_px);
// How wide (px) lines of a weight are: 1 px up to half the full weight, then up to
// GRID_FULL_WIDTH_PX at it. Lines of the coarsest level a pixel takes are at full weight, so their
// width doesn't jump either as zooming changes the levels.
float line_width(float weight);
// How much the lines across an axis light a pixel `p` units along it, where it spans
// `units_per_px`: GRID_LEVELS levels from the finest that fades in there (of the levels 0 to
// GRID_FINER_LEVELS + GRID_COARSER_LEVELS), each line line_width() wide, box-filtered, at its
// weight
float lines(float p, float units_per_px);
// The fade of the plane seen at an angle whose sine is `sine`: out edge-on
float edge_on_fade(float sine);
}  // namespace GridMath

// The reference grid: square cells in the world's x-y plane, wherever it is in view, fading out
// where it is seen edge-on: in perspective towards the horizon. The lines are at the multiples of
// powers of GRID_SPACING_FACTOR and drawn by how far apart they are on screen, so that wherever
// the plane is seen they fade in as they spread apart and out as they crowd together: neither
// zooming nor flying makes them jump. The shader works out each pixel's lines from its position
// in the plane, anti-aliased, and the GPU clips the plane at the near plane. Bodies drawn at
// their real size hide the plane behind them, lit or not: where the nearest disc of a pixel
// (HdrRenderer::disc_cover()) is nearer than the plane there, by as much as it covers the pixel.
class Grid {
public:
    Grid();  // throws std::runtime_error if its shaders don't load
    // Draws the grid onto `target` (the window, under the bodies' light) as `projection` shows it,
    // behind the frame's discs, if it has any: the nearest of each pixel (`disc_cover`) and the
    // depth codes they were drawn with (`depth`)
    void draw(sf::RenderTarget& target, const Projection& projection,
            const sf::Texture* disc_cover = nullptr, const Cue::Depth& depth = {});

private:
    sf::Shader shader;
    sf::Shader occluded_shader;  // behind discs: compiled apart, so that frames without them
                                 // draw as they did
    sf::VertexArray square;  // GridMath::Extent's, in its radii from its centre
};
