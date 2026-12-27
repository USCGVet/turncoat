#pragma once

// A clock for whoever wants to make the waiting shorter. With TURNCOAT_LOAD_CLOCK=1 in the environment the game writes a line for every part of
// loading with its milliseconds, for every stretch in which the window showed no new picture or did not answer, and for every picture of a match
// that took more than twice as long as the ones before. Without it nothing is measured and nothing is written.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include <intrin.h>
extern "C" __declspec(dllimport) int __stdcall QueryThreadCycleTime(void* thread, unsigned long long* cycles);

namespace turncoat {

class LoadClock {
public:
    static bool On() {
        static const bool on = std::getenv("TURNCOAT_LOAD_CLOCK") != nullptr;
        return on;
    }
    static double Now() { // ms since the first question
        static const auto start = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    static void Say(const char* what) { if (On()) std::printf("[clock] %9.0f  %s\n", Now(), what); }

    // One part of the work, from here to the end of the block
    class Part {
    public:
        explicit Part(const char* name, double at_least = 1.0) : name_(name), at_least_(at_least) {
            if (!On()) return;
            began_ = Now();
            ++Depth();
        }
        ~Part() { Done(); }
        Part(const Part&) = delete;
        Part& operator=(const Part&) = delete;
        void Done() {
            if (began_ < 0.0) return;
            const double took = Now() - began_;
            --Depth();
            if (took >= at_least_) std::printf("[clock] %9.0f  %*s%s: %.1f ms%s\n", began_, Depth() * 2, "", name_, took, IsWindowThread() ? "" : " (beside)");
            began_ = -1.0;
        }
    private:
        const char* name_;
        double at_least_ = 1.0, began_ = -1.0;
    };

    // Parts one after the other: each ends the one before
    class Steps {
    public:
        void Next(const char* name) { part_.reset(); if (On()) part_.emplace(name, 20.0); }
        void Done() { part_.reset(); }
    private:
        std::optional<Part> part_;
    };

    // The thread of the window: it has shown a picture, it has looked after its messages
    static void Picture() { if (On()) Gap(shown_, "no new picture"); }
    static void Answered() { if (On()) Gap(answered_, "no answer"); }
    static void ThisIsTheWindow() { IsWindowThread() = true; }

    // What a picture is made of, on the window's thread: from the last mark up to here it was `name` (a literal)
    static void Mark(const char* name) {
        if (!On() || !IsWindowThread()) return;
        const double now = Now(), worked = Worked();
        size_t k = 0u;
        while (k < spot_count_ && spots_[k].name != name) ++k;
        if (k == spots_.size()) return;
        if (k == spot_count_) spots_[spot_count_++] = { name };
        spots_[k].ms += now - marked_;
        spots_[k].worked += worked - worked_;
        marked_ = now;
        worked_ = worked;
    }

    // There is a picture; `what` says what the time since the last one was made of. The marks that took longer than usual follow.
    static void Frame(const char* what) {
        if (!On()) return;
        static double before = 0.0;
        const double ms = Now() - before;
        before = Now();
        const bool is_long = FrameIsLong(ms, what);
        for (size_t k = 0u; k < spot_count_; ++k) {
            Spot& s = spots_[k];
            if (is_long && s.ms > s.usual + 1.5) std::printf("[clock] %9.0f    + %s %.1f ms (%.1f of them work), usually %.2f\n", Now() - ms, s.name, s.ms, s.worked, s.usual);
            s.usual += (std::min(s.ms, 4.0 * s.usual + 0.5) - s.usual) * 0.03;
            s.ms = s.worked = 0.0;
        }
        marked_ = Now();
        worked_ = Worked();
    }

private:
    struct Spot {
        const char* name = nullptr;
        double ms = 0.0, worked = 0.0, usual = 0.0; // worked: on a core, not waiting
    };
    static double Worked() { // ms this thread has been on a core
        static const double per_ms = [] {
            const uint64_t from = __rdtsc();
            const double at = Now();
            while (Now() - at < 5.0) {}
            return static_cast<double>(__rdtsc() - from) / (Now() - at);
        }();
        unsigned long long cycles = 0ull;
        QueryThreadCycleTime(reinterpret_cast<void*>(static_cast<intptr_t>(-2)), &cycles); // -2: the thread that asks
        return static_cast<double>(cycles) / per_ms;
    }
    static bool FrameIsLong(double ms, const char* what) {
        bool is_long = false;
        static std::array<float, 120> last{};
        static size_t n = 0u;
        if (n >= last.size()) {
            std::array<float, 120> sorted = last;
            std::nth_element(sorted.begin(), sorted.begin() + 60, sorted.end());
            is_long = ms > 2.0 * sorted[60];
            if (is_long) std::printf("[clock] %9.0f  LONG PICTURE %.1f ms, the usual is %.1f: %s\n", Now() - ms, ms, sorted[60], what);
        }
        last[n++ % last.size()] = static_cast<float>(ms);
        return is_long;
    }
    static int& Depth() { static thread_local int depth = 0; return depth; }
    static bool& IsWindowThread() { static thread_local bool is = false; return is; }
    static void Gap(double& since, const char* what) {
        const double now = Now();
        if (since > 0.0 && now - since > 150.0) std::printf("[clock] %9.0f  STANDSTILL %s for %.0f ms\n", since, what, now - since);
        since = now;
    }
    static inline double shown_ = 0.0, answered_ = 0.0, marked_ = 0.0, worked_ = 0.0;
    static inline std::array<Spot, 160> spots_{};
    static inline size_t spot_count_ = 0u;
};

} // namespace turncoat
