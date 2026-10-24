#include "ViewPort/ViewPort.hpp"

#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"


ViewPort::ViewPort(sf::Vector2f window_res, double pixel_scale)
        : window_res(window_res), pixel_scale(pixel_scale) {
    init_rect();
}

void ViewPort::init_rect() {
    compute_rect_size();
    rect.position = rect.position - (rect.size / 2.0);
}

void ViewPort::compute_rect_size() {
    rect.size = sf::Vector2<double>(window_res) * pixel_scale;
    pixels_per_meter = 1.0 / pixel_scale;
}

void ViewPort::zoom(Zoom direction, sf::Vector2f cursor_pos) {
    static_assert(Constants::Graphics::ZOOM_FACTOR > 0);
    constexpr double ZOOM_FACTOR_NORMALIZED = 1 / Constants::Graphics::ZOOM_FACTOR;
    if (direction == Zoom::IN) {
        const double new_pixel_res = pixel_scale * ZOOM_FACTOR_NORMALIZED;
        if (new_pixel_res < Constants::Graphics::PIXEL_RES_RANGE.first) {
            Log::warning("Reached max zoom, cannot zoom in");
            return;
        }
        pixel_scale = new_pixel_res;
        rect.position += sf::Vector2<double>(cursor_pos.componentWiseDiv(window_res))
                                 .componentWiseMul(rect.size)
                         * (1 - ZOOM_FACTOR_NORMALIZED);
        compute_rect_size();
    }
    else {
        const double new_pixel_res = pixel_scale / ZOOM_FACTOR_NORMALIZED;
        if (new_pixel_res > Constants::Graphics::PIXEL_RES_RANGE.second) {
            Log::warning("Reached min zoom, cannot zoom out");
            return;
        }
        pixel_scale = new_pixel_res;
        compute_rect_size();
        rect.position -= sf::Vector2<double>(cursor_pos.componentWiseDiv(window_res))
                                 .componentWiseMul(rect.size)
                         * (1 - ZOOM_FACTOR_NORMALIZED);
    }
}

void ViewPort::resize(sf::Vector2f new_res) {
    window_res = new_res;
    compute_rect_size();
}

void ViewPort::pan(sf::Vector2f pan_pixels) {
    rect.position += sf::Vector2<double>(pan_pixels.componentWiseDiv(window_res))
                             .componentWiseMul(rect.size);
}

void ViewPort::pan_coords(sf::Vector2<double> pan_coords) {
    rect.position += pan_coords;
}

void ViewPort::center_on_coords(sf::Vector2<double> coords) {
    rect.position = coords - (rect.size / 2.0);
}

sf::Vector2<double> ViewPort::pos_on_viewport_to_coords(const sf::Vector2f& pos) const {
    const auto relative_pos = pos.componentWiseDiv(window_res);
    return rect.position + rect.size.componentWiseMul(sf::Vector2<double>(relative_pos));
}

sf::Vector2f ViewPort::get_window_res() const {
    return window_res;
}

sf::Rect<double> ViewPort::get_rect() const {
    return rect;
}

// The view axis meets the window at its top-left corner, whose world x and y are the eye's: a
// position's window coordinates are its x and y less the corner's, times the pixels per metre
Projection ViewPort::projection() const {
    return {.kind = Projection::Kind::ORTHOGRAPHIC, .eye = {rect.position.x, rect.position.y, 0.0},
            .right = {1.0, 0.0, 0.0}, .down = {0.0, 1.0, 0.0}, .forward = {0.0, 0.0, 1.0},
            .scale = pixels_per_meter, .axis_px = {0.0, 0.0}, .near_m = 0.0,
            .reference_scale = pixels_per_meter};
}
