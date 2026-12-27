#pragma once

// Draws on a thread of its own. Render only hands the picture over: while it is drawn, the window's thread goes on to the next step of the match.
// Until Finish() has come back the picture given to Render must stay as it is. All other calls finish it first and then run on the caller's thread,
// so the renderer behind this one never works for two threads at once and has to know nothing.

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include <windows.h>

#include "../core/engine_interfaces.h"
#include "../core/stage_clock.h"

namespace turncoat::render {

class DrawingThread final : public IRenderer {
public:
    explicit DrawingThread(std::unique_ptr<IRenderer> real) : real_(std::move(real)), thread_([this] { Run(); }) {}
    ~DrawingThread() override {
        Finish();
        ends_ = true;
        SetEvent(begin_);
        thread_.join();
        CloseHandle(begin_);
        CloseHandle(done_);
    }
    DrawingThread(const DrawingThread&) = delete;
    DrawingThread& operator=(const DrawingThread&) = delete;

    // Before the keys for the next picture are read. Where the graphics card or the screen is what everything waits for, nothing is won by reading them
    // while the last picture is still drawn: they would only be older when they are seen. Then that picture is finished first. -> how long that took, ms
    float NextPicture() {
        // Finish() waits in a way that makes Windows take the window for one that hangs, five seconds after the last key or movement of the mouse, though
        // its messages are asked for with every picture. Asked for by the handle of the window, they count.
        if (MSG msg; window_) PeekMessageA(&msg, window_, 0u, 0u, PM_NOREMOVE);
        if (!one_by_one_ || !picture_) return 0.0f;
        const auto before = Clock::now();
        Finish();
        return std::chrono::duration<float, std::milli>(Clock::now() - before).count();
    }

    void Render(const RenderFrameData& frame) override {
        Finish();
        if (!frame.render_3d_world) { // a page: it is quickly drawn, and whoever shows it may throw it away at once
            real_->Render(frame);
            stats_ = real_->GetRenderPerfStats();
            return;
        }
        picture_ = &frame;
        handed_ = Clock::now();
        SetEvent(begin_);
    }
    void Finish() const {
        if (!picture_) return;
        const float beside = std::chrono::duration<float, std::milli>(Clock::now() - handed_).count();
        // The driver may want something of the window while it shows a picture: what other threads send to it is answered here
        while (MsgWaitForMultipleObjectsEx(1u, &done_, INFINITE, QS_SENDMESSAGE, 0u) != WAIT_OBJECT_0) {
            MSG msg;
            PeekMessageA(&msg, nullptr, 0u, 0u, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        }
        picture_ = nullptr;
        stats_ = real_->GetRenderPerfStats();
        constexpr float kNew = 1.0f / 16.0f, kLittle = 0.5f; // of the average; ms
        waited_ += (stats_.waited_ms - waited_) * kNew;
        if (!one_by_one_) beside_ += (beside - beside_) * kNew;
        one_by_one_ = waited_ > (one_by_one_ ? kLittle : beside_ + kLittle);
    }

    bool Init(void* hwnd, uint32_t width, uint32_t height, const LoadedLevel& level, std::string* out_error) override {
        Finish();
        window_ = static_cast<HWND>(hwnd);
        return real_->Init(hwnd, width, height, level, out_error);
    }
    bool ReloadLevel(const LoadedLevel& level, std::string* out_error) override { Finish(); return real_->ReloadLevel(level, out_error); }
    void ApplyOptions(const OptionsState& opts) override { Finish(); real_->ApplyOptions(opts); }
    void Resize(uint32_t width, uint32_t height) override { Finish(); real_->Resize(width, height); }
    bool CaptureScreenshotBmp(const std::string& path) override { Finish(); return real_->CaptureScreenshotBmp(path); }
    bool CaptureScreenshotPng(const std::string& path) override { Finish(); return real_->CaptureScreenshotPng(path); }
    void Shutdown() override { Finish(); real_->Shutdown(); }

    const char* BackendName() const override { return real_->BackendName(); }
    // Of the last picture that is finished: nobody waits for numbers
    RenderPerfStats GetRenderPerfStats() const override { return stats_; }
    SkinningRuntimeStats GetSkinningRuntimeStats() const override { Finish(); return real_->GetSkinningRuntimeStats(); }
    float MaterialsReady() const override { Finish(); return real_->MaterialsReady(); }

private:
    using Clock = std::chrono::steady_clock;

    void Run() {
        SetThreadDescription(GetCurrentThread(), L"drawing");
        StageClock::ThisThreadDraws();
        while (WaitForSingleObject(begin_, INFINITE) == WAIT_OBJECT_0 && !ends_) {
            StageClock::Mark("drawing: waiting for a picture");
            real_->Render(*picture_);
            StageClock::Mark("drawing: the rest");
            SetEvent(done_);
        }
    }

    std::unique_ptr<IRenderer> real_;
    HWND window_ = nullptr;
    // All of this belongs to the caller's thread; the other one looks at it only between the two events. A call that only asks something finishes too
    mutable const RenderFrameData* picture_ = nullptr;
    bool ends_ = false;
    mutable bool one_by_one_ = false;
    mutable RenderPerfStats stats_{};
    Clock::time_point handed_{};
    mutable float waited_ = 0.0f, beside_ = 0.0f; // ms, on average: for the card or the screen; what was done here while a picture was drawn
    HANDLE begin_ = CreateEventA(nullptr, FALSE, FALSE, nullptr), done_ = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    std::thread thread_; // the last one: all it needs is there before it
};

} // namespace turncoat::render
