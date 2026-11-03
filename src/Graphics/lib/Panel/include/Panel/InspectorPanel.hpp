#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "Panel.hpp"
#include "SFML/System/Vector3.hpp"


// Values as the inspector shows them, and the hover tooltip with it: "-" if they aren't finite
namespace InspectorFormat {
std::string distance(double m);
std::string speed(double m_s);
std::string time(double s);
std::string mass(double kg);
std::string angle(double rad);  // in degrees
std::string attractor(std::string_view id, uint32_t inner_count);  // "Mars (+1 inner)"
}  // namespace InspectorFormat

// The selection: a single body and its orbit, or several bodies as a whole. Values that aren't
// finite show as "-".
struct InspectorDisplayedData {
    struct Orbit {
        std::string attractor;  // the primary's id
        uint32_t inner_count;
        double distance_m;
        double relative_speed_m_s;
        double eccentricity;
        double periapsis_m;
        std::optional<double> semi_major_axis_m;    // closed orbits
        std::optional<double> apoapsis_m;           // closed orbits
        std::optional<double> period_s;             // closed orbits
        std::optional<double> excess_speed_m_s;     // open orbits
        std::optional<double> time_to_periapsis_s;  // nullopt: moving away on an open orbit
        double inclination_rad;                     // to the x-y plane
        // To the primary's equator, if the primary has a pole
        std::optional<double> equator_inclination_rad;
        std::optional<double> ascending_node_rad;   // nullopt: in the x-y plane
        std::optional<double> argument_of_periapsis_rad;
        bool retrograde;
        uint32_t satellite_count;                   // orbiting along with the body
    };

    uint32_t count = 0;                  // selected bodies, 0 for none
    std::string body;                    // the only body's id, or the heaviest's
    double mass_kg = 0.0;                // in all
    sf::Vector3<double> position_m{};    // the centre of mass
    sf::Vector3<double> velocity_m_s{};  // mass-weighted
    std::optional<Orbit> orbit;          // a single body's, nullopt without an attractor
};

class InspectorPanel : public DataPanel<InspectorDisplayedData> {
public:
    InspectorPanel(float width);

private:
    void draw_contents() override;
};
