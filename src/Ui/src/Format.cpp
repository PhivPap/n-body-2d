#include "Ui/Format.hpp"

#include <cmath>
#include <iterator>

#include "fmt/format.h"


namespace Ui::Format {
std::string with_thousands(uint64_t n) {
    std::string digits = std::to_string(n);
    for (size_t k = digits.size(); k > 3; k -= 3) {
        digits.insert(k - 3, ",");
    }
    return digits;
}

std::string si(double x) {
    if (!std::isfinite(x)) {
        return "-";
    }
    constexpr const char* PREFIXES[] = {"", " k", " M", " G"};
    size_t prefix = 0;
    while (std::abs(x) >= 999.5 && prefix + 1 < std::size(PREFIXES)) {  // not "1e+03"
        x /= 1000.0;
        prefix++;
    }
    return fmt::format("{:.3g}{}", x, PREFIXES[prefix]);
}

std::string date(std::chrono::sys_seconds epoch, double seconds) {
    using namespace std::chrono;
    // Far beyond the years shown, and far below where whole seconds overflow
    constexpr double SECONDS_MAX = 1e12;
    if (!(std::abs(seconds) < SECONDS_MAX)) {
        return "-";
    }
    const sys_seconds time =
            epoch + std::chrono::seconds(static_cast<int64_t>(std::floor(seconds)));
    const sys_days day = floor<days>(time);
    const year_month_day ymd(day);
    if (!(ymd.year() >= year(1) && ymd.year() <= year(9999))) {
        return "-";
    }
    const hh_mm_ss clock(floor<minutes>(time - day));
    return fmt::format("{:04}-{:02}-{:02} {:02}:{:02} TDB", static_cast<int>(ymd.year()),
            static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()),
            clock.hours().count(), clock.minutes().count());
}
}  // namespace Ui::Format
