#pragma once

#include "Camera/Projection.hpp"
#include "SFML/Graphics.hpp"


// The reference grid's rules, which its shader follows. Positions along an axis of the plane are
// in units, the spacing of the finest level at the grid's centre, and level k is
// GRID_SPACING_FACTOR^k units apart.
namespace GridMath {
// The scale (px/m) at the grid's centre, the point of the plane under `look_at`, the camera's
// target: in perspective the target's scale times the target's distance from the eye over the
// centre's (exactly the target's for a target in the plane), so that a target far off the plane
// doesn't shrink the grid to a speck under it and crowd its lines; in orthographic the scale
double centre_scale(const Projection& projection, Projection::Vec look_at);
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
// `units_per_px`: GRID_LEVELS levels from the finest that fades in there (at most GRID_LEVEL_SPAN
// levels from the centre's either way), each line line_width() wide, box-filtered, at its weight
float lines(float p, float units_per_px);
// The disc's fade at `r` of its radius from its centre: none up to GRID_FADE_START, out at 1
float radial_fade(float r);
// The fade of the plane seen at an angle whose sine is `sine`: out edge-on
float edge_on_fade(float sine);
}  // namespace GridMath

// The reference grid: square cells in the world's x-y plane, on a disc around the point under the
// camera's target, GRID_RADIUS half window heights wide at its scale (centre_scale()), which fades
// out at its rim and as the view turns edge-on. The lines are at the
// multiples of powers of GRID_SPACING_FACTOR and drawn by how far apart they are on screen, so that
// wherever the plane is seen, nearer or farther than the target, they fade in as they spread apart
// and out as they crowd together: zooming never makes them jump. The shader works out each pixel's
// lines from its position in the plane, anti-aliased, and the GPU clips the disc at the near plane.
class Grid {
public:
    Grid();  // throws std::runtime_error if its shader doesn't load
    // Draws the grid onto `target` (the window, under the bodies' light) as `projection` shows it,
    // centred under `look_at`, the camera's target
    void draw(sf::RenderTarget& target, const Projection& projection, Projection::Vec look_at);

private:
    sf::Shader shader;
    sf::VertexArray square;  // around the disc, in its radii from its centre
};
