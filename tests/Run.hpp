#pragma once

#include <cstring>

#include "Check.hpp"


// Runs a program's tests one by one, with RUN(test): all of them or, given an argument, those whose
// names contain it. Its main calls start() first and returns result().
namespace Run {
inline const char* wanted = "";
inline bool ran = false;

inline void start(int argc, char** argv) {
    wanted = argc > 1 ? argv[1] : "";
}

inline bool wants(const char* test) {
    if (!std::strstr(test, wanted)) {
        return false;
    }
    if (*wanted) {
        fmt::println("{}", test);
    }
    ran = true;
    return true;
}

inline int result() {
    if (!ran) {
        fmt::println("No test's name contains {}", wanted);
        return 1;
    }
    return Check::result();
}
}  // namespace Run

// Calls `test` with the arguments that follow it, if it is wanted
#define RUN(test, ...)                                                                             \
    do {                                                                                           \
        if (Run::wants(#test)) {                                                                   \
            test(__VA_ARGS__);                                                                     \
        }                                                                                          \
    } while (0)
