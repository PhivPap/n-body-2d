#include "Graphics/Picker.hpp"

#include <algorithm>

#include "Constants/Constants.hpp"


Picker::Picker(const Bodies& bodies, const Scene& scene, const NamedBodies& named_bodies,
        const Options& options)
        : bodies(bodies), scene(scene), named_bodies(named_bodies), options(options) {}

void Picker::move(sf::Vector2i cursor, sf::Vector2u window_size, bool free) {
    drag(cursor);
    const bool inside = cursor.x >= 0 && cursor.y >= 0
                        && static_cast<uint32_t>(cursor.x) < window_size.x
                        && static_cast<uint32_t>(cursor.y) < window_size.y;
    hover_cursor = in_window && inside && free && !box() ? std::optional(sf::Vector2f(cursor))
                                                         : std::nullopt;
}

// XWayland may not update the cursor's position once it left the window
void Picker::set_cursor_in_window(bool in_window) {
    this->in_window = in_window;
}

const std::optional<sf::Vector2f>& Picker::cursor() const {
    return hover_cursor;
}

void Picker::hover(std::optional<uint32_t> heaviest_near) {
    hovered_body = hover_cursor ? pick(*hover_cursor, heaviest_near) : std::nullopt;
}

const std::optional<uint32_t>& Picker::hovered() const {
    return hovered_body;
}

void Picker::press(sf::Vector2i position) {
    pressed_at = dragged_to = position;
    farthest_px = 0.f;
}

void Picker::cancel() {
    pressed_at = std::nullopt;
}

// How far the cursor went from the press, which stays a click until it passes CLICK_MAX_DRAG_PX
void Picker::drag(sf::Vector2i to) {
    if (pressed_at) {
        dragged_to = to;
        farthest_px = std::max(farthest_px, sf::Vector2f(to - *pressed_at).length());
    }
}

std::optional<sf::FloatRect> Picker::box() const {
    if (!pressed_at || !(farthest_px > Constants::Graphics::CLICK_MAX_DRAG_PX)) {
        return std::nullopt;
    }
    return sf::FloatRect(sf::Vector2f(*pressed_at), sf::Vector2f(dragged_to - *pressed_at));
}

std::optional<Picker::Selection> Picker::release(sf::Vector2i position) {
    if (!pressed_at) {
        return std::nullopt;
    }
    drag(position);
    const std::optional<sf::FloatRect> dragged = box();
    const sf::Vector2f at(*pressed_at);
    pressed_at = std::nullopt;
    if (dragged) {
        return Selection{.box = *dragged};
    }
    // What the window shows under the press, which may not have been hovered: the last frame's
    // vertices, searched once
    return Selection{.body = pick(at, scene.heaviest_near(at))};
}

// The heaviest body drawn under `point`: of the named bodies whose markers it is on (those drawn),
// of the disc there, and `heaviest_near`, the heaviest body near it but behind that disc
// (Scene::heaviest_near()). A marker behind the disc there isn't what the window shows.
std::optional<uint32_t> Picker::pick(sf::Vector2f point,
        std::optional<uint32_t> heaviest_near) const {
    const std::optional<Scene::DiscHit> hit = scene.disc_at(point);
    std::optional<uint32_t> picked = named_bodies.pick(point, scene.vertices(),
            options.body_diameter_px, options.mass_sizes);
    if (picked && hit && scene.behind(*hit, *picked)) {
        picked = std::nullopt;
    }
    for (const std::optional<uint32_t> body :
            {heaviest_near, hit ? std::optional(scene.discs()[hit->disc].index) : std::nullopt}) {
        if (body && (!picked || bodies.mass(*body) > bodies.mass(*picked))) {
            picked = body;
        }
    }
    return picked;
}
