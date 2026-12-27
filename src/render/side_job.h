#pragma once

#include <atomic>
#include <functional>
#include <thread>
#include <utility>

namespace turncoat::render {

// A thread that does one thing at a time beside its owner. Always the same one: what it keeps for itself is there again the next time.
class SideJob {
public:
    SideJob() : thread_([this] { Run(); }) {}
    ~SideJob() {
        Finish();
        Say(kEnds);
        thread_.join();
    }
    SideJob(const SideJob&) = delete;
    SideJob& operator=(const SideJob&) = delete;

    // What `work` looks at has to stay as it is until Finish() has come back
    void Begin(std::function<void()> work) {
        Finish();
        work_ = std::move(work);
        Say(kWorks);
    }
    void Finish() const { state_.wait(kWorks, std::memory_order_acquire); }

private:
    enum State : int { kIdle, kWorks, kEnds };

    void Say(State s) {
        state_.store(s, std::memory_order_release);
        state_.notify_all();
    }
    void Run() {
        for (;;) {
            state_.wait(kIdle, std::memory_order_acquire);
            if (state_.load(std::memory_order_acquire) == kEnds) return;
            work_();
            Say(kIdle);
        }
    }

    std::function<void()> work_;
    std::atomic<State> state_{ kIdle };
    std::thread thread_; // the last one: all it needs is there before it
};

} // namespace turncoat::render
