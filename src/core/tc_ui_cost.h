#pragma once

// What TC's HUD and screens cost on the CPU. With the environment variable TURNCOAT_HUD_TIMING=1
// every place that is timed prints a line each 100 frames; without it nothing is measured.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace turncoat {

class TcUiCost {
public:
    explicit TcUiCost(const char* what) : what_(what) {}

    class Scope {
    public:
        explicit Scope(TcUiCost& cost) : cost_(On() ? &cost : nullptr) {
            if (cost_) start_ = std::chrono::steady_clock::now();
        }
        ~Scope() {
            if (cost_) cost_->Add(std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start_).count());
        }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        TcUiCost* cost_;
        std::chrono::steady_clock::time_point start_{};
    };

    static bool On() {
        static const bool on = [] {
            char* v = nullptr;
            size_t n = 0u;
            const bool set = _dupenv_s(&v, &n, "TURNCOAT_HUD_TIMING") == 0 && v && v[0] == '1';
            std::free(v);
            return set;
        }();
        return on;
    }

private:
    void Add(float ms) {
        ms_[n_++] = ms;
        if (n_ < kFrames) return;
        n_ = 0;
        std::sort(ms_, ms_ + kFrames);
        float sum = 0.0f;
        for (float v : ms_) sum += v;
        std::printf("[HudTiming] %-14s median %.3f ms  mean %.3f ms  95%% %.3f ms  worst %.3f ms\n", what_, ms_[kFrames / 2], sum / kFrames,
                    ms_[kFrames * 95 / 100], ms_[kFrames - 1]);
        std::fflush(stdout);
    }

    static constexpr int kFrames = 100;
    const char* what_;
    float ms_[kFrames] = {};
    int n_ = 0;
};

} // namespace turncoat
