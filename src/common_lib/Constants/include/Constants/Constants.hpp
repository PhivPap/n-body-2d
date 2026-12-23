#pragma once

#include <bit>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <utility>

#include "SFML/Graphics/Color.hpp"
#include "SFML/System/Vector2.hpp"


template <typename T>
using Range = std::pair<T, T>;

namespace Constants {
namespace Simulation {

constexpr double G = 6.67430e-11;  // (m^3 * kg^-1 * s^-2)
constexpr double SPEED_OF_LIGHT = 299'792'458.0;  // (m/s)
// The zonal harmonics of an oblate body: J2 to J_ZONAL_DEGREE_MAX, and its tesseral harmonics
// (C_nm and S_nm of the orders m >= 1) of degrees 2 to TESSERAL_DEGREE_MAX, each below 1 in
// magnitude
constexpr uint32_t ZONAL_DEGREE_MAX = 8;
constexpr uint32_t TESSERAL_DEGREE_MAX = 8;
constexpr double HARMONIC_COEFFICIENT_MAX = 1.0;
// A body frame's prime meridian is at least this sine of an angle away from its pole: nearer, the
// longitudes it measures from are rounding
constexpr double PRIME_MERIDIAN_MIN_SINE = 1e-6;
// The tesseral coefficients of degrees 2 to TESSERAL_DEGREE_MAX: n orders for degree n
constexpr uint32_t TESSERAL_COEFFICIENTS = TESSERAL_DEGREE_MAX * (TESSERAL_DEGREE_MAX + 1) / 2 - 1;
// A body's polar moment of inertia over M R^2: (0, 1], a thin ring's being 1 and a uniform
// sphere's 0.4
constexpr double MOMENT_OF_INERTIA_MAX = 1.0;
// A body's tidal Love number k2: a fluid body's is 1.5, rigid ones' less
constexpr double LOVE_NUMBER_MAX = 1.5;
// A body's geometric albedo: Enceladus' is 1.375, the brightest in the Solar System
constexpr double ALBEDO_MAX = 2.0;
// The extra forces (relativity, harmonics, tides) are evaluated every so many steps: 1 is every
// step
constexpr Range<uint32_t> EXTRA_FORCE_INTERVAL_RANGE = {1, 1000};
// [picosecond (s), billion years (s)]
constexpr Range<double> TIMESTEP_RANGE = {1e-9, 31'556'952'000'000'000};
constexpr Range<double> SOFTENING_FACTOR_RANGE = {0.0, 0.2};
constexpr Range<uint16_t> THREADS_RANGE = {1, 256};
constexpr Range<double> THETA_RANGE = {0.0, 100.0};
// The GPU needs no tree while at most this many bodies have a mass: it sums their pulls directly
// (BarnesHutCuda::DIRECT_MASSIVE_MAX), which the hub says of such a scenario
constexpr uint32_t GPU_DIRECT_MASSIVE_MAX = 256;
constexpr auto STATS_UPDATE_TIMER = std::chrono::milliseconds(8);
constexpr uint64_t MAX_PAIRWISE_SOFTENING_COMPUTATIONS = 1'000'000;
// Smallest squared softening length (m^2), far below any resolvable separation. Keeps the pull
// between coincident bodies finite (zero) without softening.
constexpr double MIN_EPSILON_SQUARED = 1e-100;
constexpr double TIMESTEP_CHANGE_FACTOR = 1.1;

static_assert(TIMESTEP_CHANGE_FACTOR > 1.0);
static_assert(ZONAL_DEGREE_MAX >= 2 && TESSERAL_DEGREE_MAX >= 2);
}  // namespace Simulation

namespace Graphics {
constexpr Range<uint16_t> WINDOW_WIDTH_RANGE = {240, 7680};
constexpr Range<uint16_t> WINDOW_HEIGHT_RANGE = {135, 4320};
constexpr Range<uint16_t> FPS_RANGE = {1, 512};
// The camera: its distance from its target (1e-12 to 1e51 metres per pixel there at a focal length
// of 1000 px, about a 45 degree field of view in a 900 px high window), its vertical field of view
// and starting angles, how far a drag of a pixel turns it, and its near plane, a fraction of the
// distance. A wheel step dollies ZOOM_FACTOR times closer.
constexpr Range<double> CAMERA_DISTANCE_RANGE = {1e-9, 1e54};
constexpr Range<double> CAMERA_FOV_DEG_RANGE = {1.0, 120.0};
constexpr Range<double> CAMERA_YAW_DEG_RANGE = {-360.0, 360.0};
constexpr Range<double> CAMERA_PITCH_DEG_RANGE = {-90.0, 90.0};
constexpr double CAMERA_TURN_RAD_PER_PX = 0.005;
constexpr double CAMERA_NEAR_FRACTION = 1e-3;
// A camera within this angle of looking straight down or up is at a pole, where its yaw only
// turns the picture: tracking slides it there instead of turning it
constexpr double CAMERA_POLE_RAD = 1e-9;
constexpr double ZOOM_FACTOR = 1.08;
// The camera's eye is placed in world coordinates while their rounding moves what is at its
// target's depth by at most CAMERA_ROUNDING_MAX_PX, and relative to its target closer in
constexpr double CAMERA_ROUNDING_MAX_PX = 1e-3;
// Free flight (Tab) moves the camera FLIGHT_SPEED times its distance a second, FLIGHT_FAST_FACTOR
// times that with Shift, and rolls it FLIGHT_ROLL_RATE radians a second, easing towards the keys'
// velocity with the time constant FLIGHT_EASE_TIME, and stops below FLIGHT_STOP_FRACTION of its
// speed. Both roll keys level it: its roll falls to 0 as a critically damped spring's, of the
// rate FLIGHT_LEVEL_RATE a second (most of the way in 1 / FLIGHT_LEVEL_RATE s times 5). A wheel
// step makes the
// distance, and so the speed, FLIGHT_SPEED_STEP times longer or shorter about the eye, within
// CAMERA_DISTANCE_RANGE: the same limits wherever the flight started. Going to the selection
// (C, Z) takes GO_TO_TIME, eased in and out; framing it (Z) spans its bounding sphere
// across FRAME_FILL of the window's smaller side.
constexpr double FLIGHT_SPEED = 0.5;
constexpr double FLIGHT_SPEED_STEP = 1.25;
constexpr double FLIGHT_FAST_FACTOR = 5.0;
constexpr double FLIGHT_ROLL_RATE = 1.0;
constexpr double FLIGHT_LEVEL_RATE = 5.0;
constexpr auto FLIGHT_EASE_TIME = std::chrono::milliseconds(150);
constexpr double FLIGHT_STOP_FRACTION = 1e-3;
constexpr auto GO_TO_TIME = std::chrono::milliseconds(500);
constexpr double FRAME_FILL = 0.8;
// A drag of the view is taken in with the time constant DRAG_EASE_TIME, which smooths out the
// jitter of a hand's small movements, and what is left of it under DRAG_REST_PX at once
constexpr auto DRAG_EASE_TIME = std::chrono::milliseconds(25);
constexpr double DRAG_REST_PX = 0.01;
// A camera that follows or tracks bodies keeps the trails on screen while its picture moves at
// most FOLLOW_STILL_PX.first pixels in the time they take to fade, and restarts them every frame
// from .second on (in between, as it did the frame before)
constexpr Range<double> FOLLOW_STILL_PX = {1.0, 2.0};
// The reference grid: lines in the world's x-y plane at the multiples of powers of
// GRID_SPACING_FACTOR metres, which fade in from GRID_MIN_SPACING_PX apart on screen to
// GRID_FULL_SPACING_PX, in GRID_COLOR: a pixel takes GRID_LEVELS levels from the finest that fades
// in there. Lines are 1 px wide up to half their full weight, then widen to GRID_FULL_WIDTH_PX at
// it. They are drawn wherever the plane is in view, and fade out where it is seen edge-on, as
// the sine of the angle between the line of sight and the plane falls through
// GRID_EDGE_ON_SINES: towards the horizon in perspective. A pixel's finest level is within
// GRID_FINER_LEVELS finer (the corners of the widest fields of view) and GRID_COARSER_LEVELS
// coarser (towards the horizon) of the one under the eye.
constexpr double GRID_SPACING_FACTOR = 4;
constexpr float GRID_MIN_SPACING_PX = 12.f;
constexpr float GRID_FULL_SPACING_PX = 192.f;
constexpr int GRID_LEVELS = 3;
constexpr int GRID_FINER_LEVELS = 2;
constexpr int GRID_COARSER_LEVELS = 5;
constexpr float GRID_FULL_WIDTH_PX = 1.5f;
constexpr Range<float> GRID_EDGE_ON_SINES = {0.05f, 0.25f};
constexpr auto TRAILS_FADE_CHANGE_STEP = std::chrono::milliseconds(100);
constexpr uint8_t INIT_BODY_PIXEL_DIAMETER = 1;
constexpr Range<uint8_t> BODY_DIAMETER_PIXELS_RANGE = {1, 50};
constexpr sf::Color BG_COLOR(0, 0, 0, 255);
constexpr sf::Color GRID_COLOR(255, 255, 255, 80);
constexpr sf::Color SELECT_COLOR(255, 0, 0, 255);
// Selected bodies are shown in SELECT_COLOR at full brightness, over SELECT_COVERAGE_GAIN times
// their coverage of a pixel: a body 1 px wide covers at least a quarter of its brightest pixel
constexpr float SELECT_COVERAGE_GAIN = 4.f;
constexpr uint8_t FPS_CALC_BUFFER_LEN = 60;
constexpr Range<float> PANEL_UPDATE_HZ_RANGE = {0.1, 30};
// Exposure compensation of the bodies' light, and group brightness (0: drawn as hidden)
constexpr Range<double> EXPOSURE_EV_RANGE = {-10.0, 10.0};
constexpr Range<float> GROUP_BRIGHTNESS_RANGE = {0.f, 16.f};
constexpr uint16_t CONFIG_PANEL_WIDTH = 340;
constexpr uint16_t STATS_PANEL_WIDTH = 340;
constexpr uint16_t COMMANDS_PANEL_WIDTH = 370;
constexpr uint16_t INSPECTOR_PANEL_WIDTH = 540;  // fits a 3D position in km: 54 characters
constexpr auto STATS_UPDATE_TIMER = std::chrono::milliseconds(8);
// Named bodies: those whose id group (the id without a trailing number) has at most
// NAMED_GROUP_MAX_SIZE members, and at most NAMED_SEQUENCE_MAX_SIZE if they are numbered in
// sequence; only the heaviest NAMED_BODIES_MAX are kept
constexpr uint32_t NAMED_GROUP_MAX_SIZE = 64;
constexpr uint32_t NAMED_SEQUENCE_MAX_SIZE = 8;
constexpr uint32_t NAMED_BODIES_MAX = 1024;
// A named body's marker is base + MIN_EXTRA to base + MAX_EXTRA pixels wide, by log-mass over
// NAMED_MARKER_MASS_DECADES below the heaviest named body
constexpr float NAMED_MARKER_MIN_EXTRA_PX = 2.f;
constexpr float NAMED_MARKER_MAX_EXTRA_PX = 12.f;
constexpr double NAMED_MARKER_MASS_DECADES = 9.0;
constexpr sf::Color NAMED_BODY_COLOR(255, 255, 255, 255);
constexpr uint32_t LABELS_MAX = 128;
constexpr uint32_t LABEL_CHARACTER_SIZE = 13;
constexpr uint32_t LABEL_MAX_CHARS = 32;
constexpr float LABEL_GAP_PX = 4.f;      // between a label and its marker
constexpr float LABEL_SPACING_PX = 2.f;  // between labels
constexpr sf::Color LABEL_COLOR(230, 230, 230, 255);
constexpr sf::Color LABEL_OUTLINE_COLOR(0, 0, 0, 200);
// Bodies are hovered within HOVER_RADIUS_PX, or HOVER_MARGIN_PX around bigger ones and named
// bodies' markers. They are looked for in chunks of HOVER_CHUNK_SIZE: those near the cursor are
// searched again.
constexpr float HOVER_RADIUS_PX = 6.f;
constexpr float HOVER_MARGIN_PX = 3.f;
constexpr uint64_t HOVER_CHUNK_SIZE = 64;
constexpr sf::Color HOVER_COLOR(255, 220, 0, 220);
// The hovered body's ring has the corners that keep it within HOVER_RING_ERROR_PX of a circle,
// within HOVER_RING_CORNERS: around a disc hundreds of pixels wide, 30 corners show
constexpr float HOVER_RING_ERROR_PX = 0.1f;
constexpr Range<float> HOVER_RING_CORNERS = {30.f, 4096.f};
constexpr float CLICK_MAX_DRAG_PX = 3.f;
// Bodies' window positions stop OFF_SCREEN_PX out along x and y, where those the projection can't
// show (behind the near plane) go too: never drawn, hovered, selected or labelled, and too far for
// a trail segment from anywhere on screen
constexpr float OFF_SCREEN_PX = 1e7f;
constexpr auto PRIMARIES_UPDATE_TIMER = std::chrono::milliseconds(250);
constexpr float TOOLTIP_OFFSET_PX = 16.f;  // from the cursor, beyond a hovered body's reach
constexpr sf::Color ORBIT_COLOR(100, 180, 255, 220);
constexpr sf::Color NAMED_ORBIT_COLOR(190, 190, 190, 150);  // every named body's orbit (A)
constexpr float ORBIT_DASH_PX = 8.f;
constexpr float ORBIT_GAP_PX = 6.f;
// Orbits are drawn within ORBIT_TOLERANCE_PX of the projected conic: its anomaly's range is split
// in halves, skipping those that can't reach the window, into ORBIT_INITIAL_SEGMENTS pieces before
// chords are kept, then at most ORBIT_MAX_DEPTH times more, into at most ORBIT_MAX_SEGMENTS chords
// clipped to the window grown by ORBIT_CLIP_MARGIN_PX
constexpr double ORBIT_TOLERANCE_PX = 0.5;
constexpr uint32_t ORBIT_INITIAL_SEGMENTS = 64;
constexpr uint32_t ORBIT_MAX_DEPTH = 48;
constexpr uint32_t ORBIT_MAX_SEGMENTS = 16384;
constexpr double ORBIT_CLIP_MARGIN_PX = 2.0;
// Open orbits are drawn out to max(OPEN_DISTANCE_FACTOR x the distance,
// OPEN_PERIAPSIS_FACTOR x the periapsis)
constexpr double ORBIT_OPEN_DISTANCE_FACTOR = 4.0;
constexpr double ORBIT_OPEN_PERIAPSIS_FACTOR = 20.0;
constexpr float ORBIT_MIN_SIZE_PX = 2.f;
// Periapsis and apoapsis markers, labelled "Pe" and "Ap"
constexpr float APSIS_MARKER_RADIUS_PX = 3.f;
constexpr uint32_t APSIS_CHARACTER_SIZE = 12;
constexpr sf::Vector2f APSIS_LABEL_OFFSET_PX(5.f, -8.f);
// HDR rendering: the tone curve turns from linear to logarithmic around TONE_SOFTENING bodies per
// pixel (in absolute terms: Cue.hpp), at most TONE_SOFTENING_SHARE of the white point, so that it
// is logarithmic over 6 stops at least in scenes of faint light (reflected light is ~1e-9 of a
// star's; the scenarios' starting views that had 6 stops or more keep their looks), and the auto
// white point is the AUTO_WHITE_QUANTILE of the brightest light of the non-empty EXPOSURE_BLOCK_PX
// square blocks (their brightest 2x2 pixels, as one pixel would hold them: a body's light wherever
// it is on the pixels), however faint that is: AUTO_WHITE_SMALLEST only keeps it a normal float (a
// floor of a body a pixel, but while discs showed, turned three suns black all at once as the
// camera drew back, where the last of them shrank from a disc to a point). In a scene lit by stars
// it is the LIT_WHITE_QUANTILE: the brightest fiftieth of the view may overexpose, as the stars do,
// so that a few planets, which reflect a million times the light of the small bodies around them,
// don't leave belts, rings and disks black. But a body shown at its real size is a surface, whose
// shading overexposure wipes out: the white point is no lower than that of the light on such bodies
// alone (the same quantile of their blocks) once the largest of them is DISC_WHITE_RADII_PX.second
// in radius on screen, as without them up to .first (a small one may overexpose as a point does),
// and a share of the way between (the Earth 21 px in radius before the main belt, whose points
// light 660 times as many blocks, was 2^28 times overexposed). It comes from a histogram of
// EXPOSURE_HISTOGRAM_BINS bins, EXPOSURE_BINS_PER_OCTAVE per octave, centred on the last white
// point, so that it follows the light however bright or faint it gets (the cues make bodies
// millions of times brighter, a disc near the eye spreads its light thinly, reflected light is
// ~1e-9 of a star's): bins from a fixed level left the white point at their ends once the light was
// beyond them, 2^8 times fainter than a body at the camera's target. The shown white point follows
// it over EXPOSURE_ADAPT_TIME; where it jumps to it (the first frame, a resize) it is measured
// EXPOSURE_SNAP_PASSES times, each centred on the last, half the bins' range further at most.
constexpr float TONE_SOFTENING = 2.f;
constexpr float TONE_SOFTENING_SHARE = 1.f / 64.f;
constexpr float HIGHLIGHT_DESATURATION = 0.25f;  // top share of the display range blended to white
// Depth and size cues: a body's light is scaled by (d_t / max(d, d_min))^k (R / R_ref)^2, d_t the
// distance the frame's light is relative to (the camera's from its target, within
// LIGHT_DISTANCE_FACTOR_MAX times the configured one either way, which keeps the shaders' single
// precision in range at any zoom), d the body's from the eye, d_min CUE_MIN_DISTANCE_FRACTION
// of d_t or its radius, k CUE_DEPTH_EXPONENT in perspective (light falls with the square of the
// distance) and 0 in orthographic (no eye), R the radius of a body that has one and R_ref the
// reference radius. d_min is the near plane's distance: no body in view is nearer, so that a
// body's light depends on its distance from the eye alone (at 1e-2 of d_t, bodies nearer than
// that dimmed as the camera's distance grew). The shaders take (max(d, d_min) / d_t)^2 as a
// bfloat16 and the size factor's log2 in CUE_SIZE_STEPS_PER_OCTAVE steps (7 bits).
constexpr float CUE_DEPTH_EXPONENT = 2.f;
constexpr double CUE_MIN_DISTANCE_FRACTION = CAMERA_NEAR_FRACTION;
constexpr double LIGHT_DISTANCE_FACTOR_MAX = 1e6;
constexpr float CUE_SIZE_STEPS_PER_OCTAVE = 2.f;
// Bodies with a radius wider on screen than their splats are drawn at their real size, at most
// DISCS_MAX of them (the others stay points); a selected one shows a rim DISC_SELECT_RIM_PX wide
constexpr uint32_t DISCS_MAX = 1024;
constexpr float DISC_SELECT_RIM_PX = 2.f;
// Shadows, where stars light the scene (Shadow.hpp). A body drawn as a point is in the shadow of
// its host at most: the body with a radius, of the SHADOW_HOSTS_MAX heaviest, whose tides pull on
// it hardest; hosts are found again for SHADOW_REFRESH_BODIES bodies a frame. A disc takes the
// shadows of up to SHADOW_CASTERS_MAX bodies. A ring: at least RING_MEMBERS_MIN particles of a
// group with a radius (a particle's cross-section) around one host, the RINGS_MAX largest,
// measured in RING_BINS annuli, each covered by its particles' cross-sections by at most
// RING_COVERED_MAX, and one of them by RING_COVERED_MIN at least (dust casts no shadow worth its
// work); light crosses it at a cosine of at least RING_MU_MIN to its plane's normal. Its
// particles' light goes by how obliquely each one is seen while the eye is within
// RING_NEAR_RADII times the ring's outer radius of its host, and by how the ring is seen from
// farther.
constexpr uint32_t SHADOW_HOSTS_MAX = 256;
constexpr uint32_t SHADOW_REFRESH_BODIES = 256;
constexpr uint32_t SHADOW_CASTERS_MAX = 4;
constexpr uint32_t RINGS_MAX = 8;
constexpr uint32_t RING_BINS = 256;
constexpr uint32_t RING_MEMBERS_MIN = 256;
constexpr float RING_COVERED_MAX = 0.98f;
constexpr float RING_COVERED_MIN = 1e-3f;
constexpr double RING_MU_MIN = 1e-3;
constexpr double RING_NEAR_RADII = 64.0;
constexpr float AUTO_WHITE_QUANTILE = 0.999f;
constexpr float LIT_WHITE_QUANTILE = 0.98f;
constexpr float AUTO_WHITE_SMALLEST = 1e-30f;
constexpr Range<double> DISC_WHITE_RADII_PX = {4.0, 10.0};
constexpr uint32_t EXPOSURE_BLOCK_PX = 8;
constexpr uint32_t EXPOSURE_HISTOGRAM_BINS = 192;
constexpr float EXPOSURE_BINS_PER_OCTAVE = 4.f;
constexpr int EXPOSURE_SNAP_PASSES = 8;
constexpr auto EXPOSURE_ADAPT_TIME = std::chrono::milliseconds(400);
constexpr double EXPOSURE_EV_STEP = 0.5;
// The stretch lifts faint light STRETCH_FACTOR times a step (the tone curve's softening divided
// by it), while the white point stays white: STRETCH_STEPS_RANGE steps from none
constexpr Range<int> STRETCH_STEPS_RANGE = {-2, 8};
constexpr float STRETCH_FACTOR = 2.f;
// Trail segments for bodies that moved SEGMENT_MIN_PX (less is covered by the body itself) to
// SEGMENT_MAX_PX since the last frame, both ends within SEGMENT_GUARD_PX of the window's origin
constexpr float SEGMENT_MIN_PX = 1.f;
constexpr float SEGMENT_MAX_PX = 4096.f;
constexpr float SEGMENT_GUARD_PX = 1e5f;
// A trail pixel given at least TRAIL_TAKEOVER_MIN of a body's light (half covered by a body of
// brightness 1) of another colour (a channel of its hue at full brightness off by more than
// TRAIL_HUE_TOLERANCE) takes it if that body is shown at least as bright: a trail laid over
// another's replaces it, also where it partly covers pixels, while a trail overlapping itself, as
// in bends, keeps its brightest light
constexpr float TRAIL_TAKEOVER_MIN = 0.5f;
constexpr float TRAIL_HUE_TOLERANCE = 0.05f;
// World trails, which survive the camera's moves: every body's in a universe of at most
// WORLD_TRAILS_ALL_MAX bodies, else those of the bodies with a radius, the named ones and a
// selection of at most WORLD_TRAILS_SELECTION_MAX. Their positions are kept at least
// WORLD_TRAIL_SAMPLE_INTERVAL of trail time apart, WORLD_TRAIL_SAMPLES_MAX of them in all at most
// (further apart where more would be needed). A body with a radius leaves a trail as wide as it is
// on screen, up to TRAIL_WIDTH_MAX_PX (or its splat's width, if that is more): as wide as a planet
// that fills the view, it would be a band that hides what is behind it. Its trail shows from
// TRAIL_APART_PX.first px between it and the bigger body it goes round, as far apart as they can be
// on screen, and fully from .second: closer, moons only blur their planet's trail
constexpr uint32_t WORLD_TRAILS_ALL_MAX = 2048;
constexpr uint32_t WORLD_TRAILS_SELECTION_MAX = 1024;
constexpr auto WORLD_TRAIL_SAMPLE_INTERVAL = std::chrono::milliseconds(4);
constexpr uint32_t WORLD_TRAIL_SAMPLES_MAX = 1 << 18;
constexpr float TRAIL_WIDTH_MAX_PX = 6.f;
constexpr Range<double> TRAIL_APART_PX = {3.0, 8.0};
constexpr auto FRAME_TIME_MAX = std::chrono::milliseconds(250);
// Speed and Doppler colours span the VELOCITY_SCALE_QUANTILE of up to VELOCITY_SCALE_SAMPLES
// visible bodies on screen, refreshed every VELOCITY_SCALE_UPDATE_TIMER, followed over
// VELOCITY_SCALE_ADAPT_TIME
constexpr double VELOCITY_SCALE_QUANTILE = 0.95;
constexpr uint32_t VELOCITY_SCALE_SAMPLES = 4096;
constexpr uint32_t VELOCITY_SCALE_MIN_SAMPLES = 16;
constexpr auto VELOCITY_SCALE_UPDATE_TIMER = std::chrono::milliseconds(500);
constexpr auto VELOCITY_SCALE_ADAPT_TIME = std::chrono::milliseconds(1000);
constexpr double VELOCITY_SCALE_MIN = 1e-30;  // m/s
// Render groups: the legend's rows (populations, then "Other"), styled groups and the default
// group, each drawn alike. The shader's table holds MAX_RENDER_GROUPS, and the ramps up to
// MAX_RAMP_STOPS stops.
constexpr uint32_t MAX_RENDER_GROUPS = 128;
constexpr uint32_t LEGEND_GROUPS_MAX = 8;
constexpr uint32_t MAX_RAMP_STOPS = 8;
constexpr uint16_t LEGEND_PANEL_WIDTH = 340;
// Bloom: light above BLOOM_THRESHOLD of the white point (soft over BLOOM_KNEE), blurred over
// BLOOM_LEVELS halvings, added at BLOOM_STRENGTH: light the white point overexposes, as a camera's
// halation (from half of it, a lit surface at the white point glowed over itself, ~75% on top,
// flattening its brightest third)
constexpr float BLOOM_THRESHOLD = 1.f;
// The most light bloom takes from any place, over the white point: a star a lit scene doesn't
// meter is ~1e9 times it
constexpr float BLOOM_CAP = 16.f;
constexpr float BLOOM_KNEE = 0.5f;
constexpr float BLOOM_STRENGTH = 0.15f;
constexpr uint32_t BLOOM_LEVELS = 5;
// Automatic colours of the legend's groups, in this order (the dataviz palette validated for dark
// backgrounds): blue, orange, aqua, yellow, magenta, green, violet, red. More groups are "Other".
constexpr sf::Color GROUP_PALETTE[] = {{0x39, 0x87, 0xe5}, {0xd9, 0x59, 0x26}, {0x19, 0x9e, 0x70},
        {0xc9, 0x85, 0x00}, {0xd5, 0x51, 0x81}, {0x00, 0x83, 0x00}, {0x90, 0x85, 0xe9},
        {0xe6, 0x67, 0x67}};
constexpr sf::Color OTHER_GROUP_COLOR(0x89, 0x87, 0x81);
// Speed: pale (slow) to orange-red (fast); Doppler: blue (approaching), grey, red (receding);
// interpolated in linear RGB
constexpr sf::Color SPEED_STOPS[] = {{0xd9, 0xdd, 0xe5}, {0xff, 0xe0, 0x8a}, {0xff, 0xa0, 0x40},
        {0xff, 0x50, 0x30}};
constexpr sf::Color DOPPLER_STOPS[] = {{0x39, 0x87, 0xe5}, {0x8f, 0xb6, 0xee}, {0xd8, 0xd8, 0xd8},
        {0xee, 0x9a, 0x9a}, {0xe6, 0x40, 0x40}};
// Density: matplotlib's inferno at 17 even steps, interpolated in sRGB (display) values
constexpr sf::Color DENSITY_STOPS[] = {{0x00, 0x00, 0x04}, {0x0b, 0x07, 0x24},
        {0x21, 0x0c, 0x4a}, {0x3d, 0x09, 0x65}, {0x57, 0x10, 0x6e}, {0x71, 0x19, 0x6e},
        {0x8a, 0x22, 0x6a}, {0xa3, 0x2c, 0x61}, {0xbc, 0x37, 0x54}, {0xd2, 0x46, 0x44},
        {0xe4, 0x5a, 0x31}, {0xf1, 0x73, 0x1d}, {0xf9, 0x8e, 0x09}, {0xfc, 0xac, 0x11},
        {0xf9, 0xcb, 0x35}, {0xf2, 0xea, 0x69}, {0xfc, 0xff, 0xa4}};

static_assert(CAMERA_DISTANCE_RANGE.first > 0);
static_assert(CAMERA_FOV_DEG_RANGE.first > 0 && CAMERA_FOV_DEG_RANGE.second < 180);
static_assert(CAMERA_PITCH_DEG_RANGE.first >= -90 && CAMERA_PITCH_DEG_RANGE.second <= 90);
static_assert(CAMERA_TURN_RAD_PER_PX > 0);
static_assert(CAMERA_NEAR_FRACTION > 0 && CAMERA_NEAR_FRACTION < 1);
static_assert(CAMERA_POLE_RAD > 0 && CAMERA_POLE_RAD < 1e-3);
static_assert(CAMERA_ROUNDING_MAX_PX > 0);
static_assert(FLIGHT_SPEED > 0 && FLIGHT_FAST_FACTOR >= 1 && FLIGHT_EASE_TIME.count() > 0);
static_assert(FLIGHT_ROLL_RATE > 0 && FLIGHT_LEVEL_RATE > 0);
static_assert(FLIGHT_SPEED_STEP > 1);
static_assert(FLIGHT_STOP_FRACTION > 0 && FLIGHT_STOP_FRACTION < 1);
static_assert(GO_TO_TIME.count() > 0 && FRAME_FILL > 0 && FRAME_FILL <= 1);
static_assert(DRAG_EASE_TIME.count() > 0 && DRAG_REST_PX > 0);
static_assert(FOLLOW_STILL_PX.first >= 0 && FOLLOW_STILL_PX.first <= FOLLOW_STILL_PX.second);
static_assert(ZOOM_FACTOR > 1.0);
// A whole factor: a coarser level's lines are lines of every finer level
static_assert(GRID_SPACING_FACTOR >= 2.0
              && GRID_SPACING_FACTOR == static_cast<int>(GRID_SPACING_FACTOR));
static_assert(GRID_MIN_SPACING_PX > 0 && GRID_FULL_SPACING_PX > GRID_MIN_SPACING_PX);
// The coarsest level a pixel takes is at full brightness, as all coarser ones are, whose lines are
// some of its lines
static_assert([] {
    double coarsest_px = GRID_MIN_SPACING_PX;  // at least, GRID_LEVELS - 1 levels up
    for (int k = 1; k < GRID_LEVELS; k++) {
        coarsest_px *= GRID_SPACING_FACTOR;
    }
    return GRID_LEVELS >= 1 && coarsest_px >= GRID_FULL_SPACING_PX;
}());
static_assert(GRID_FINER_LEVELS >= 0 && GRID_FULL_WIDTH_PX >= 1);
static_assert(GRID_EDGE_ON_SINES.first > 0 && GRID_EDGE_ON_SINES.first < GRID_EDGE_ON_SINES.second
              && GRID_EDGE_ON_SINES.second <= 1);
// Where the plane is seen at an angle of sine s from a height h, a pixel spans 1 / s^2 times as
// much of it along the line of sight as under the eye: the levels reach where it has faded out
static_assert([] {
    double span = 1.0;
    for (int k = 0; k < GRID_COARSER_LEVELS; k++) {
        span *= GRID_SPACING_FACTOR;
    }
    return span * GRID_EDGE_ON_SINES.first * GRID_EDGE_ON_SINES.first >= 1.0;
}());
static_assert(TRAILS_FADE_CHANGE_STEP.count() > 0);
static_assert(INIT_BODY_PIXEL_DIAMETER >= BODY_DIAMETER_PIXELS_RANGE.first);
static_assert(INIT_BODY_PIXEL_DIAMETER <= BODY_DIAMETER_PIXELS_RANGE.second);
static_assert(SELECT_COVERAGE_GAIN >= 1);
static_assert(NAMED_GROUP_MAX_SIZE >= 1 && NAMED_BODIES_MAX >= 1);
static_assert(NAMED_SEQUENCE_MAX_SIZE <= NAMED_GROUP_MAX_SIZE);
static_assert(NAMED_MARKER_MIN_EXTRA_PX > 0);
static_assert(NAMED_MARKER_MIN_EXTRA_PX <= NAMED_MARKER_MAX_EXTRA_PX);
static_assert(NAMED_MARKER_MASS_DECADES > 0);
static_assert(HOVER_CHUNK_SIZE > 0);
static_assert(HOVER_RING_ERROR_PX > 0.f);
static_assert(HOVER_RING_CORNERS.first >= 3.f);
static_assert(HOVER_RING_CORNERS.first <= HOVER_RING_CORNERS.second);
static_assert(OFF_SCREEN_PX > SEGMENT_GUARD_PX);
static_assert(LABEL_MAX_CHARS > 3);  // room for the "..." of a truncated id
static_assert(ORBIT_DASH_PX > 0 && ORBIT_GAP_PX > 0);
static_assert(ORBIT_TOLERANCE_PX > 0 && ORBIT_CLIP_MARGIN_PX >= 0);
static_assert(ORBIT_INITIAL_SEGMENTS >= 4 && std::has_single_bit(ORBIT_INITIAL_SEGMENTS));
static_assert(ORBIT_MAX_SEGMENTS > 0);
static_assert(ORBIT_OPEN_DISTANCE_FACTOR > 1 && ORBIT_OPEN_PERIAPSIS_FACTOR > 1);
static_assert(EXPOSURE_EV_RANGE.first < 0 && EXPOSURE_EV_RANGE.second > 0);
static_assert(GROUP_BRIGHTNESS_RANGE.first == 0 && GROUP_BRIGHTNESS_RANGE.second > 0);
static_assert(TONE_SOFTENING > 0 && TONE_SOFTENING_SHARE > 0 && TONE_SOFTENING_SHARE < 1);
static_assert(AUTO_WHITE_SMALLEST > 0);
static_assert(TRAIL_WIDTH_MAX_PX > 0);
static_assert(TRAIL_APART_PX.first >= 0.0 && TRAIL_APART_PX.first < TRAIL_APART_PX.second);
static_assert(LIGHT_DISTANCE_FACTOR_MAX >= 1);
static_assert(CUE_DEPTH_EXPONENT > 0);
// Nearer than the near plane, bodies aren't drawn
static_assert(CUE_MIN_DISTANCE_FRACTION >= CAMERA_NEAR_FRACTION && CUE_MIN_DISTANCE_FRACTION < 1);
static_assert(CUE_SIZE_STEPS_PER_OCTAVE > 0);
// The discs' data texture, a row each, fits the 1024 texels a side GL 3.0 guarantees
static_assert(DISCS_MAX >= 1 && DISCS_MAX <= 1024 && DISC_SELECT_RIM_PX > 0);
static_assert(SHADOW_HOSTS_MAX >= 1 && SHADOW_REFRESH_BODIES >= 1 && SHADOW_CASTERS_MAX >= 1);
// A row of the rings' texture a ring, within GL 3.0's 1,024 texels
static_assert(RINGS_MAX >= 1 && RING_BINS >= 2 && RING_BINS <= 1024 && RING_MEMBERS_MIN >= 1);
static_assert(RING_COVERED_MIN > 0 && RING_COVERED_MIN < RING_COVERED_MAX && RING_COVERED_MAX < 1);
static_assert(RING_MU_MIN > 0 && RING_MU_MIN < 1 && RING_NEAR_RADII >= 1);
// Every point a shader draws fits the points' size range that llvmpipe has, 255 px
static_assert(BODY_DIAMETER_PIXELS_RANGE.second + 3 <= 255);
static_assert(HIGHLIGHT_DESATURATION > 0 && HIGHLIGHT_DESATURATION <= 1);
static_assert(AUTO_WHITE_QUANTILE > 0 && AUTO_WHITE_QUANTILE < 1);
static_assert(LIT_WHITE_QUANTILE > 0 && LIT_WHITE_QUANTILE <= AUTO_WHITE_QUANTILE);
static_assert(DISC_WHITE_RADII_PX.first > 0
              && DISC_WHITE_RADII_PX.first < DISC_WHITE_RADII_PX.second);
// The white point's shader reads the bins eight at a time. The bins span whole octaves, half
// of them either side of the last white point's octave, so that their edges stay where they are
// as it moves.
static_assert(EXPOSURE_BLOCK_PX >= 1 && EXPOSURE_HISTOGRAM_BINS >= 8
              && EXPOSURE_HISTOGRAM_BINS % 8 == 0);
static_assert(EXPOSURE_BINS_PER_OCTAVE > 0 && EXPOSURE_EV_STEP > 0
              && EXPOSURE_BINS_PER_OCTAVE == static_cast<int>(EXPOSURE_BINS_PER_OCTAVE)
              && EXPOSURE_HISTOGRAM_BINS % (2 * static_cast<int>(EXPOSURE_BINS_PER_OCTAVE)) == 0);
static_assert(EXPOSURE_SNAP_PASSES >= 1);
static_assert(STRETCH_STEPS_RANGE.first <= 0 && STRETCH_STEPS_RANGE.second >= 0);
static_assert(STRETCH_FACTOR > 1);
static_assert(SEGMENT_MIN_PX > 0 && SEGMENT_MIN_PX < SEGMENT_MAX_PX);
static_assert(SEGMENT_MAX_PX < SEGMENT_GUARD_PX);
static_assert(TRAIL_TAKEOVER_MIN > 0 && TRAIL_TAKEOVER_MIN <= 1 && TRAIL_HUE_TOLERANCE > 0);
static_assert(WORLD_TRAIL_SAMPLE_INTERVAL.count() > 0);
// Every trail keeps at least its newest sample, the one before and one that faded
static_assert(WORLD_TRAIL_SAMPLES_MAX >= 3 * (NAMED_BODIES_MAX + WORLD_TRAILS_SELECTION_MAX)
              && WORLD_TRAIL_SAMPLES_MAX >= 3 * WORLD_TRAILS_ALL_MAX);
// The world trails' shader tells 2^20 lines apart by their depths
static_assert(WORLD_TRAIL_SAMPLES_MAX <= 1 << 20);
static_assert(VELOCITY_SCALE_QUANTILE > 0 && VELOCITY_SCALE_QUANTILE < 1);
static_assert(VELOCITY_SCALE_MIN_SAMPLES >= 1);
static_assert(VELOCITY_SCALE_MIN_SAMPLES <= VELOCITY_SCALE_SAMPLES);
// Group indices are 8-bit, and the shader's table takes 512 of the 1024 vertex uniform
// components GL 3.0 guarantees: the legend's rows, "Other" and the default group fit
static_assert(MAX_RENDER_GROUPS <= 255 && MAX_RENDER_GROUPS * 4 <= 512);
static_assert(LEGEND_GROUPS_MAX + 2 <= MAX_RENDER_GROUPS);
static_assert(LEGEND_GROUPS_MAX <= 9);  // number keys 1-9
static_assert(std::size(GROUP_PALETTE) == LEGEND_GROUPS_MAX);
static_assert(std::size(SPEED_STOPS) >= 2 && std::size(SPEED_STOPS) <= MAX_RAMP_STOPS);
static_assert(std::size(DOPPLER_STOPS) >= 2 && std::size(DOPPLER_STOPS) <= MAX_RAMP_STOPS);
static_assert(std::size(DENSITY_STOPS) >= 2);
static_assert(BLOOM_THRESHOLD >= 0 && BLOOM_KNEE > 0 && BLOOM_STRENGTH >= 0);
static_assert(BLOOM_CAP > BLOOM_THRESHOLD + BLOOM_KNEE);
static_assert(BLOOM_LEVELS >= 1);
}  // namespace Graphics

// The look of what Dear ImGui draws: the panels, the tooltip and the hub
namespace Ui {
// Dear ImGui sizes fonts by their ascent + descent, 1.121 em for Ubuntu and 1 em for Ubuntu Mono:
// Ubuntu at 17 px has about the letters of Ubuntu Mono at 15 px
constexpr float TEXT_FONT_SIZE = 17.f;   // Ubuntu: labels and text, titles in Ubuntu Medium
constexpr float MONO_FONT_SIZE = 15.f;   // Ubuntu Mono: numbers, ids and keys
constexpr float SMALL_FONT_SIZE = 13.f;  // Ubuntu Mono: keycaps and key hints
constexpr float HEADING_FONT_SIZE = 24.f;  // Ubuntu Medium: the hub's scenario names
constexpr float CARD_TITLE_FONT_SIZE = 30.f;  // Ubuntu Medium: the intro card's
constexpr sf::Color PANEL_BG(14, 16, 20, 204);
constexpr sf::Color BORDER(255, 255, 255, 20);
constexpr sf::Color TEXT(228, 231, 236);
constexpr sf::Color DIM_TEXT(140, 148, 160);  // labels, hints and units
constexpr sf::Color ACCENT(110, 170, 255);
constexpr sf::Color ON_COLOR(96, 200, 140);   // a setting's dot while it is on
constexpr sf::Color ERROR_TEXT(240, 128, 128);
constexpr sf::Color KEYCAP_FILL(255, 255, 255, 18);
constexpr sf::Color KEYCAP_BORDER(255, 255, 255, 46);
constexpr float KEYCAP_ROUNDING = 3.f;
constexpr float KEYCAP_PADDING_PX = 4.f;  // left and right of its key
constexpr float KEYS_SPACING_PX = 3.f;    // between keycaps
constexpr float DOT_RADIUS_PX = 3.5f;     // a setting's on/off dot
constexpr float DOT_GAP_PX = 5.f;         // between the dot and "On"
constexpr float ROW_GAP_PX = 6.f;         // between groups of rows
constexpr float WINDOW_ROUNDING = 6.f;
constexpr float FRAME_ROUNDING = 4.f;
constexpr sf::Vector2f WINDOW_PADDING(12.f, 10.f);
constexpr sf::Vector2f ITEM_SPACING(8.f, 4.f);
constexpr sf::Vector2f CELL_PADDING(6.f, 1.f);
constexpr float PANEL_MARGIN_PX = 10.f;  // between panels, and from the window's edges
constexpr auto MESSAGE_FADE_TIME = std::chrono::milliseconds(1500);  // a message's, as it expires
// The scenario hub: HUB_SIZE_PX at most, and HUB_SIZE_SHARE of the window, centred in it, over
// HUB_BG. Started without a config, the window opens at HUB_RESOLUTION, at HUB_FPS frames per
// second until a scenario sets its own.
constexpr sf::Vector2f HUB_SIZE_PX(1100.f, 700.f);
constexpr sf::Vector2f HUB_SIZE_SHARE(0.9f, 0.88f);
constexpr float HUB_LIST_WIDTH_PX = 340.f;
constexpr float HUB_BUTTON_WIDTH_PX = 120.f;  // Run and Generate
constexpr sf::Color HUB_BG(14, 16, 20, 240);
constexpr sf::Vector2u HUB_RESOLUTION(1600, 900);
constexpr uint32_t HUB_FPS = 60;
constexpr float HUB_OUTPUT_LINES = 8.f;  // of the generator's, in view
// The intro card shows a scenario's description for INTRO_CARD_TIME, then fades out over
// INTRO_CARD_FADE_TIME: INTRO_CARD_WIDTH_PX wide at most, and INTRO_CARD_WIDTH_SHARE of the window,
// centred at INTRO_CARD_CENTRE of its height
constexpr auto INTRO_CARD_TIME = std::chrono::seconds(10);
constexpr auto INTRO_CARD_FADE_TIME = std::chrono::milliseconds(1500);
constexpr float INTRO_CARD_WIDTH_PX = 680.f;
constexpr float INTRO_CARD_WIDTH_SHARE = 0.7f;
constexpr float INTRO_CARD_CENTRE = 0.4f;
constexpr sf::Vector2f INTRO_CARD_PADDING(24.f, 20.f);
// The body finder (Enter): FINDER_WIDTH_PX wide at most, and HUB_SIZE_SHARE of the window, its top
// at FINDER_TOP of its height, with the FINDER_ROWS best matches
constexpr float FINDER_WIDTH_PX = 420.f;
constexpr float FINDER_TOP = 0.15f;
constexpr uint32_t FINDER_ROWS = 8;

static_assert(MONO_FONT_SIZE > 0 && SMALL_FONT_SIZE > 0 && SMALL_FONT_SIZE <= MONO_FONT_SIZE);
static_assert(TEXT_FONT_SIZE >= MONO_FONT_SIZE);  // other fonts sit on the text's baseline
static_assert(HUB_SIZE_SHARE.x > 0 && HUB_SIZE_SHARE.x <= 1);
static_assert(HUB_SIZE_SHARE.y > 0 && HUB_SIZE_SHARE.y <= 1);
static_assert(HUB_LIST_WIDTH_PX < HUB_SIZE_PX.x);
static_assert(MESSAGE_FADE_TIME.count() > 0);
static_assert(INTRO_CARD_FADE_TIME.count() > 0);
static_assert(INTRO_CARD_WIDTH_SHARE > 0 && INTRO_CARD_WIDTH_SHARE <= 1);
static_assert(INTRO_CARD_CENTRE > 0 && INTRO_CARD_CENTRE < 1);
static_assert(FINDER_TOP >= 0 && FINDER_TOP < 1 && FINDER_ROWS > 0);
}  // namespace Ui
}  // namespace Constants
