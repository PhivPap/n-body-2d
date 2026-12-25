#pragma once

#include <cstdint>
#include <optional>

#include "Body/Body.hpp"
#include "Graphics/Scene.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Options/Options.hpp"
#include "SFML/Graphics/Rect.hpp"
#include "SFML/System/Vector2.hpp"


// What the mouse picks of the scene in the window: the body under the cursor, and what the right
// button selects, a body by a click or those in a box
class Picker {
public:
    Picker(const Bodies& bodies, const Scene& scene, const NamedBodies& named_bodies,
            const Options& options);

    // The frame's cursor, in a window of `window_size`. Bodies are looked for under it while it is
    // in the window, `free` of anything else that takes the mouse, and not drawing a box.
    void move(sf::Vector2i cursor, sf::Vector2u window_size, bool free);
    void set_cursor_in_window(bool in_window);
    const std::optional<sf::Vector2f>& cursor() const;  // the frame's, while they are
    // The body under it, once the scene is projected, which gives the heaviest one near it
    void hover(std::optional<uint32_t> heaviest_near);
    const std::optional<uint32_t>& hovered() const;

    // The right button. Released within CLICK_MAX_DRAG_PX of its press, that was a click, on the
    // body drawn under the press; dragged further, a box from the press.
    struct Selection {
        std::optional<uint32_t> body{};  // the click's, if it was on one
        sf::FloatRect box{};             // else the box's bodies: none for a click on empty space
    };
    void press(sf::Vector2i position);
    void cancel();
    std::optional<Selection> release(sf::Vector2i position);  // none without a press
    std::optional<sf::FloatRect> box() const;  // from the press to the cursor, once it is a box

private:
    const Bodies& bodies;
    const Scene& scene;
    const NamedBodies& named_bodies;
    const Options& options;
    bool in_window = true;
    std::optional<sf::Vector2f> hover_cursor{};
    std::optional<uint32_t> hovered_body{};
    std::optional<sf::Vector2i> pressed_at{};
    sf::Vector2i dragged_to{};
    float farthest_px = 0.f;  // from the press

    void drag(sf::Vector2i to);
    std::optional<uint32_t> pick(sf::Vector2f point, std::optional<uint32_t> heaviest_near) const;
};
