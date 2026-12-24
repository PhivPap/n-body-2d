#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "SFML/Graphics/Color.hpp"
#include "SFML/System/Vector2.hpp"
#include "SFML/System/Vector3.hpp"


namespace fs = std::filesystem;

class Bodies;

class Config {
public:
    // Realism options that a run takes instead of its config's (the hub's choice, the command
    // line's), validated as the config's own: the file stays as it is
    struct RealismOverrides {
        std::map<std::string, bool> options{};  // by name, each one of Simulation::Realism::OPTIONS
        std::optional<uint32_t> extra_force_interval{};

        // The command line's list: "relativity,oblateness" turns those options on and every other
        // off, "none" (or nothing) turns them all off. Names that aren't options are kept, for
        // the validation to refuse.
        static std::map<std::string, bool> options_from_list(std::string_view list);
        bool empty() const;
    };

    struct IO {
        fs::path universe_infile;
        fs::path universe_outfile;
        bool echo_config;  // print() it once it is read
        bool echo_bodies;

        bool validate();
        std::string to_string() const;
    } io;

    struct Simulation {
        // What the simulation models beyond Newtonian point masses, of the Bodies section's data:
        // every option off is the plain simulation, which pays nothing for them
        struct Realism {
            bool relativity;  // the relativistic bodies' 1PN fields
            // With relativity: every body's 1PN field on every other, by the
            // Einstein-Infeld-Hoffmann equations, instead of the relativistic bodies' on the
            // lighter ones (All Pairs only)
            bool all_pairs_relativity;
            bool oblateness;  // the oblate bodies' zonal harmonics
            // With oblateness: the spins of the bodies with a moment of inertia take the torques
            // of their harmonics and tides, so that their poles precess (CPU algorithms only)
            bool precessing_poles;
            // The tesseral harmonics of the bodies that have them, in frames that turn with them
            // (CPU algorithms only)
            bool tesseral;
            // The tides that every body raises on the bodies with a Love number, which lag by
            // their time lags (CPU algorithms only)
            bool tides;
            // A fourth-order integrator: each step three leapfrog steps (Yoshida's composition)
            bool fourth_order;
            // Their forces are evaluated every so many steps and kick by as many steps' worth
            uint32_t extra_force_interval;

            // An option, by the name that configs, the command line and the hub give it
            struct Option {
                std::string_view name;
                bool Realism::* on;
                // The option that it refines, which must be on for it to act ("" for none)
                std::string_view needs;
                // An extra force, or a part of their pass (the spins' torques), which the extra
                // forces' interval applies to: the integrator isn't one
                bool extra_force;
            };
            static const std::array<Option, 7> OPTIONS;

            // The option called `name`, or nullptr
            static const Option* option(std::string_view name);
            // Whether `option` is on, and the option it refines too
            bool acts(const Option& option) const;
            // Takes the overridden options and interval. Returns false, logging each, if a name is
            // no option's (the others are taken).
            bool override_with(const RealismOverrides& overrides);
            // The options that are on: "relativity, oblateness", or "none"
            std::string options_on() const;
        };

        double timestep;
        uint64_t iterations;
        std::string simtype_str;
        enum class SimType : uint8_t { ALL_PAIRS, BARNES_HUT, BARNES_HUT_GPU } simtype{};
        double theta;
        // Plummer softening, one of: a fraction of the mean distance between bodies, a length
        std::optional<double> softening_factor;
        std::optional<double> softening_length_m;
        uint16_t threads;
        Realism realism;

        bool parse_simtype();
        static std::string_view simtype_to_string(SimType simtype);
        std::string to_string() const;
        bool validate();
    } sim;

    struct Graphics {
        // How a group of bodies is drawn: an exact body id's or an id group's
        struct GroupStyle {
            std::string color_str;  // "#rrggbb"
            sf::Color color{};      // sRGB, parsed from color_str by validate()
            float brightness;       // 0: drawn as hidden
            // Optional, for its bodies that the Bodies section gives no radius: the radius of
            // each, a sphere of the cross-section it stands for (a ring particle's share of the
            // area its ring covers), which its light goes by as a body's does, and its albedo
            std::optional<double> radius_m{};
            std::optional<double> albedo{};
        };
        // The starting view: the camera looks at `target_m` from `distance_m` away, from the
        // azimuth `yaw_deg` (from +x towards +y) and the elevation `pitch_deg`, z up
        struct Camera {
            std::string projection_str;
            enum class Projection : uint8_t { PERSPECTIVE, ORTHOGRAPHIC } projection{};
            sf::Vector3<double> target_m;
            double distance_m;
            double yaw_deg;
            double pitch_deg;
            double fov_deg;  // vertical

            bool parse_projection();
            static std::string_view projection_to_string(Projection projection);
        };

        bool enabled;
        sf::Vector2<uint16_t> resolution;
        bool vsync_enabled;
        uint16_t fps;
        Camera camera;
        bool show_grid;
        float panel_update_hz;
        bool show_commands_panel;
        bool show_config_panel;
        bool show_stats_panel;
        bool show_action_log_panel;
        bool show_inspector_panel;
        bool show_legend_panel;
        bool selection_show;
        bool selection_show_center_of_mass;
        bool selection_show_orbit;
        bool named_bodies_show_labels;
        bool named_bodies_scale_by_mass;
        std::chrono::duration<double> trails_fade;
        std::string trails_frame_str;
        // Trails fixed in space, or moving with the bodies the camera follows
        enum class TrailsFrame : uint8_t { WORLD, FOLLOWED } trails_frame{};
        std::string color_mode_str;
        // In the order V cycles through them, which the renderer's shaders also use
        enum class ColorMode : uint8_t { WHITE, GROUPS, SPEED, DOPPLER, DENSITY } color_mode{};
        double exposure_ev;
        bool bloom;
        // The radius at which a body with a radius has the light of one without (see Cue.hpp)
        double reference_radius_m;
        std::map<std::string, GroupStyle> group_styles;  // by body id or id group

        bool parse_trails_frame();
        static std::string_view trails_frame_to_string(TrailsFrame trails_frame);
        bool parse_color_mode();
        static std::string_view color_mode_to_string(ColorMode color_mode);
        bool validate();
        std::string to_string() const;
    } graphics;

    // A body's physical data, from the Bodies section by its exact id: what makes it more than a
    // Newtonian point mass. Every field is optional, and a body without an entry is a point.
    struct BodyData {
        std::optional<double> radius_m{};  // equatorial: the reference radius of the harmonics
        bool relativistic = false;         // its 1PN field acts on every lighter body
        std::vector<double> zonal{};       // J2, J3, ...: needs the radius and the pole
        // [C_nm, S_nm] of the orders m = 1..n of degrees n = 2, 3, ..., unnormalized, in the frame
        // of the pole and the prime meridian turning at the spin rate: needs all three and the
        // radius
        std::vector<std::vector<std::array<double, 2>>> tesseral{};
        std::optional<sf::Vector3<double>> pole{};  // north (spin axis), a unit vector once valid
        // The body frame's x axis (longitude 0) at the start, a unit vector normal to the pole
        // once valid: needs the pole
        std::optional<sf::Vector3<double>> prime_meridian{};
        std::optional<double> spin_rate_rad_s{};  // about the pole, which it needs
        // Its polar moment of inertia over M R^2, for its spin's angular momentum: needs the
        // radius and a spin rate above 0
        std::optional<double> moment_of_inertia{};
        std::optional<double> love_number{};  // k2, of the tides raised on it: needs the radius
        std::optional<double> time_lag_s{};   // of its tides behind their cause: needs love_number
        // Its geometric albedo, how bright it is lit by a star at full phase against a white disc
        // of its size (graphics only)
        std::optional<double> albedo{};

        bool validate(const std::string& id);
    };
    // An entry of the Bodies section with its body's index in the universe
    struct IndexedBodyData {
        uint64_t index;
        BodyData data;
    };
    std::map<std::string, BodyData> body_data;  // by body id

    Config() = delete;
    Config(const fs::path& path);
    // The config at `path`, run with `realism`'s options instead of its own
    Config(const fs::path& path, const RealismOverrides& realism);
    void print();

    // The Bodies section of the config at `path`, validated, without the rest of the config
    static std::map<std::string, BodyData> read_body_data(const fs::path& path);
    // Writes `body_data` to `path` as a JSON object that a config takes as its Bodies section
    static void write_body_data(const fs::path& path,
            const std::map<std::string, BodyData>& body_data);
    // The entries of `body_data` whose ids match a body, by the bodies' indices. Warns about the
    // ids that match none.
    static std::vector<IndexedBodyData> index_body_data(
            const std::map<std::string, BodyData>& body_data, const Bodies& bodies);

private:
    void warn_about_idle_realism() const;
};
