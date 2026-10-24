#pragma once

#include <optional>

#include "Camera/Projection.hpp"
#include "SFML/Graphics.hpp"
#include "SFML/System.hpp"


class ViewPort {
public:
    enum class Zoom { IN, OUT };

    ViewPort() = delete;
    ViewPort(sf::Vector2f window_res, double pixel_scale);
    void zoom(Zoom direction, sf::Vector2f cursor_pos);
    void resize(sf::Vector2f new_res);
    void pan(sf::Vector2f pan_pixels);
    void pan_coords(sf::Vector2<double> pan_coords);
    void center_on_coords(sf::Vector2<double> coords);
    sf::Vector2<double> pos_on_viewport_to_coords(const sf::Vector2f& pos) const;
    sf::Vector2f get_window_res() const;
    sf::Rect<double> get_rect() const;
    // The x-y plane seen from -z, world +y down the window: orthographic, looking along +z
    Projection projection() const;

private:
    sf::Vector2f window_res;
    double pixel_scale;
    double pixels_per_meter;  // 1 / pixel_scale, the projection's scale
    sf::Rect<double> rect;

    void init_rect();
    void compute_rect_size();
};
