#pragma once

// How far the loading of a level has come, 0..1. The loader says it, whoever draws the loading screen reads it.

#include <atomic>
#include <chrono>
#include <functional>

namespace turncoat {

inline std::atomic<float>& LoadProgress() {
    static std::atomic<float> done{ 0.0f };
    return done;
}

// Sometimes the renderer has work to do before it can draw anything (the first start after an update). The app shows the
// window's owner how far that is, 0..1, and goes on answering the window; empty = nobody is looking.
inline std::function<void(float)>& ShowPreparing() {
    static std::function<void(float)> show;
    return show;
}

// Set while the window's own thread copies a level to the graphics card, and empty on every other thread: the app draws its loading screen
// and answers the window. The renderer has to be able to draw a page of text at that moment.
inline std::function<void()>& KeepShowing() {
    static thread_local std::function<void()> show;
    return show;
}

// Whoever has a lot to do there calls this between two pieces of it.
inline void ShowIfDue() {
    static thread_local std::chrono::steady_clock::time_point last{};
    if (!KeepShowing() || std::chrono::steady_clock::now() - last < std::chrono::milliseconds(80)) return;
    KeepShowing()();
    last = std::chrono::steady_clock::now();
}

} // namespace turncoat
