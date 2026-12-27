#pragma once

// Reads a level, or builds the bots' ways in it, on a thread of its own while the window goes on drawing and answering, so it
// neither stays empty nor counts as hung. Clicks and keys of that time are dropped, they would hit whatever screen comes next.

#include "../core/load_clock.h"
#include "../core/load_progress.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <functional>
#include <thread>

namespace turncoat {

inline std::function<void()>& LoadingPainter() { // draws one picture of the loading screen; none = load without one
    static std::function<void()> paint;
    return paint;
}

inline void PaintLoading() {
    if (!LoadingPainter()) return;
    LoadingPainter()();
    LoadClock::Picture();
}

inline bool AnswerWhileLoading() { // false: the window has been closed
    LoadClock::Answered();
    bool open = true;
    MSG msg{};
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) { open = false; continue; }
        if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN || msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN) continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return open;
}

// While one of these lives, work that has to be done on the window's own thread can go on with the loading screen in between: whoever does it
// calls KeepShowing.
class ShowWhileWorking {
public:
    ShowWhileWorking() {
        if (LoadingPainter()) KeepShowing() = [this] {
            if (open_) open_ = AnswerWhileLoading();
            if (open_) PaintLoading();
        };
    }
    ~ShowWhileWorking() {
        KeepShowing() = nullptr;
        if (!open_) PostQuitMessage(0);
    }
    ShowWhileWorking(const ShowWhileWorking&) = delete;
    ShowWhileWorking& operator=(const ShowWhileWorking&) = delete;

private:
    bool open_ = true;
};

// Work that goes on beside whatever the window's thread does next. Without a loading screen it is done at once, one thing after the other.
class BesideTheWindow {
public:
    explicit BesideTheWindow(std::function<bool()> work, bool beside = LoadingPainter() != nullptr) {
        if (!beside) { ok_ = work(); ready_ = true; return; }
        thread_ = std::thread([this, work = std::move(work)] { ok_ = work(); ready_ = true; });
    }
    ~BesideTheWindow() { if (thread_.joinable()) thread_.join(); }
    BesideTheWindow(const BesideTheWindow&) = delete;
    BesideTheWindow& operator=(const BesideTheWindow&) = delete;

    bool Wait() { // with the loading screen; the bar stays where it is
        bool closed = false;
        while (!ready_) {
            closed = !AnswerWhileLoading() || closed;
            if (!closed) PaintLoading();
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        if (thread_.joinable()) thread_.join();
        if (closed) PostQuitMessage(0);
        return ok_;
    }

private:
    std::thread thread_;
    std::atomic<bool> ready_{ false };
    bool ok_ = false;
};

inline bool WorkWhileDrawing(const std::function<bool()>& load) {
    PaintLoading();
    return BesideTheWindow(load).Wait();
}

inline bool& PreparingGraphics() { // the loading screen tells it
    static bool on = false;
    return on;
}

// The first time after an update a level's own shaders have to be made, and without them it has the wrong colours: the loading
// screen stays until they are there. `ready` says how far that is, 0..1.
inline void WaitForGraphics(const std::function<float()>& ready) {
    constexpr float kFrom = 0.80f, kTo = 0.97f; // of the bar
    const auto since = std::chrono::steady_clock::now();
    bool open = true;
    for (float done = ready(); done < 1.0f && open && std::chrono::steady_clock::now() - since < std::chrono::seconds(240); done = ready()) {
        PreparingGraphics() = true;
        LoadProgress() = kFrom + (kTo - kFrom) * done;
        open = AnswerWhileLoading();
        if (open) PaintLoading();
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    PreparingGraphics() = false;
    if (!open) PostQuitMessage(0);
}

} // namespace turncoat
