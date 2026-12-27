#pragma once

// Where the time of a picture goes. With TURNCOAT_STAGES=n in the environment every marked part of a picture is timed, on the processor and on the
// graphics card, and --bench ends with a table over all pictures from number n on (a round of TC begins with 1,800 in which nobody may move).
// Without it nothing is measured and the card is asked nothing.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace turncoat {

class StageClock {
public:
    static bool On() {
        static const bool on = std::getenv("TURNCOAT_STAGES") != nullptr;
        return on;
    }

    // Two threads are timed: the window's, and one that says that it draws
    static void ThisThreadDraws() { Mine() = kDrawing; }

    // From this thread's last mark up to here it was `name`
    static void Mark(const char* name) {
        if (!On()) return;
        const auto now = Clock::now();
        static thread_local Clock::time_point last = now;
        AddTo(Mine(), name, Ms(now - last));
        last = now;
    }
    // Something the card did. In one picture the same name adds up. Not by two threads at once
    static void AddCard(const char* name, double ms) { if (On()) AddTo(kCard, name, ms); }
    // A picture is finished, and nobody draws: it took from the last one up to here
    static void Picture() {
        if (!On()) return;
        static Clock::time_point before = Clock::now();
        const double ms = Ms(Clock::now() - before);
        before = Clock::now();
        static uint64_t number = 0u;
        const bool counts = number++ >= First();
        if (counts) Pictures().push_back(static_cast<float>(ms));
        for (const Where w : { kWindow, kDrawing, kCard }) {
            for (Stage& s : Stages(w)) {
                if (counts) s.each.push_back(s.now);
                s.now = 0.0f;
            }
        }
    }
    // Mean, middle and the 1 % that took longest of every part, how much more of it there was in the 1 % of the longest pictures,
    // and in how many of those nothing else had grown as much
    static void Print() {
        const std::vector<float>& all = Pictures();
        if (!On() || all.size() < 100u) return;
        std::vector<size_t> by_length(all.size());
        for (size_t i = 0u; i < all.size(); ++i) by_length[i] = i;
        std::sort(by_length.begin(), by_length.end(), [&](size_t a, size_t b) { return all[a] > all[b]; });
        const size_t tail = std::max<size_t>(1u, all.size() / 100u);
        const auto middle_of = [](std::vector<float> v) {
            std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2u), v.end());
            return v[v.size() / 2u];
        };
        std::vector<const Stage*> cpu;
        for (const Where w : { kWindow, kDrawing }) for (const Stage& s : Stages(w)) cpu.push_back(&s);
        const auto thread_of = [&](size_t s) { return s < Stages(kWindow).size() ? "cpu" : "draw"; };
        std::vector<uint32_t> blamed(cpu.size(), 0u);
        std::vector<float> usual;
        for (const Stage* s : cpu) usual.push_back(middle_of(s->each));
        for (size_t i = 0u; i < tail && !blamed.empty(); ++i) {
            size_t worst = 0u;
            const auto grown = [&](size_t s) { return cpu[s]->each[by_length[i]] - usual[s]; };
            for (size_t s = 1u; s < blamed.size(); ++s) if (grown(s) > grown(worst)) worst = s;
            ++blamed[worst];
            std::printf("[long] picture %zu: %.1f ms, %s +%.1f ms\n", static_cast<size_t>(First()) + by_length[i], all[by_length[i]], cpu[worst]->name, grown(worst));
        }
        const auto row = [&](const char* where, const char* name, const std::vector<float>& v, uint32_t blame = 0u) {
            std::vector<float> sorted = v;
            std::sort(sorted.begin(), sorted.end());
            double sum = 0.0, longest = 0.0;
            for (float f : v) sum += f;
            for (size_t i = 0u; i < tail; ++i) longest += v[by_length[i]];
            const double middle = sorted[sorted.size() / 2u];
            std::printf("[stage] %-4s %-34s %7.3f %7.3f %7.3f %+8.3f %4u\n", where, name, sum / static_cast<double>(v.size()), middle, sorted[sorted.size() - tail],
                        longest / static_cast<double>(tail) - middle, blame);
        };
        std::printf("[stage] %zu pictures                            mean  middle     99%%  in long pictures, first in so many\n", all.size());
        row("all", "whole picture", all, static_cast<uint32_t>(tail));
        for (size_t s = 0u; s < cpu.size(); ++s) row(thread_of(s), cpu[s]->name, cpu[s]->each, blamed[s]);
        for (const Stage& s : Stages(kCard)) row("card", s.name, s.each);
        std::fflush(stdout);
        // Every picture's times, to be laid beside those of other runs
        std::FILE* raw = std::getenv("TURNCOAT_STAGES_RAW") ? std::fopen(std::getenv("TURNCOAT_STAGES_RAW"), "wb") : nullptr;
        if (!raw) return;
        const auto each = [&](const char* where, const char* name, const std::vector<float>& v) {
            std::fprintf(raw, "%s|%s|%zu\n", where, name, v.size());
            std::fwrite(v.data(), sizeof(float), v.size(), raw);
        };
        each("all", "whole picture", all);
        for (size_t s = 0u; s < cpu.size(); ++s) each(thread_of(s), cpu[s]->name, cpu[s]->each);
        for (const Stage& s : Stages(kCard)) each("card", s.name, s.each);
        std::fclose(raw);
    }

private:
    using Clock = std::chrono::steady_clock;
    struct Stage {
        const char* name = nullptr;
        float now = 0.0f;
        std::vector<float> each;
    };
    static uint64_t First() { static const uint64_t first = std::strtoull(std::getenv("TURNCOAT_STAGES"), nullptr, 10); return first; }
    static double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
    enum Where : size_t { kWindow, kDrawing, kCard, kPlaces };
    static Where& Mine() { static thread_local Where mine = kWindow; return mine; }
    static std::vector<Stage>& Stages(Where w) { static std::vector<Stage> all[kPlaces]; return all[w]; }
    static void AddTo(Where w, const char* name, double ms) {
        for (Stage& s : Stages(w)) if (s.name == name || std::strcmp(s.name, name) == 0) { s.now += static_cast<float>(ms); return; }
        Stages(w).push_back({ name, static_cast<float>(ms), std::vector<float>(Pictures().size(), 0.0f) });
    }
    static std::vector<float>& Pictures() { static std::vector<float> all; return all; }
};

} // namespace turncoat
