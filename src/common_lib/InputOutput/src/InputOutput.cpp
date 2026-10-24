#include "InputOutput/InputOutput.hpp"

#include "csv.hpp"

#include "Logger/Logger.hpp"
#include "StopWatch/StopWatch.hpp"

static void print_bodies(const Bodies& bodies) {
    fmt::print("Bodies:\n");
    fmt::print("{:^14}-{:^14}-{:^14}-{:^14}-{:^14}-{:^14}-{:^14}-{:^14}\n", "ID", "Mass [kg]",
            "pos.x [m]", "pos.y [m]", "pos.z [m]", "vel.x [m/s]", "vel.y [m/s]", "vel.z [m/s]");
    for (uint64_t i = 0; i < bodies.n; i++) {
        const sf::Vector3<double>& p = bodies.pos(i);
        const sf::Vector3<double>& v = bodies.vel(i);
        fmt::print("{:^14} {:^14} {:^14g} {:^14g} {:^14g} {:^14g} {:^14g} {:^14g}\n", bodies.id(i),
                bodies.mass(i), p.x, p.y, p.z, v.x, v.y, v.z);
    }
}

Bodies IO::parse_csv(const fs::path& path, bool echo_bodies) {
    const StopWatch sw;
    std::vector<std::string> id;
    std::vector<double> mass;
    std::vector<sf::Vector3<double>> pos;
    std::vector<sf::Vector3<double>> vel;
    try {
        // A row of another width than the header's is an error rather than skipped
        csv::CSVFormat format = csv::CSVFormat::guess_csv();
        format.variable_columns(csv::VariableColumnPolicy::THROW);
        csv::CSVReader reader(path.c_str(), format);
        // id,mass,x,y,z,vel_x,vel_y,vel_z, or a 2D universe's id,mass,x,y,vel_x,vel_y, which lies
        // in the plane z = 0
        const size_t columns = reader.get_col_names().size();
        if (columns != 8 && columns != 6) {
            throw std::runtime_error(fmt::format("{} columns: expected 8 (id,mass,x,y,z,vel_x,"
                    "vel_y,vel_z) or 6 (id,mass,x,y,vel_x,vel_y)", columns));
        }
        const bool planar = columns == 6;
        for (csv::CSVRow& row : reader) {
            const auto value = [&row](size_t column) { return std::stod(row[column].get<>()); };
            id.emplace_back(row[0].get<std::string>());
            mass.emplace_back(value(1));
            if (planar) {
                pos.emplace_back(value(2), value(3), 0.0);
                vel.emplace_back(value(4), value(5), 0.0);
            }
            else {
                pos.emplace_back(value(2), value(3), value(4));
                vel.emplace_back(value(5), value(6), value(7));
            }
        }
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        throw std::runtime_error("Failed to parse: `" + path.string() + "`");
    }

    Bodies bodies(std::move(id), std::move(mass), std::move(pos), std::move(vel));

    if (!bodies.validate()) {
        throw std::runtime_error("Failed to validate: `" + path.string() + "`");
    }

    if (echo_bodies) {
        print_bodies(bodies);
    }

    Log::debug("Parsed {} bodies from `{}`: [{}]", bodies.n, path.c_str(), sw);
    return bodies;
}

void IO::write_csv(const fs::path& path, const Bodies& bodies) {
    const StopWatch sw;
    try {
        std::ofstream out_file(path.c_str());
        if (out_file.fail()) {
            throw std::runtime_error("Failed to open file");
        }
        out_file << "id,mass,x,y,z,vel_x,vel_y,vel_z\n";
        for (uint64_t i = 0; i < bodies.n; i++) {
            const sf::Vector3<double>& p = bodies.pos(i);
            const sf::Vector3<double>& v = bodies.vel(i);
            out_file << fmt::format("{},{},{},{},{},{},{},{}\n", bodies.id(i), bodies.mass(i), p.x,
                    p.y, p.z, v.x, v.y, v.z);
        }
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        throw std::runtime_error("Failed to write: `" + path.string() + "`");
    }
    Log::debug("Wrote {} bodies to `{}`: [{}]", bodies.n, path.c_str(), sw);
}
