#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace turncoat::render {

// Hands out the numbers from 0 to count - 1 to any number of threads, each once: first those somebody has asked for, then the others in
// their order. For the shaders of a level: what stands before the camera is compiled first.
class AskedFirst {
public:
    void Begin(size_t count) {
        state_ = std::make_unique<std::atomic<uint8_t>[]>(count);
        for (size_t i = 0u; i < count; ++i) state_[i] = kFree;
        count_ = count;
        next_ = 0u;
    }
    void Ask(size_t i) const {
        uint8_t free = kFree;
        if (i < count_) state_[i].compare_exchange_strong(free, kAsked);
    }
    size_t Next() { // the count when there are none left
        for (size_t i = 0u; i < count_; ++i) {
            uint8_t asked = kAsked;
            if (state_[i].compare_exchange_strong(asked, kTaken)) return i;
        }
        for (;;) {
            const size_t i = next_++;
            if (i >= count_) return count_;
            if (state_[i].exchange(kTaken) != kTaken) return i;
        }
    }

private:
    static constexpr uint8_t kFree = 0u, kAsked = 1u, kTaken = 2u;
    std::unique_ptr<std::atomic<uint8_t>[]> state_;
    size_t count_ = 0u;
    std::atomic<size_t> next_{ 0u };
};

} // namespace turncoat::render
