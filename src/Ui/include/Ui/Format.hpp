#pragma once

#include <chrono>
#include <cstdint>
#include <string>


// Numbers as the panels and the hub show them
namespace Ui::Format {
std::string with_thousands(uint64_t n);  // "296,297"
// Three significant digits, with a k, M or G prefix from a thousand on: "358", "1.31 M"
std::string si(double x);
// The date and time `seconds` after `epoch`, to the minute, both in TDB, whose days all last
// 86,400 s: "2026-10-23 00:00 TDB"; "-" if it isn't finite or isn't in a year 1 to 9999 apart
std::string date(std::chrono::sys_seconds epoch, double seconds);
}  // namespace Ui::Format
