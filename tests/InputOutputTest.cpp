#include <algorithm>
#include <cfloat>
#include <cmath>
#include <fstream>
#include <numbers>
#include <random>

#include "Check.hpp"
#include "InputOutput/InputOutput.hpp"
#include "Logger/Logger.hpp"
#include "TempDir.hpp"

namespace fs = std::filesystem;
using Vector = sf::Vector3<double>;


namespace {
// Values are written in the shortest form that reads back exactly
void test_round_trip(const fs::path& dir) {
    std::vector<std::string> id = {"Sun", "Halley's comet", "probe"};
    std::vector<double> mass = {1.9884098713123476e30, 1.0 / 3.0, 0.0};
    std::vector<Vector> pos = {{-1068260582.9736726, 0.1, 2.5e-300}, {DBL_MAX, -DBL_MIN, 0.0},
            {-0.0, 123456789.0, -DBL_MAX}};
    std::vector<Vector> vel = {{9.318971902730485, -1e-300, 4.0 / 3.0},
            {std::numbers::pi, 1e300, -0.0}, {-2.5e-7, 0.3, 1e-5}};
    // and random values of any magnitude
    std::mt19937_64 rng(1);
    std::uniform_real_distribution<double> uniform(-1.0, 1.0);
    std::uniform_int_distribution<int> exponent(-960, 960);
    const auto random = [&] { return std::ldexp(uniform(rng), exponent(rng)); };
    for (int i = 0; i < 100; i++) {
        id.push_back("body-" + std::to_string(i));
        mass.push_back(std::abs(random()));
        const double x = random(), y = random(), z = random();
        const double vel_x = random(), vel_y = random(), vel_z = random();
        pos.emplace_back(x, y, z);
        vel.emplace_back(vel_x, vel_y, vel_z);
    }
    const Bodies bodies(std::move(id), std::move(mass), std::move(pos), std::move(vel));

    IO::write_csv(dir / "bodies.csv", bodies);
    const Bodies parsed = IO::parse_csv(dir / "bodies.csv", false);
    CHECK(parsed.n == bodies.n);
    for (uint64_t i = 0; i < std::min(parsed.n, bodies.n); i++) {
        CHECK(parsed.id(i) == bodies.id(i));
        CHECK(parsed.mass(i) == bodies.mass(i));
        CHECK(parsed.pos(i) == bodies.pos(i));
        CHECK(parsed.vel(i) == bodies.vel(i));
    }
}

// Writes a universe of `rows` after `header` and parses it
Bodies parse_rows(const fs::path& dir, const std::string& rows,
        const std::string& header = "id,mass,x,y,z,vel_x,vel_y,vel_z") {
    const fs::path path = dir / "universe.csv";
    std::ofstream(path) << header << "\n" << rows;
    return IO::parse_csv(path, false);
}

// True if the universe of `rows` parses but fails validation
bool rejected(const fs::path& dir, const std::string& rows) {
    try {
        parse_rows(dir, rows);
    }
    catch (const std::runtime_error& e) {
        return std::string_view(e.what()).starts_with("Failed to validate");
    }
    return false;
}

void test_validation(const fs::path& dir) {
    const std::string star = "star,2e30,0,0,0,0,0,0\n";
    const std::string planet = "planet,6e24,1.5e11,0,0,0,29800,0\n";
    fmt::println("Invalid universes, the errors below are expected:");
    CHECK(rejected(dir, star + planet + "dust,nan,1e11,0,0,0,0,0\n"));
    CHECK(rejected(dir, star + planet + "dust,0,inf,0,0,0,0,0\n"));
    CHECK(rejected(dir, star + planet + "dust,0,1e11,nan,0,0,0,0\n"));
    CHECK(rejected(dir, star + planet + "dust,0,1e11,0,-inf,0,0,0\n"));
    CHECK(rejected(dir, star + planet + "dust,0,1e11,0,0,NaN,0,0\n"));
    CHECK(rejected(dir, star + planet + "dust,0,1e11,0,0,0,inf,0\n"));
    CHECK(rejected(dir, star + planet + "dust,0,1e11,0,0,0,0,nan\n"));
    CHECK(rejected(dir, star + planet + "dust,-1,1e11,0,0,0,0,0\n"));
    CHECK(rejected(dir, star + planet + "star,1,1e11,0,0,0,0,0\n"));

    // Massless bodies are fine
    const Bodies bodies = parse_rows(dir, star + planet + "dust,0,1e11,0,0,0,0,0\n");
    CHECK(bodies.n == 3 && bodies.mass(2) == 0.0);
}

// A universe of 2D rows (id,mass,x,y,vel_x,vel_y) lies in the plane z = 0. Other widths aren't
// universes, nor are rows of another width than the header's.
void test_columns(const fs::path& dir) {
    const Bodies planar = parse_rows(dir, "star,2e30,1,-2,3,-4\nplanet,6e24,1.5e11,0,0,29800\n",
            "id,mass,x,y,vel_x,vel_y");
    CHECK(planar.n == 2 && planar.id(1) == "planet" && planar.mass(1) == 6e24);
    CHECK(planar.pos(0) == Vector(1.0, -2.0, 0.0) && planar.vel(0) == Vector(3.0, -4.0, 0.0));
    CHECK(planar.pos(1) == Vector(1.5e11, 0.0, 0.0) && planar.vel(1) == Vector(0.0, 29800.0, 0.0));
    CHECK(parse_rows(dir, "").n == 0);

    fmt::println("Universes of other widths, the errors below are expected:");
    CHECK_THROWS(parse_rows(dir, "star,2e30,0,0,0,0,0\n", "id,mass,x,y,z,vel_x,vel_y"));
    CHECK_THROWS(parse_rows(dir, "star,2e30,0,0,0\n", "id,mass,x,y,z"));
    CHECK_THROWS(parse_rows(dir, "star,2e30,0,0,0,0,0,0,0\n", "id,mass,x,y,z,vel_x,vel_y,vel_z,t"));
    CHECK_THROWS(parse_rows(dir, "star,2e30,0,0,0,0,0,0\nplanet,6e24,1.5e11,0,0,29800\n"));
    CHECK_THROWS(parse_rows(dir, "star,2e30,0,0,0,0\n"));
}
}  // namespace


int main() {
    Log::verbosity = Log::Verbosity::WARNING;
    const TempDir dir;
    test_round_trip(dir.path);
    test_validation(dir.path);
    test_columns(dir.path);
    return Check::result();
}
