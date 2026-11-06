#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Body/Body.hpp"
#include "SFML/Graphics.hpp"


// The id without a trailing number and one '-' or '_' before it: "ring-12" -> "ring",
// "S55" -> "S", "G1-d123" -> "G1-d", "Kepler-16b" -> "Kepler-16b", "123" -> ""
std::string_view id_group(std::string_view id);

// The id's trailing number: "ring-12" -> 12, "S055" -> 55; nullopt without one, or if it doesn't
// fit in 64 bits
std::optional<uint64_t> id_number(std::string_view id);

// The bodies grouped by id_group(), in order of first appearance: each body's group, and each
// group's name, size and whether it is a population (its bodies aren't named, see
// find_named_bodies())
struct IdGroups {
    std::vector<std::string_view> names;  // views into the bodies' ids
    std::vector<uint32_t> sizes;
    std::vector<uint8_t> population;      // 1: a population
    std::vector<uint32_t> of_body;        // group index per body
};
IdGroups group_ids(const Bodies& bodies, uint32_t max_group_size, uint32_t max_sequence_size);

// The named bodies, most massive first (ties: lower index first), at most `max_count` of them.
// A body is named unless its id numbers it in a population: its group (id_group()) has more than
// `max_group_size` members, or more than `max_sequence_size` numbered in sequence (every member
// numbered, by consecutive numbers), as generated particles are: "moonlet-0" to "moonlet-35".
// Numbers with gaps are catalogue designations, like the S-stars' "S1", "S2", "S4" ... "S175".
std::vector<uint32_t> find_named_bodies(const Bodies& bodies, uint32_t max_group_size,
        uint32_t max_sequence_size, uint32_t max_count);

// Marker diameter in pixels: base + 2 for bodies 9 or more orders of magnitude lighter than the
// heaviest named body (or massless, or without scaling), up to base + 12 for the heaviest
float marker_diameter(double mass, double max_mass, float base_px, bool scale_by_mass);

// The heaviest of the named bodies whose marker, grown by HOVER_MARGIN_PX, contains `cursor`;
// among equal masses, the one whose marker edge is nearest to it. `named` lists body indices, most
// massive first, whose markers are sized by marker_diameter() and centred on their vertices; by
// rank (or none if empty), those `hidden` behind a body drawn at its real size have none, nor do
// those whose own disc reaches as far as their marker (`disc_reach`, see NamedBodies::set_discs()).
std::optional<uint32_t> pick_marker(sf::Vector2f cursor, std::span<const uint32_t> named,
        const double* mass, const sf::VertexArray& body_vertices, float base_px,
        bool scale_by_mass, std::span<const uint8_t> hidden = {},
        std::span<const float> disc_reach = {});

// Whether a named body's marker of `diameter_px` is drawn: not `hidden` behind a body drawn at its
// real size, and wider than its own disc, which reaches `disc_reach_px` right of its centre (0
// without one)
bool marker_drawn(float diameter_px, bool hidden, float disc_reach_px);

// The order markers are drawn in, far to near, so that nearer ones cover farther ones: the ranks
// by decreasing depth (`depths`, by rank, along the view's axis), the lighter first at equal
// depths, into `order`
void depth_order(std::span<const double> depths, std::vector<uint32_t>& order);

// A label to place: the marker's centre and radius in window pixels, and the text's size with
// room for a " +" after it
struct LabelBox {
    sf::Vector2f anchor;
    float clearance_px;
    sf::Vector2f size;
};

// Where a label goes: its top-left corner (nullopt: hidden), and whether it hides other labels,
// which a " +" after it shows
struct LabelPlacement {
    std::optional<sf::Vector2f> position;
    bool more = false;
};

// The labels' placements, in the boxes' (priority) order. A label always goes `gap_px` right of
// its marker, centred on it vertically, so labels never jump around. One that would overlap a
// label placed before it is hidden, and the first label it overlaps gets a " +", which the boxes
// leave room for. Labels outside the window are skipped, others may be cut by its edges, and at
// most `max_labels` are placed.
std::vector<LabelPlacement> place_labels(std::span<const LabelBox> boxes,
        sf::Vector2f window_size, uint32_t max_labels, float gap_px);

// The named bodies of a universe: their markers, drawn above the trails and sized by mass, and
// their labels. Bodies at their real size (the renderer's discs) hide the markers and labels of
// those behind them, and their own markers give way to them once as wide, their labels right of
// them (set_discs()).
class NamedBodies {
public:
    // `groups`: group_ids() with NAMED_GROUP_MAX_SIZE and NAMED_SEQUENCE_MAX_SIZE
    NamedBodies(const Bodies& bodies, const IdGroups& groups);
    const std::vector<uint32_t>& indices() const;  // most massive first
    std::optional<uint32_t> rank(uint32_t index) const;  // a named body's position in indices()
    // A named body's marker diameter in pixels
    float marker_diameter(uint32_t index, float base_px, bool scale_by_mass) const;
    // This frame's bodies at their real size, by rank: whether a named body is hidden behind one,
    // and how far right of its centre its own disc reaches (0 without one)
    void set_discs(std::span<const uint8_t> hidden, std::span<const float> disc_reach_px);
    // The heaviest named body under `cursor` whose marker is drawn, see pick_marker()
    std::optional<uint32_t> pick(sf::Vector2f cursor, const sf::VertexArray& body_vertices,
            float base_px, bool scale_by_mass) const;
    // Far to near (depth_order()), the shown selected bodies in SELECT_COLOR. `colors` and
    // `depths`: per rank.
    void draw_markers(sf::RenderTarget& target, const sf::Shader& marker_shader,
            const sf::VertexArray& body_vertices, float base_px, bool scale_by_mass,
            std::span<const sf::Color> colors, std::span<const double> depths,
            const std::vector<uint8_t>& selection_mask, bool selection_show);
    // `selected_body`: the selection's only body, labelled first even if it isn't named
    void draw_labels(sf::RenderTarget& target, const sf::VertexArray& body_vertices,
            float base_px, bool scale_by_mass, std::optional<uint32_t> selected_body,
            const std::vector<uint8_t>& selection_mask, bool selection_show);

private:
    // A label that draw_labels() may place this frame
    struct LabelCandidate {
        uint32_t index;
        sf::Text* text;
        sf::FloatRect bounds;
        float end_x;
    };

    const Bodies& bodies;
    std::vector<uint32_t> named;                     // most massive first
    std::unordered_map<uint32_t, uint32_t> rank_of;  // body index -> position in `named`
    double max_mass = 0.0;
    std::vector<sf::Text> labels;                    // per rank
    std::vector<sf::FloatRect> label_bounds;         // local bounds, computed once
    std::vector<float> label_ends;                   // local x where the text ends, computed once
    std::vector<uint8_t> hidden;                     // per rank, see set_discs(): empty, none
    std::vector<float> disc_reach;
    sf::Text selected_label;                         // for a selected body that isn't named
    std::optional<uint32_t> selected_label_index;    // whose id it shows
    float selected_label_end = 0.f;
    sf::Text more_label;                             // " +", after a label that hides others
    float more_width = 0.f;                          // from where it starts to the end of the +
    sf::VertexArray markers{sf::PrimitiveType::Points};
    std::vector<uint32_t> marker_order;              // reused every frame
    std::vector<LabelCandidate> label_candidates;    // reused every frame
    std::vector<LabelBox> label_boxes;
};
