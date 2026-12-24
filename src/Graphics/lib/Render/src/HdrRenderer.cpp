#include "Render/HdrRenderer.hpp"

#include <GL/gl.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string_view>

#include "Constants/Constants.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/Colors.hpp"
#include "Render/FloatTarget.hpp"
#include "Render/Lighting.hpp"
#include "Render/Shader.hpp"
#include "Render/ToneMath.hpp"


namespace {
// A ramp's stops as the deposit shader takes them: linear, padded to MAX_RAMP_STOPS
std::vector<sf::Glsl::Vec3> linear_stops(std::span<const sf::Color> stops) {
    std::vector<sf::Glsl::Vec3> linear(Constants::Graphics::MAX_RAMP_STOPS);
    std::transform(stops.begin(), stops.end(), linear.begin(), [](sf::Color color) {
        return Colors::to_linear(color);
    });
    return linear;
}

// Light adds up. Not sf::BlendAdd, which multiplies by the source's alpha: deposits have none.
const sf::BlendMode additive(sf::BlendMode::Factor::One, sf::BlendMode::Factor::One);
// Trail segments keep the brightest light: trails that cross don't add up
const sf::BlendMode brightest(sf::BlendMode::Factor::One, sf::BlendMode::Factor::One,
        sf::BlendMode::Equation::Max);
// The tone-mapped image over the window, as much as its alpha covers it, keeping the window's alpha
const sf::BlendMode over(sf::BlendMode::Factor::One, sf::BlendMode::Factor::OneMinusSrcAlpha,
        sf::BlendMode::Equation::Add, sf::BlendMode::Factor::Zero, sf::BlendMode::Factor::One,
        sf::BlendMode::Equation::Add);

// `shader` drawn without blending
sf::RenderStates replacing(const sf::Shader& shader) {
    sf::RenderStates states(sf::BlendNone);
    states.shader = &shader;
    return states;
}

// write_velocities()'s speeds. No sf::Vector3::length() in these loops: it isn't inline, and
// unless LTO inlines it, the loop calls it for every body (scalar: 3.7 ms at 1M bodies).
void fill_speeds(const sf::Vector3<double>* velocities, sf::Vector3<double> reference,
        sf::Vertex* vertices, uint64_t n) {
    for (uint64_t i = 0; i < n; i++) {
        const sf::Vector3<double> v = velocities[i] - reference;
        vertices[i].texCoords.x = static_cast<float>(std::sqrt(v.dot(v)));
    }
}

// write_velocities()'s velocities along the lines of sight of a projection of kind K, from its
// origin only FROM_ORIGIN (see Projection::origin)
template <Projection::Kind K, bool FROM_ORIGIN>
void fill_receding(const Projection& projection, const sf::Vector3<double>* positions,
        const sf::Vector3<double>* velocities, sf::Vector3<double> reference,
        sf::Vertex* vertices, uint64_t n) {
    const sf::Vector3<double> origin = projection.origin, eye = projection.eye,
                              forward = projection.forward;
    for (uint64_t i = 0; i < n; i++) {
        const sf::Vector3<double> v = velocities[i] - reference;
        double receding = v.dot(forward);
        if constexpr (K == Projection::Kind::PERSPECTIVE) {  // Projection::line_of_sight()
            const sf::Vector3<double> offset =
                    FROM_ORIGIN ? (positions[i] - origin) - eye : positions[i] - eye;
            receding = v.dot(offset)
                       / std::sqrt(std::max(offset.dot(offset),
                               std::numeric_limits<double>::min()));
        }
        vertices[i].texCoords.y = static_cast<float>(receding);
    }
}
}  // namespace


void write_velocities(sf::VertexArray& bodies, const Projection& projection,
        const sf::Vector3<double>* positions, const sf::Vector3<double>* velocities,
        sf::Vector3<double> reference, bool line_of_sight) {
    using Kind = Projection::Kind;
    const uint64_t n = bodies.getVertexCount();
    if (n == 0) {
        return;
    }
    if (!line_of_sight) {
        fill_speeds(velocities, reference, &bodies[0], n);
    }
    else if (projection.kind == Kind::ORTHOGRAPHIC) {
        fill_receding<Kind::ORTHOGRAPHIC, false>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
    else if (projection.origin != sf::Vector3<double>()) {
        fill_receding<Kind::PERSPECTIVE, true>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
    else {
        fill_receding<Kind::PERSPECTIVE, false>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
}


void append_trail_segments(const sf::VertexArray& bodies,
        const std::array<uint8_t, 256>& group_visible, std::vector<sf::Vector2f>& previous,
        sf::VertexArray& segments) {
    using namespace Constants::Graphics;
    assert(previous.size() == bodies.getVertexCount());
    // NaN and infinities fail too
    const auto guarded = [](sf::Vector2f pos) {
        return std::abs(pos.x) <= SEGMENT_GUARD_PX && std::abs(pos.y) <= SEGMENT_GUARD_PX;
    };
    for (size_t i = 0; i < previous.size(); i++) {
        const sf::Vertex& vertex = bodies[i];
        const sf::Vector2f from = previous[i];
        previous[i] = vertex.position;
        const float length_squared = (vertex.position - from).lengthSquared();
        if (group_visible[BodyVertex::group(vertex)] && !BodyVertex::sized(vertex) && guarded(from)
                && guarded(vertex.position) && length_squared >= SEGMENT_MIN_PX * SEGMENT_MIN_PX
                && length_squared <= SEGMENT_MAX_PX * SEGMENT_MAX_PX) {
            segments.append({from, vertex.color, vertex.texCoords});
            segments.append(vertex);
        }
    }
}


std::optional<float> velocity_quantile(const sf::VertexArray& bodies,
        const std::vector<uint8_t>& group_visible, sf::Vector2f window_size, bool line_of_sight,
        std::vector<float>& samples) {
    using namespace Constants::Graphics;
    const uint64_t n = bodies.getVertexCount();
    const uint64_t count = std::min<uint64_t>(n, VELOCITY_SCALE_SAMPLES);
    samples.clear();
    for (uint64_t k = 0; k < count; k++) {
        const sf::Vertex& vertex = bodies[k * n / count];
        const sf::Vector2f pos = vertex.position;
        if (group_visible[BodyVertex::group(vertex)] && pos.x >= 0.f && pos.y >= 0.f
                && pos.x < window_size.x && pos.y < window_size.y) {
            const float v = std::abs(line_of_sight ? vertex.texCoords.y : vertex.texCoords.x);
            if (std::isfinite(v)) {
                samples.push_back(v);
            }
        }
    }
    // Systems of fewer bodies (three suns) need all of them
    if (samples.empty() || samples.size() < std::min<uint64_t>(count, VELOCITY_SCALE_MIN_SAMPLES)) {
        return std::nullopt;
    }
    return ToneMath::quantile(samples, VELOCITY_SCALE_QUANTILE);
}


HdrRenderer::HdrRenderer(sf::Vector2u size) {
    using namespace Constants::Graphics;
    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_POINT_SPRITE);  // gl_PointCoord is undefined without it (compatibility profile)
    using Names = std::vector<std::string_view>;
    // The deposit, segment and world shaders: plain, VELOCITY, DISCS and both
    const auto load_light = [](std::array<sf::Shader*, 4> shaders, const Names& files,
                                    const Names& kind) {
        for (size_t k = 0; k < shaders.size(); k++) {
            Names defines = kind;
            if (k % 2) {
                defines.push_back("VELOCITY");
            }
            if (k >= 2) {
                defines.push_back("DISCS");
            }
            *shaders[k] = load_shader(files, defines);
        }
    };
    const Names segment_files = {"deposit.vert", "segment.geom", "segment.frag"};
    load_light({&deposit_shader, &velocity_deposit_shader, &occluded_deposit_shader,
                       &occluded_velocity_deposit_shader},
            {"deposit.vert", "deposit.frag"}, {});
    load_light({&segment_shader, &velocity_segment_shader, &occluded_segment_shader,
                       &occluded_velocity_segment_shader},
            segment_files, {});
    load_light({&world_shader, &velocity_world_shader, &occluded_world_shader,
                       &occluded_velocity_world_shader},
            segment_files, {"WORLD"});
    const Names disc_files = {"deposit.vert", "disc.frag"};
    disc_shader = load_shader(disc_files, {"DISC"});
    velocity_disc_shader = load_shader(disc_files, {"DISC", "VELOCITY"});
    disc_depth_shader = load_shader(disc_files, {"DISC", "DISC_DEPTH"});
    trail_shader = load_shader({"trail.frag"});
    // The exposure's shaders: the blocks' light, but for a lit scene's stars (UNMETERED), with
    // the light on discs (DISCS), and both; the histogram and the white point, of all the light
    // and with the discs' own (DISCS)
    reduce_shaders = {load_shader({"reduce.frag"}), load_shader({"reduce.frag"}, {"UNMETERED"}),
            load_shader({"reduce.frag"}, {"DISCS"}),
            load_shader({"reduce.frag"}, {"UNMETERED", "DISCS"})};
    const Names histogram_files = {"histogram_window.glsl", "histogram.vert", "histogram.frag"};
    histogram_shaders = {load_shader(histogram_files), load_shader(histogram_files, {"DISCS"})};
    const Names white_files = {"histogram_window.glsl", "white.frag"};
    white_shaders = {load_shader(white_files), load_shader(white_files, {"DISCS"})};
    tonemap_shaders = {load_shader({"tonemap.frag"}), load_shader({"tonemap.frag"}, {"WORLD"}),
            load_shader({"tonemap.frag"}, {"DISCS"}),
            load_shader({"tonemap.frag"}, {"WORLD", "DISCS"})};
    bloom_prefilter_shader = load_shader({"bloom_prefilter.frag"});
    bloom_down_shader = load_shader({"bloom_down.frag"});
    bloom_up_shader = load_shader({"bloom_up.frag"});
    line_shader = load_shader({"line.vert", "line.frag"});
    if (!segment_buffer.create(2)) {  // grows with the segments
        throw std::runtime_error("Failed to create the trail segments' buffer");
    }
    resize_float_target(histogram, {EXPOSURE_HISTOGRAM_BINS, 1});
    for (sf::RenderTexture& target : exposure) {
        resize_float_target(target, {1, 1});
    }
    resize(size);

    set_groups({});
    const sf::Glsl::Vec3 select_color = Colors::unit_luminance(Colors::to_linear(SELECT_COLOR));
    for (sf::Shader* shader : light_shaders()) {
        if (shader != &disc_shader && shader != &velocity_disc_shader
                && shader != &disc_depth_shader) {  // discs keep their colours
            shader->setUniform("select_color", select_color);
        }
    }
    const auto speed_stops = linear_stops(SPEED_STOPS);
    const auto doppler_stops = linear_stops(DOPPLER_STOPS);
    for (sf::Shader* shader : {&velocity_deposit_shader, &occluded_velocity_deposit_shader,
                 &velocity_segment_shader, &occluded_velocity_segment_shader,
                 &velocity_world_shader, &occluded_velocity_world_shader, &velocity_disc_shader}) {
        shader->setUniformArray("speed_stops", speed_stops.data(), speed_stops.size());
        shader->setUniform("speed_stop_count", static_cast<int>(std::size(SPEED_STOPS)));
        shader->setUniformArray("doppler_stops", doppler_stops.data(), doppler_stops.size());
        shader->setUniform("doppler_stop_count", static_cast<int>(std::size(DOPPLER_STOPS)));
    }
    trail_shader.setUniform("trails", sf::Shader::CurrentTexture);
    trail_shader.setUniform("deposits", deposits.getTexture());
    trail_shader.setUniform("swept", swept.getTexture());
    for (sf::Shader* shader : {&occluded_deposit_shader, &occluded_velocity_deposit_shader,
                 &occluded_segment_shader, &occluded_velocity_segment_shader,
                 &occluded_world_shader, &occluded_velocity_world_shader, &disc_shader,
                 &velocity_disc_shader}) {
        shader->setUniform("nearest", nearest_discs.getTexture());
    }
    for (sf::Shader* shader : {&disc_shader, &velocity_disc_shader, &disc_depth_shader}) {
        shader->setUniform("disc_data", disc_data);
    }
    set_rings(std::vector<float>(4 * RING_BINS));
    for (sf::Shader* shader : {&disc_shader, &velocity_disc_shader}) {
        shader->setUniform("rings", ring_data);
    }
    for (sf::Shader* shader : {&reduce_shaders[2], &reduce_shaders[3], &line_shader}) {
        shader->setUniform("nearest", nearest_discs.getTexture());
    }
    for (size_t k = 0; k < histogram_shaders.size(); k++) {
        histogram_shaders[k].setUniform("blocks", blocks.getTexture());
        white_shaders[k].setUniform("histogram", histogram.getTexture());
        white_shaders[k].setUniform("rescale", 1.f);
        for (sf::Shader* shader : {&histogram_shaders[k], &white_shaders[k]}) {
            shader->setUniform("shift", 0.f);
        }
    }
    std::vector<sf::Glsl::Vec3> density_stops;
    for (const sf::Color color : DENSITY_STOPS) {
        density_stops.emplace_back(color.r / 255.f, color.g / 255.f, color.b / 255.f);
    }
    // The grid's display level: its lines' grey over the black background
    const float grid_level =
            GRID_COLOR.a / 255.f * std::max({GRID_COLOR.r, GRID_COLOR.g, GRID_COLOR.b}) / 255.f;
    for (size_t k = 0; k < tonemap_shaders.size(); k++) {
        sf::Shader* shader = &tonemap_shaders[k];
        if (k % 2) {
            shader->setUniform("sized", swept.getTexture());
            shader->setUniform("world_trails", world_trails.getTexture());
        }
        if (k >= 2) {
            shader->setUniform("nearest", nearest_discs.getTexture());
        }
        shader->setUniform("image", sf::Shader::CurrentTexture);
        shader->setUniform("highlights", deposits.getTexture());
        shader->setUniform("select_color", sf::Glsl::Vec3(SELECT_COLOR.r / 255.f,
                                                   SELECT_COLOR.g / 255.f, SELECT_COLOR.b / 255.f));
        shader->setUniform("desaturation", HIGHLIGHT_DESATURATION);
        shader->setUniformArray("density_stops", density_stops.data(), density_stops.size());
        shader->setUniform("bloom_image", bloom_levels[0].getTexture());
        shader->setUniform("bloom_strength", BLOOM_STRENGTH);
        shader->setUniform("grid_level", grid_level);
    }
    bloom_prefilter_shader.setUniform("threshold", BLOOM_THRESHOLD);
    bloom_prefilter_shader.setUniform("cap", BLOOM_CAP);
    bloom_prefilter_shader.setUniform("knee", BLOOM_KNEE);
}

void HdrRenderer::resize(sf::Vector2u size) {
    using Constants::Graphics::EXPOSURE_BLOCK_PX;
    if (size.x == 0 || size.y == 0) {
        return;
    }
    resize_float_target(deposits, size);
    resize_float_target(swept, size);
    for (sf::RenderTexture& target : trails) {
        resize_float_target(target, size);
    }
    resize_float_target(world_trails, size, 24);
    // SFML sets a target's GL states anew at its first draw, which would turn off the depth test
    // that draw_world_trails() enables: set them now
    world_trails.resetGLStates();
    const sf::Vector2u block_count((size.x + EXPOSURE_BLOCK_PX - 1) / EXPOSURE_BLOCK_PX,
            (size.y + EXPOSURE_BLOCK_PX - 1) / EXPOSURE_BLOCK_PX);
    resize_float_target(blocks, block_count);
    block_points.resize(block_count.x * block_count.y);
    sf::Vector2u level_size = size;
    for (sf::RenderTexture& level : bloom_levels) {
        level_size = {(level_size.x + 1) / 2, (level_size.y + 1) / 2};
        resize_float_target(level, level_size);
        level.setSmooth(true);  // sampled bilinearly
    }
    reset_trails();
    snap_exposure = true;
    discs_shown = false;  // nearest_discs is of the old size until discs are drawn again
}

void HdrRenderer::reset_trails() {
    trails_cleared = true;
}

void HdrRenderer::set_groups(std::span<const RenderGroup> groups) {
    const std::vector<sf::Glsl::Vec4> table = style_table(groups);
    for (sf::Shader* shader : light_shaders()) {
        shader->setUniformArray("group_style", table.data(), table.size());
    }
    for (size_t k = 0; k < group_drawn.size(); k++) {
        group_drawn[k] = k < groups.size() && groups[k].visible && groups[k].brightness > 0.f;
    }
}

// The bodies without a radius first, whose light the phosphor keeps, from `deposits` while it holds
// theirs alone; then those with one, whose trails are the world trails
void HdrRenderer::render(const sf::VertexArray& bodies, const Frame& frame,
        const sf::VertexArray& world_segments, const Disc::Batch& discs) {
    using ColorMode = Config::Graphics::ColorMode;
    using namespace Constants::Graphics;
    const float ev_scale = static_cast<float>(std::exp2(frame.exposure_ev));
    const bool velocities =
            frame.color_mode == ColorMode::SPEED || frame.color_mode == ColorMode::DOPPLER;
    const bool occluded = discs.size() > 0;
    sf::Shader& point_shader = occluded ? velocities ? occluded_velocity_deposit_shader
                                                     : occluded_deposit_shader
                               : velocities ? velocity_deposit_shader
                                            : deposit_shader;
    sf::Shader& line_shader = occluded ? velocities ? occluded_velocity_segment_shader
                                                    : occluded_segment_shader
                              : velocities ? velocity_segment_shader
                                           : segment_shader;
    sf::Shader& light_disc_shader = velocities ? velocity_disc_shader : disc_shader;
    update_segments(bodies, frame);
    trail_shader.setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    // A tent of 2x2 pixels for bodies 1 px wide, else a disc
    const bool tent = frame.body_diameter_px <= 1;
    for (sf::Shader* s : {&point_shader, &line_shader}) {
        s->setUniform("color_mode", static_cast<int>(frame.color_mode));
        if (velocities) {
            s->setUniform("velocity_scale",
                    std::max(frame.velocity_scale, static_cast<float>(VELOCITY_SCALE_MIN)));
        }
        s->setUniform("kernel", tent ? 1 : 2);
        s->setUniform("body_diameter", static_cast<float>(frame.body_diameter_px));
        s->setUniform("depth_cue", frame.depth_cue);
    }
    if (occluded) {
        upload_discs(discs);
        draw_disc_depths(discs);
        light_disc_shader.setUniform("color_mode", static_cast<int>(frame.color_mode));
        if (velocities) {
            light_disc_shader.setUniform("velocity_scale",
                    std::max(frame.velocity_scale, static_cast<float>(VELOCITY_SCALE_MIN)));
        }
        light_disc_shader.setUniform("depth_cue", frame.depth_cue);
        if (frame.light_count > 0) {
            light_disc_shader.setUniform("light_count", frame.light_count);
            light_disc_shader.setUniformArray("lights", frame.lights.data(), frame.lights.size());
        }
    }
    sf::RenderStates point_states(additive), disc_states(additive);
    point_states.shader = &point_shader;
    disc_states.shader = &light_disc_shader;
    deposits.clear(sf::Color::Transparent);
    deposits.draw(bodies, point_states);
    deposits.display();

    image = &deposits;
    const bool trailing = frame.trails_fade_s > 0.0;
    if (trailing) {
        swept.clear(sf::Color::Transparent);
        if (segments.getVertexCount() > 0) {
            line_shader.setUniform("target_size",
                    sf::Glsl::Vec2(sf::Vector2f(deposits.getSize())));
            sf::RenderStates segment_states(brightest);
            segment_states.shader = &line_shader;
            swept.draw(segment_buffer, 0, segments.getVertexCount(), segment_states);
        }
        swept.display();
        draw_trails(frame, ev_scale);
    }
    else {
        trails_shown = false;
    }

    const bool sized = occluded || discs.points.getVertexCount() > 0;
    const auto draw_sized = [&](sf::RenderTexture& target) {
        if (occluded) {
            target.draw(discs.quads, disc_states);
        }
        target.draw(discs.points, point_states);
        target.display();
    };
    if (sized) {
        draw_sized(deposits);
    }
    // This frame's light, trails aside, sets the exposure and glows: both sample it smoothly, the
    // other passes 1:1
    deposits.setSmooth(true);
    measure_exposure(frame, occluded);
    const float locked_white = frame.locked_white.value_or(0.f);
    if (frame.bloom) {
        draw_bloom(locked_white, ev_scale);
    }
    deposits.setSmooth(false);

    // The light of the bodies with a radius alone, which the tonemap adds to the phosphor's, in the
    // segments' buffer, which the phosphor is done with; and the world trails
    const bool world = trailing && (sized || world_segments.getVertexCount() > 0);
    if (world) {
        swept.clear(sf::Color::Transparent);
        draw_sized(swept);
        draw_world_trails(world_segments, frame, ev_scale, occluded);
    }
    // The tonemap with world trails only while they show, with discs while they do: the others
    // are as they were without them
    tonemap = &tonemap_shaders[(world ? 1 : 0) + (occluded ? 2 : 0)];
    tonemap->setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    tonemap->setUniform("trails", image != &deposits);
    tonemap->setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    tonemap->setUniform("bloom", frame.bloom);
    tonemap->setUniform("exposure", exposure[exposure_index].getTexture());
    tonemap->setUniform("locked_white", locked_white);
    tonemap->setUniform("ev_scale", ev_scale);
    tonemap->setUniform("density", frame.color_mode == ColorMode::DENSITY);
    tonemap->setUniform("frame", static_cast<float>(frame_count++ % 1024));
    discs_shown = occluded;
}

const sf::Texture* HdrRenderer::disc_cover() const {
    return discs_shown ? &nearest_discs.getTexture() : nullptr;
}

void HdrRenderer::present(sf::RenderTarget& window) {
    if (!tonemap) {
        return;  // no frame rendered yet
    }
    sf::RenderStates tonemap_states(over);
    tonemap_states.shader = tonemap;
    window.draw(sf::Sprite(image->getTexture()), tonemap_states);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame, const sf::VertexArray& world_segments, const Disc::Batch& discs) {
    render(bodies, frame, world_segments, discs);
    present(window);
}

// Without discs in the frame, plain lines: nothing hides them
void HdrRenderer::draw_lines(sf::RenderTarget& window, const sf::VertexArray& lines,
        const Projection& projection) {
    if (lines.getVertexCount() == 0) {
        return;
    }
    if (!discs_shown) {
        window.draw(lines);
        return;
    }
    line_shader.setUniform("view",
            sf::Glsl::Vec4(static_cast<float>(projection.axis_px.x),
                    static_cast<float>(projection.axis_px.y),
                    static_cast<float>(projection.scale),
                    projection.kind == Projection::Kind::ORTHOGRAPHIC ? 1.f : 0.f));
    sf::RenderStates states;
    states.shader = &line_shader;
    window.draw(lines, states);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame, const sf::VertexArray& world_segments) {
    static const Disc::Batch none;
    draw(window, bodies, frame, world_segments, none);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame) {
    static const sf::VertexArray none;
    draw(window, bodies, frame, none);
}

// The discs' data for their shaders, a row each: their Disc::Batch::data, then their shadows, if
// the batch has them (a lit scene's)
void HdrRenderer::upload_discs(const Disc::Batch& discs) {
    static_assert(sizeof(sf::Glsl::Vec4) == 4 * sizeof(float));
    const bool shadows = discs.shadows.size() == size_t{discs.size()} * Shadow::DISC_TEXELS;
    disc_texels.clear();
    for (uint32_t k = 0; k < discs.size(); k++) {
        const auto first = discs.data.begin() + k * Disc::DATA_TEXELS;
        disc_texels.insert(disc_texels.end(), first, first + Disc::DATA_TEXELS);
        if (shadows) {
            const auto shadow = discs.shadows.begin() + k * Shadow::DISC_TEXELS;
            disc_texels.insert(disc_texels.end(), shadow, shadow + Shadow::DISC_TEXELS);
        }
    }
    write_float_texture(disc_data,
            {Disc::DATA_TEXELS + (shadows ? Shadow::DISC_TEXELS : 0), discs.size()},
            &disc_texels[0].x);
}

void HdrRenderer::set_rings(std::span<const float> covered) {
    using Constants::Graphics::RING_BINS;
    write_float_texture(ring_data,
            {RING_BINS, static_cast<unsigned int>(covered.size() / (4 * RING_BINS))},
            covered.data());
}

// The nearest disc of each pixel: its depth's log2, its coverage and its index, by a depth test,
// raw GL that SFML's state cache doesn't track. The target is made with the first discs, in the
// deposits' size.
void HdrRenderer::draw_disc_depths(const Disc::Batch& discs) {
    if (nearest_discs.getSize() != deposits.getSize()) {
        resize_float_target(nearest_discs, deposits.getSize(), 24);
        // SFML sets a target's GL states anew at its first draw, which would turn off the depth
        // test: set them now
        nearest_discs.resetGLStates();
    }
    nearest_discs.clear(sf::Color::Transparent);  // and its framebuffer bound
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    nearest_discs.draw(discs.quads, replacing(disc_depth_shader));
    glDisable(GL_DEPTH_TEST);
    nearest_discs.display();
}

// The world trails' segments, as the trails show them, newest first: each in front of older light
// where it half covers a pixel (see the segment shader), by a depth test, raw GL that SFML's state
// cache doesn't track
void HdrRenderer::draw_world_trails(const sf::VertexArray& world_segments, const Frame& frame,
        float ev_scale, bool discs) {
    using ColorMode = Config::Graphics::ColorMode;
    using namespace Constants::Graphics;
    const bool velocities =
            frame.color_mode == ColorMode::SPEED || frame.color_mode == ColorMode::DOPPLER;
    sf::Shader& shader = discs ? velocities ? occluded_velocity_world_shader : occluded_world_shader
                         : velocities ? velocity_world_shader
                                      : world_shader;
    shader.setUniform("color_mode", static_cast<int>(frame.color_mode));
    if (velocities) {
        shader.setUniform("velocity_scale",
                std::max(frame.velocity_scale, static_cast<float>(VELOCITY_SCALE_MIN)));
    }
    shader.setUniform("depth_cue", frame.depth_cue);
    shader.setUniform("target_size", sf::Glsl::Vec2(sf::Vector2f(deposits.getSize())));
    shader.setUniform("exposure", exposure[exposure_index].getTexture());
    shader.setUniform("locked_white", frame.locked_white.value_or(0.f));
    shader.setUniform("ev_scale", ev_scale);
    shader.setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    shader.setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    world_trails.clear(sf::Color::Transparent);  // and its framebuffer bound
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    sf::RenderStates states(brightest);
    states.shader = &shader;
    world_trails.draw(world_segments, states);
    glDisable(GL_DEPTH_TEST);
    world_trails.display();
}

// While trails run, the segments from where the bodies were last frame: none on the first frame
// of trails, or after they were reset (the view jumped), or while paused. Uploaded before the
// frame's first pass: sent with their draw, right after the bodies', they left the GPU waiting for
// the driver's copy between the two, in the renderer's time, which cost saturn-rings (250k segments
// a frame) 3% of its simulation's steps at 100 FPS.
void HdrRenderer::update_segments(const sf::VertexArray& bodies, const Frame& frame) {
    segments.clear();
    if (frame.trails_fade_s <= 0.0 || trails_cleared) {
        previous_valid = false;
    }
    if (frame.trails_fade_s <= 0.0 || frame.paused) {
        return;
    }
    if (previous_valid && previous.size() == bodies.getVertexCount()) {
        append_trail_segments(bodies, group_drawn, previous, segments);
    }
    else {
        previous.resize(bodies.getVertexCount());
        for (size_t i = 0; i < previous.size(); i++) {
            previous[i] = bodies[i].position;
        }
    }
    previous_valid = true;
    if (segments.getVertexCount() > 0
            && !segment_buffer.update(&segments[0], segments.getVertexCount(), 0)) {
        throw std::runtime_error("Failed to upload the trail segments");
    }
}

// The previous trails, aged, taken where this frame's light or trail segments take over, see the
// trail shader. They start anew when turned on.
void HdrRenderer::draw_trails(const Frame& frame, float ev_scale) {
    sf::RenderTexture& previous = trails[trail_index];
    if (!trails_shown || trails_cleared) {
        previous.clear(sf::Color::Transparent);
        previous.display();
    }
    trails_shown = true;
    trails_cleared = false;
    trail_index = 1 - trail_index;
    sf::RenderTexture& next = trails[trail_index];
    trail_shader.setUniform("exposure", exposure[exposure_index].getTexture());
    trail_shader.setUniform("locked_white", frame.locked_white.value_or(0.f));
    trail_shader.setUniform("ev_scale", ev_scale);
    trail_shader.setUniform("frame_time",
            frame.paused ? 0.f : static_cast<float>(frame.frame_time_s));
    trail_shader.setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    next.draw(sf::Sprite(previous.getTexture()), replacing(trail_shader));
    next.display();
    image = &next;
}

// The auto white point of this frame's light, all on the GPU: the blocks' brightest light (the
// reduce shader), their histogram, then the white point, followed from the previous one, which is
// kept in absolute terms (rescaled by the gain's change: zooming alone doesn't move it). The
// histogram's bins are centred on the previous white point, so they hold it wherever the light
// goes, and what is beyond them counts at their ends: light that changed by more than half their
// range moves the white point there, and the next frame's bins with it. Nothing floors it: a disc
// near the eye spreads its light thinly over the window, reflected light is ~1e-9 of a star's, a
// body gives less the farther the camera draws back from it, and the exposure follows them down.
// The stars of a lit scene aren't metered (the unmetered circles): they overexpose, as the sun does
// in a photograph of what it lights, and so may the brightest of what they light, the blocks above
// LIT_WHITE_QUANTILE: a planet reflects a million times a small body's light, and metered to
// AUTO_WHITE_QUANTILE, a handful of planets in view left the belts and rings around them black. A
// body at its real size is a surface, though, which loses its shading overexposed: with discs the
// frame meters (Frame::disc_white_share above 0) the light on them has a histogram of its own, and
// the white point goes that share of the way up to theirs. The points of a belt behind a planet
// light a thousand times its blocks, and their brightest fiftieth held none of it. Where the white
// point jumps to the measured one, it is measured EXPOSURE_SNAP_PASSES times, each centred on the
// last, so that it is there in one frame from anywhere. Uniforms are set only when they change:
// every setUniform() syncs with NVIDIA's threaded driver.
void HdrRenderer::measure_exposure(const Frame& frame, bool discs) {
    using namespace Constants::Graphics;
    const float quantile = frame.reflected ? LIT_WHITE_QUANTILE : AUTO_WHITE_QUANTILE;
    if (quantile != white_quantile) {
        white_quantile = quantile;
        for (sf::Shader& shader : white_shaders) {
            shader.setUniform("quantile", white_quantile);
        }
    }
    const auto set_rescale = [this](double rescale) {
        for (size_t k = 0; k < white_shaders.size(); k++) {
            white_shaders[k].setUniform("rescale", static_cast<float>(rescale));
            for (sf::Shader* shader : {&histogram_shaders[k], &white_shaders[k]}) {
                shader->setUniform("shift", static_cast<float>(std::log2(rescale)));
            }
        }
    };
    const bool rescaled = frame.exposure_gain != exposure_gain;
    if (rescaled) {
        set_rescale(exposure_gain / frame.exposure_gain);
        exposure_gain = frame.exposure_gain;
    }
    // The discs' own white point only where it counts: its histogram and the white point's pass
    // are the plain ones otherwise
    const bool with_discs = discs && frame.disc_white_share > 0.f;
    if (with_discs && frame.disc_white_share != disc_share) {
        disc_share = frame.disc_white_share;
        white_shaders[1].setUniform("disc_share", disc_share);
    }
    sf::Shader& reduce = reduce_shaders[(frame.unmetered_count > 0 ? 1 : 0) + (discs ? 2 : 0)];
    reduce.setUniform("image", deposits.getTexture());
    reduce.setUniform("image_size", sf::Glsl::Ivec2(sf::Vector2i(deposits.getSize())));
    if (frame.unmetered_count > 0) {  // in the image's pixels, y up
        std::array<sf::Glsl::Vec3, Lighting::UNMETERED_MAX> circles{};
        for (int k = 0; k < frame.unmetered_count; k++) {
            const sf::Glsl::Vec3& c = frame.unmetered[k];
            circles[k] = {c.x, static_cast<float>(deposits.getSize().y) - c.y, c.z};
        }
        reduce.setUniform("unmetered_count", frame.unmetered_count);
        reduce.setUniformArray("unmetered", circles.data(), circles.size());
    }
    blocks.draw(sf::RectangleShape(sf::Vector2f(blocks.getSize())), replacing(reduce));
    blocks.display();

    sf::Shader& white_shader = white_shaders[with_discs ? 1 : 0];
    const size_t histograms = with_discs ? 2 : 1;
    for (size_t k = 0; k < histograms; k++) {
        histogram_shaders[k].setUniform("blocks_size",
                sf::Glsl::Ivec2(sf::Vector2i(blocks.getSize())));
    }
    const double adapt_s = std::chrono::duration<double>(EXPOSURE_ADAPT_TIME).count();
    white_shader.setUniform("adapt",
            static_cast<float>(1.0 - std::exp(-frame.frame_time_s / adapt_s)));
    white_shader.setUniform("snap", snap_exposure);
    const int passes = snap_exposure ? EXPOSURE_SNAP_PASSES : 1;
    for (int pass = 0; pass < passes; pass++) {
        white_shader.setUniform("previous", exposure[exposure_index].getTexture());
        histogram.clear(sf::Color::Transparent);
        for (size_t k = 0; k < histograms; k++) {
            histogram_shaders[k].setUniform("previous", exposure[exposure_index].getTexture());
            sf::RenderStates histogram_states(additive);
            histogram_states.shader = &histogram_shaders[k];
            histogram.draw(block_points, histogram_states);
        }
        histogram.display();
        exposure_index = 1 - exposure_index;
        exposure[exposure_index].draw(sf::RectangleShape({1.f, 1.f}), replacing(white_shader));
        exposure[exposure_index].display();
        if (rescaled && pass == 0) {  // the white point is in this frame's light from here on
            set_rescale(1.0);
        }
    }
    snap_exposure = false;
}

// The bloom pyramid: this frame's light above the threshold, downsampled level by level, then
// each level blurred into the next larger one, so that the first holds them all
void HdrRenderer::draw_bloom(float locked_white, float ev_scale) {
    const auto pass = [](sf::RenderTexture& target, const sf::Shader& shader,
                              const sf::BlendMode& blend) {
        sf::RenderStates states(blend);
        states.shader = &shader;
        target.draw(sf::RectangleShape(sf::Vector2f(target.getSize())), states);
        target.display();
    };
    const auto set_sizes = [](sf::Shader& shader, const sf::RenderTexture& source,
                                   const sf::RenderTexture& target) {
        const sf::Vector2f source_size(source.getSize());
        shader.setUniform("source", source.getTexture());
        shader.setUniform("texel", sf::Glsl::Vec2(1.f / source_size.x, 1.f / source_size.y));
        shader.setUniform("target_size", sf::Glsl::Vec2(sf::Vector2f(target.getSize())));
    };
    const sf::Vector2f image_size(deposits.getSize());
    bloom_prefilter_shader.setUniform("image", deposits.getTexture());
    bloom_prefilter_shader.setUniform("image_texel",
            sf::Glsl::Vec2(1.f / image_size.x, 1.f / image_size.y));
    bloom_prefilter_shader.setUniform("exposure", exposure[exposure_index].getTexture());
    bloom_prefilter_shader.setUniform("locked_white", locked_white);
    bloom_prefilter_shader.setUniform("ev_scale", ev_scale);
    pass(bloom_levels[0], bloom_prefilter_shader, sf::BlendNone);
    for (size_t k = 1; k < bloom_levels.size(); k++) {
        set_sizes(bloom_down_shader, bloom_levels[k - 1], bloom_levels[k]);
        pass(bloom_levels[k], bloom_down_shader, sf::BlendNone);
    }
    for (size_t k = bloom_levels.size() - 1; k > 0; k--) {
        set_sizes(bloom_up_shader, bloom_levels[k], bloom_levels[k - 1]);
        pass(bloom_levels[k - 1], bloom_up_shader, additive);
    }
}

std::array<sf::Shader*, 15> HdrRenderer::light_shaders() {
    return {&deposit_shader, &velocity_deposit_shader, &occluded_deposit_shader,
            &occluded_velocity_deposit_shader, &segment_shader, &velocity_segment_shader,
            &occluded_segment_shader, &occluded_velocity_segment_shader, &world_shader,
            &velocity_world_shader, &occluded_world_shader, &occluded_velocity_world_shader,
            &disc_shader, &velocity_disc_shader, &disc_depth_shader};
}

float HdrRenderer::read_white_point() {
    return read_pixels(exposure[exposure_index], {{0, 0}, {1, 1}}).at(0);
}

std::vector<float> HdrRenderer::read_image(sf::IntRect rect) {
    return read_pixels(*image, rect);
}

std::vector<float> HdrRenderer::read_bloom(sf::IntRect rect) {
    return read_pixels(bloom_levels[0], rect);
}

std::vector<float> HdrRenderer::read_world_trails(sf::IntRect rect) {
    return read_pixels(world_trails, rect);
}

std::vector<float> HdrRenderer::read_nearest_discs(sf::IntRect rect) {
    return read_pixels(nearest_discs, rect);
}
