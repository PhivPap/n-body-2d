#pragma once

#include <chrono>
#include <functional>
#include <limits>
#include <optional>
#include <thread>

// use std::bind() if you want to call a member function
class RLCaller {
private:
    std::chrono::microseconds min_interval;
    std::chrono::time_point<std::chrono::steady_clock> last_call;

public:
    RLCaller() = delete;
    template <typename _Rep, typename _Period>
    RLCaller(const std::chrono::duration<_Rep, _Period>& min_interval)
            : min_interval(std::chrono::duration_cast<std::chrono::microseconds>(min_interval)) {}

    // For non void functions
    template <typename F, typename... ArgPack,
            typename Ret = decltype(std::declval<F>()(std::declval<ArgPack>()...)),
            std::enable_if_t<!std::is_void_v<Ret>, bool> = true>
    auto block_call(F&& func, ArgPack&&... args) -> decltype(func(std::forward<ArgPack>(args)...)) {
        auto now = std::chrono::steady_clock::now();
        const auto elapsed = now - last_call;
        if (elapsed < min_interval) {
            std::this_thread::sleep_for(min_interval - elapsed);
            now = std::chrono::steady_clock::now();
        }
        last_call = now;
        return func(std::forward<ArgPack>(args)...);
    }

    // For void functions
    template <typename F, typename... ArgPack,
            typename Ret = decltype(std::declval<F>()(std::declval<ArgPack>()...)),
            std::enable_if_t<std::is_void_v<Ret>, bool> = true>
    void block_call(F&& func, ArgPack&&... args) {
        auto now = std::chrono::steady_clock::now();
        const auto elapsed = now - last_call;
        if (elapsed < min_interval) {
            std::this_thread::sleep_for(min_interval - elapsed);
            now = std::chrono::steady_clock::now();
        }
        last_call = now;
        func(std::forward<ArgPack>(args)...);
    }

    // For non void functions
    template <typename F, typename... ArgPack,
            typename Ret = decltype(std::declval<F>()(std::declval<ArgPack>()...)),
            std::enable_if_t<!std::is_void_v<Ret>, bool> = true>
    std::optional<Ret> try_call(F&& func, ArgPack&&... args) {
        const auto now = std::chrono::steady_clock::now();
        if (now - last_call >= min_interval) {
            last_call = now;
            return func(std::forward<ArgPack>(args)...);
        }
        return std::nullopt;
    }

    // For void functions
    template <typename F, typename... ArgPack,
            typename Ret = decltype(std::declval<F>()(std::declval<ArgPack>()...)),
            std::enable_if_t<std::is_void_v<Ret>, bool> = true>
    bool try_call(F&& func, ArgPack&&... args) {
        const auto now = std::chrono::steady_clock::now();
        if (now - last_call >= min_interval) {
            last_call = now;
            func(std::forward<ArgPack>(args)...);
            return true;
        }
        return false;
    }
};

// The same by a time that its user gives, in seconds, rather than the steady clock's: what goes by
// the frames' time (FrameInput) comes at the same frames whenever a script runs
class RateLimiter {
private:
    double min_interval_s;
    double last_s = -std::numeric_limits<double>::infinity();

public:
    template <typename _Rep, typename _Period>
    explicit RateLimiter(const std::chrono::duration<_Rep, _Period>& min_interval)
            : min_interval_s(std::chrono::duration<double>(min_interval).count()) {}

    // Whether the interval has passed since it last had, which it then has at `time_s`: always the
    // first time
    bool due(double time_s) {
        if (time_s - last_s < min_interval_s) {
            return false;
        }
        last_s = time_s;
        return true;
    }
};
