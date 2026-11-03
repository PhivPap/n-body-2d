#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "SFML/Graphics/Color.hpp"
#include "SFML/System/Vector2.hpp"
#include "SFML/System/Vector3.hpp"


namespace fs = std::filesystem;

class Bodies;

class Config {
public:
    struct IO {
        fs::path universe_infile;
        fs::path universe_outfile;
        bool echo_bodies;

        bool validate();
        std::string to_string() const;
    } io;

    struct Simulation {
        // What the simulation models beyond Newtonian point masses, of the Bodies section's data:
        // every option off is the plain simulation, which pays nothing for them
        struct Realism {
            bool relativity;  // the relativistic bodies' 1PN fields
            bool oblateness;  // the oblate bodies' zonal harmonics
            // Their forces are evaluated every so many steps and kick by as many steps' worth
            uint32_t extra_force_interval;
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
        bool follow_selected;
        bool selection_show_orbit;
        bool named_bodies_show_labels;
        bool named_bodies_scale_by_mass;
        std::chrono::duration<double> trails_fade;
        std::string color_mode_str;
        // In the order V cycles through them, which the renderer's shaders also use
        enum class ColorMode : uint8_t { WHITE, GROUPS, SPEED, DOPPLER, DENSITY } color_mode{};
        double exposure_ev;
        bool bloom;
        std::map<std::string, GroupStyle> group_styles;  // by body id or id group

        bool parse_color_mode();
        static std::string_view color_mode_to_string(ColorMode color_mode);
        bool validate();
        std::string to_string() const;
    } graphics;

    // A body's physical data, from the Bodies section by its exact id: what makes it more than a
    // Newtonian point mass. Every field is optional, and a body without an entry is a point.
    struct BodyData {
        std::optional<double> radius_m;  // equatorial: the reference radius of the harmonics
        bool relativistic;               // its 1PN field acts on every lighter body
        std::vector<double> zonal;       // J2, J3, ...: needs the radius and the pole
        std::optional<sf::Vector3<double>> pole;  // north (spin axis), a unit vector once valid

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
    void print();

    // The Bodies section of the config at `path`, validated, without the rest of the config
    static std::map<std::string, BodyData> read_body_data(const fs::path& path);
    // The entries of `body_data` whose ids match a body, by the bodies' indices. Warns about the
    // ids that match none.
    static std::vector<IndexedBodyData> index_body_data(
            const std::map<std::string, BodyData>& body_data, const Bodies& bodies);

private:
    bool validate();
    void warn_about_idle_realism() const;
};
