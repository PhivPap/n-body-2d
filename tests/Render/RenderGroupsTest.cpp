#include <algorithm>
#include <string>
#include <vector>

#include "Constants/Constants.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Render/Colors.hpp"
#include "Render/Lighting.hpp"
#include "Render/RenderGroups.hpp"
#include "RenderTest.hpp"

using Style = Config::Graphics::GroupStyle;


namespace {
// Bodies with these ids, of unit mass at the origin, at rest
Bodies make_bodies(std::vector<std::string> ids) {
    const size_t n = ids.size();
    return Bodies(std::move(ids), std::vector<double>(n, 1.0), std::vector<Vector>(n),
            std::vector<Vector>(n));
}

// `count` ids `prefix` + number appended
void add_numbered(std::vector<std::string>& ids, const std::string& prefix, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        ids.push_back(prefix + std::to_string(i));
    }
}

RenderGroups make_groups(const Bodies& bodies, const RenderGroups::Styles& styles = {}) {
    using namespace Constants::Graphics;
    return RenderGroups(bodies, group_ids(bodies, NAMED_GROUP_MAX_SIZE, NAMED_SEQUENCE_MAX_SIZE),
            styles);
}

Style style(sf::Color color, float brightness = 1.f) {
    return {.color_str = "", .color = color, .brightness = brightness};
}

void test_render_groups() {
    using namespace Constants::Graphics;
    std::vector<std::string> ids = {"Sun", "Earth"};
    add_numbered(ids, "c-", 100);
    add_numbered(ids, "a-", 200);
    add_numbered(ids, "b-", 100);
    add_numbered(ids, "moonlet-", 36);  // numbered in sequence: a population
    const Bodies bodies = make_bodies(ids);
    {
        // Largest first, then by name, coloured by row; everything else is "Named"
        const RenderGroups groups = make_groups(bodies);
        const auto& table = groups.groups();
        CHECK(groups.legend() == std::vector<uint32_t>({0, 1, 2, 3}));
        CHECK(table.size() == 5);
        CHECK(table[0].name == "a" && table[1].name == "b" && table[2].name == "c");
        CHECK(table[3].name == "moonlet" && table[4].name == "Named");
        CHECK(table[0].count == 200 && table[1].count == 100 && table[3].count == 36);
        CHECK(table[4].count == 2 && !table[4].in_legend && table[0].in_legend);
        for (uint32_t k = 0; k < 4; k++) {
            CHECK(table[k].color == GROUP_PALETTE[k] && table[k].brightness == 1.f);
        }
        CHECK(table[4].color == NAMED_BODY_COLOR);
        CHECK(groups.of_body()[0] == 4 && groups.of_body()[1] == 4);
        CHECK(groups.of_body()[2] == 2 && groups.of_body()[102] == 0 && groups.of_body()[302] == 1);
        CHECK(groups.of_body()[402] == 3);
        CHECK(groups.unmatched_styles().empty());
        CHECK(groups.visibility() == std::vector<uint8_t>(5, 1));
    }
    {
        // A styled row keeps its palette slot; an exact id beats its population's style; styles
        // of named bodies get groups of their own, in order of first appearance
        const RenderGroups::Styles styles = {{"b", style(sf::Color::Red, 0.5f)},
                {"a-7", style(sf::Color::Blue)}, {"Earth", style(sf::Color::Green, 2.f)},
                {"Sun", style(sf::Color::Yellow)}, {"Pluto", style(sf::Color::Cyan)},
                {"x-3", style(sf::Color::Cyan)}};
        const RenderGroups groups = make_groups(bodies, styles);
        const auto& table = groups.groups();
        CHECK(table.size() == 8);
        CHECK(table[1].name == "b" && table[1].color == sf::Color::Red);
        CHECK(table[1].brightness == 0.5f);
        CHECK(table[0].color == GROUP_PALETTE[0] && table[2].color == GROUP_PALETTE[2]);
        CHECK(table[5].name == "Sun" && table[6].name == "Earth" && table[7].name == "a-7");
        CHECK(table[6].color == sf::Color::Green && table[6].brightness == 2.f);
        CHECK(!table[5].in_legend && !table[7].in_legend);
        CHECK(table[0].count == 199 && table[7].count == 1 && table[4].count == 0);
        CHECK(groups.of_body()[0] == 5 && groups.of_body()[1] == 6);
        CHECK(groups.of_body()[102 + 7] == 7 && groups.of_body()[102 + 8] == 0);
        CHECK(groups.unmatched_styles() == std::vector<std::string>({"Pluto", "x-3"}));
    }
}

void test_other_group() {
    using namespace Constants::Graphics;
    std::vector<std::string> ids;
    for (uint32_t k = 0; k < 10; k++) {
        add_numbered(ids, "p" + std::to_string(k) + "_", 100 + 10 * k);
    }
    ids.push_back("Sun");
    const Bodies bodies = make_bodies(ids);
    const RenderGroups groups =
            make_groups(bodies, {{"p0", style(sf::Color::Red)}, {"p9", style(sf::Color::Blue)}});
    const auto& table = groups.groups();
    // p9 (the largest) to p2 have rows of their own, p1 and p0 are "Other", whose style is lost
    CHECK(groups.legend().size() == LEGEND_GROUPS_MAX + 1 && table.size() == 10);
    CHECK(table[0].name == "p9" && table[0].color == sf::Color::Blue);
    CHECK(table[7].name == "p2" && table[7].color == GROUP_PALETTE[7]);
    CHECK(table[8].name == "Other" && table[8].color == OTHER_GROUP_COLOR);
    CHECK(table[8].count == 100 + 110 && table[8].in_legend);
    CHECK(table[9].name == "Named" && table[9].count == 1);
    CHECK(groups.of_body()[0] == 8 && groups.of_body()[100] == 8 && groups.of_body()[210] == 7);
    CHECK(groups.unmatched_styles().empty());
}

// Styles beyond the table's room fall back to the default group
void test_group_capacity() {
    using namespace Constants::Graphics;
    std::vector<std::string> ids;
    RenderGroups::Styles styles;
    for (uint32_t k = 0; k < MAX_RENDER_GROUPS + 2; k++) {
        ids.push_back("star" + std::to_string(k) + "-1");  // each in an id group of its own
        styles.emplace(ids.back(), style(sf::Color::Red));
    }
    const Bodies bodies = make_bodies(ids);
    const RenderGroups groups = make_groups(bodies, styles);
    CHECK(groups.groups().size() == MAX_RENDER_GROUPS);
    CHECK(groups.legend().empty() && groups.groups()[0].name == "Named");
    const auto& of_body = groups.of_body();
    CHECK(of_body[0] == 1 && of_body[MAX_RENDER_GROUPS - 2] == MAX_RENDER_GROUPS - 1);
    CHECK(of_body[MAX_RENDER_GROUPS - 1] == 0 && of_body[MAX_RENDER_GROUPS] == 0);
    CHECK(groups.groups()[0].count == 3);
    CHECK(groups.unmatched_styles().empty());
}

void test_visibility() {
    std::vector<std::string> ids = {"Sun"};
    add_numbered(ids, "a-", 300);
    add_numbered(ids, "b-", 200);
    add_numbered(ids, "c-", 100);
    const Bodies bodies = make_bodies(ids);
    RenderGroups groups = make_groups(bodies, {{"c", style(sf::Color::Red, 0.f)}});
    using V = std::vector<uint8_t>;
    CHECK(groups.visibility() == V({1, 1, 0, 1}));  // brightness 0: hidden
    CHECK(groups.toggle(0) && !groups.groups()[0].visible);
    CHECK(groups.visibility() == V({0, 1, 0, 1}));
    CHECK(groups.toggle(0) && groups.visibility() == V({1, 1, 0, 1}));
    CHECK(!groups.toggle(3) && !groups.toggle(99));  // not legend rows
    CHECK(groups.solo(1) && groups.visibility() == V({0, 1, 0, 1}));
    CHECK(!groups.groups()[2].visible && groups.groups()[3].visible);
    CHECK(!groups.solo(1) && !groups.solo(5));
    CHECK(groups.show_all() && groups.visibility() == V({1, 1, 0, 1}));
    CHECK(!groups.show_all());

    // The shader's table: unit luminance, 0 brightness while hidden, zeros past the groups
    groups.toggle(1);
    const auto table = style_table(groups.groups());
    CHECK(table.size() == Constants::Graphics::MAX_RENDER_GROUPS);
    const auto luminance = [](sf::Glsl::Vec4 v) {
        return Colors::luminance({v.x, v.y, v.z});
    };
    CHECK_NEAR(luminance(table[0]), 1.0, 1e-6);
    CHECK_NEAR(luminance(table[2]), 1.0, 1e-6);
    CHECK(table[0].w == 1.f && table[1].w == 0.f && table[2].w == 0.f && table[3].w == 1.f);
    CHECK(std::all_of(table.begin() + 4, table.end(), [](sf::Glsl::Vec4 v) {
        return v.x == 0.f && v.y == 0.f && v.z == 0.f && v.w == 0.f;
    }));
}

// A group's radius and albedo scale its bodies' light: (radius / reference radius)^2, and while
// stars light the scene its albedo over the default one, which a body without one reflects by;
// times its brightness in the shader's table, nothing while hidden; groups without them, and the
// default group, as they were
void test_group_light() {
    std::vector<std::string> ids = {"Sun"};
    add_numbered(ids, "ring-", 300);
    add_numbered(ids, "dust-", 200);
    add_numbered(ids, "belt-", 100);
    const Bodies bodies = make_bodies(ids);
    Style ring = style(sf::Color::White, 0.5f);
    ring.radius_m = 2.5e4;
    ring.albedo = 0.6;
    Style dust = style(sf::Color::Red);
    dust.albedo = 0.03;
    RenderGroups groups = make_groups(bodies, {{"ring", ring}, {"dust", dust}});
    CHECK(groups.groups()[0].radius_m == 2.5e4 && groups.groups()[0].albedo == 0.6);
    CHECK(!groups.groups()[1].radius_m && groups.groups()[1].albedo == 0.03);
    CHECK(!groups.groups()[2].radius_m && !groups.groups()[2].albedo);
    const auto light = [&groups](size_t group) { return style_table(groups.groups())[group].w; };
    // Before set_light(): as styled
    CHECK(light(0) == 0.5f && light(1) == 1.f && light(2) == 1.f && light(3) == 1.f);
    // Glowing (no star, or the camera's light): the radius alone
    groups.set_light(1e5, false);
    CHECK_NEAR(light(0), 0.5 * 0.0625, 1e-7);
    CHECK(light(1) == 1.f && light(2) == 1.f && light(3) == 1.f);
    // Lit by stars: the albedo too
    groups.set_light(1e5, true);
    CHECK_NEAR(light(0), 0.5 * 0.0625 * 0.6 / Lighting::DEFAULT_ALBEDO, 1e-7);
    CHECK_NEAR(light(1), 0.03 / Lighting::DEFAULT_ALBEDO, 1e-7);
    CHECK(light(2) == 1.f && light(3) == 1.f);
    // Another reference radius, and hidden
    groups.set_light(2.5e4, false);
    CHECK(light(0) == 0.5f);
    groups.toggle(0);
    CHECK(light(0) == 0.f);
    CHECK(groups.groups()[0].light == 1.f);
}
}  // namespace


void Tests::render_groups() {
    RUN(test_render_groups);
    RUN(test_other_group);
    RUN(test_group_capacity);
    RUN(test_visibility);
    RUN(test_group_light);
}
