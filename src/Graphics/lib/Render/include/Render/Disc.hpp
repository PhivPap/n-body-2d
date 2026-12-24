#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "Camera/Projection.hpp"
#include "Render/Cue.hpp"
#include "SFML/Graphics/Glsl.hpp"
#include "SFML/Graphics/Vertex.hpp"
#include "SFML/Graphics/VertexArray.hpp"


// Bodies at their real size. A body with a radius whose disc on screen is wider than its splat is
// drawn as an opaque, evenly lit disc: its sphere's exact silhouette, ray cast in the renderer's
// shaders (an ellipse off the view's axis in perspective), which hides what is behind it. Its
// light, all that its splat would give (the cue factor's (Cue.hpp) on each of its pixels), is
// spread over its solid angle in pixels at the view's axis (f^2 per steradian; orthographic: its
// area), so that it looks as bright wherever it is on screen and however near (its area on screen
// grows without bound as the eye nears its surface, its solid angle doesn't), and a small one on
// the axis as its splat. With the eye inside a body, it isn't drawn at all. Pure, in double
// precision; the shaders' arithmetic is in shaders/disc.frag.
namespace Disc {
using Vec = Projection::Vec;

// How a body with a radius shows
enum class Look { POINT, DISC, INSIDE };

// What decides it: the projection, and the splats, `body_diameter_px` wide
struct View {
    Projection projection;
    double body_diameter_px;

    bool operator==(const View&) const = default;
};

// A sphere's radius on screen: in perspective f tan(alpha), alpha its angular radius (the
// silhouette's on the view's axis), infinite with the eye inside it; in orthographic R scale.
// `centre`: camera coordinates.
double radius_px(const Projection& projection, Vec centre, double radius_m);

// The radius of a body's splat: half its diameter
double splat_radius_px(const View& view);

// A disc once its radius on screen exceeds its splat's, nothing with the eye inside it
Look look(const View& view, Vec centre, double radius_m);

// What a disc's light is spread over, pixels: in perspective its solid angle times f^2 (2 pi f^2
// with the eye inside it), in orthographic its area, plus pi / 12, which an anti-aliased disc's
// coverages add
double area_px(const Projection& projection, Vec centre, double radius_m);

// What a splat's light is spread over likewise: its area and pi / 12, or 1 for a splat 1 px wide,
// a tent
double splat_area_px(const View& view);

// A disc's light on each of its pixels, over its splat's on each of the splat's: as much in all
// (splat_area_px() / area_px()). Drawn as one or as the other, a body then gives the same light
// at any size of the splats, and on each pixel too where the one turns into the other.
double light_per_px(const View& view, Vec centre, double radius_m);

// Half the width of its trail where its radius on screen is `radius_px`: as wide as the body, but
// at least as its splat and at most TRAIL_WIDTH_MAX_PX, where its splat isn't wider
double trail_radius_px(const View& view, double radius_px);

// A body drawn as a disc this frame
struct Disc {
    uint32_t index;        // the body's
    Vec centre;            // camera coordinates
    double radius_m;
    double radius_px;      // see radius_px()
    sf::Vector2<double> lo, hi;  // its silhouette's bounds in the window; infinite where it is
                                 // unbounded, reaching the eye's plane
    double light_per_px;   // see light_per_px()
};

// The disc of a body that looks like one (look()), if it shows in a window of `window_size`
std::optional<Disc> make(const View& view, uint32_t index, Vec centre, double radius_m,
        sf::Vector2<double> window_size);

// How far a point at camera coordinates is along its line of sight, which hit() measures alike:
// its distance from the eye in perspective, its depth in orthographic
double distance(const Projection& projection, Vec point);

// Where the line of sight through window position `window_px` first meets the disc's sphere, see
// distance(), if it does
std::optional<double> hit(const Disc& disc, const Projection& projection,
        sf::Vector2<double> window_px);

// Whether the disc hides a point at camera coordinates: it is behind the sphere's near surface on
// its line of sight, or inside the sphere
bool hides(const Disc& disc, const Projection& projection, Vec point);

// What the renderer draws of the bodies with a radius (HdrRenderer::draw()): `points`, the vertices
// of those that look like points (not flagged BodyVertex::SIZED), and per disc a quad over its
// silhouette's bounds, a pixel wider for its anti-aliased edge and clipped to the window, as two
// triangles of its body's vertex (its codes: BodyVertex), its body's index, and DATA_TEXELS texels
// of `data` for its shaders: its sphere (perspective: the unit direction of its centre from the eye
// and its angular radius; orthographic: its centre and radius in window pixels), its depths
// (perspective: its centre's distance over d_t; orthographic: its centre's depth behind the front
// plane; and its radius over d_t) and light_per_px(), the view (where its axis meets the window,
// the focal length or the scale, and 1 in orthographic), and its light (its centre's camera
// coordinates over d_t, 1 if stars light it: Lighting.hpp). `shadows`: none, or
// Shadow::DISC_TEXELS a disc (Shadow::Frame::append_disc()).
constexpr uint32_t DATA_TEXELS = 4;

struct Batch {
    sf::VertexArray points{sf::PrimitiveType::Points};
    sf::VertexArray quads{sf::PrimitiveType::Triangles};
    std::vector<uint32_t> indices;
    std::vector<sf::Glsl::Vec4> data;
    std::vector<sf::Glsl::Vec4> shadows;

    void clear();
    uint32_t size() const;  // discs
};

// Appends a disc of `body` (its vertex), with the depths of `depth`, the frame's (Cue::Depth: the
// discs' front plane in orthographic), `lit` by the stars or glowing
void append(Batch& batch, const Disc& disc, const sf::Vertex& body, const Projection& projection,
        const Cue::Depth& depth, sf::Vector2<double> window_size, bool lit = false);
}  // namespace Disc
