#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <immintrin.h>
#include <thread>
#include <type_traits>
#include <vector>

namespace turncoat::sim {

// High-throughput, zero-allocation-per-tick parallel execution pool tuned for
// Intel Core i9-14900KF (8 P-cores / 16 E-cores = 32 logical threads).
//
// Dynamic atomic chunk grabbing naturally balances P-cores and E-cores, while
// cache-line-padded generation barriers keep parallel_for latency sub-10us.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // intentional cache-line alignment padding
#endif

// Numbers below a float's normal range cost the processor over a hundred cycles each, and nobody here needs them: they
// count as zero while this lives. Every thread has to agree on that, or the outcome would depend on who did the work.
class TinyIsZero {
public:
    TinyIsZero() : before_(_mm_getcsr()) { _mm_setcsr(before_ | 0x8040u); }
    ~TinyIsZero() { _mm_setcsr(before_); }
    TinyIsZero(const TinyIsZero&) = delete;
    TinyIsZero& operator=(const TinyIsZero&) = delete;

private:
    unsigned int before_;
};

class ThreadPool {
public:
    explicit ThreadPool(uint32_t num_threads = 0) {
        if (num_threads == 0) {
            num_threads = std::thread::hardware_concurrency();
            if (num_threads == 0) num_threads = 1;
        }
        num_threads_ = std::max(1u, std::min(num_threads, 64u));
        workers_.reserve(num_threads_ > 1u ? num_threads_ - 1u : 0u);
        for (uint32_t w = 1; w < num_threads_; ++w) {
            workers_.emplace_back([this, w]() { worker_loop(w); });
        }
    }

    ~ThreadPool() {
        shutdown_.store(true, std::memory_order_seq_cst);
        generation_.fetch_add(1u, std::memory_order_seq_cst);
        generation_.notify_all();
        for (auto& t : workers_) {
            if (t.joinable()) t.join();
        }
    }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    uint32_t thread_count() const { return num_threads_; }

    // Executes fn(uint32_t worker_id, uint32_t begin, uint32_t end) over [0, count).
    // Zero heap allocations per call. Calling thread participates as worker 0.
    template <typename Fn>
    void parallel_for(uint32_t count, uint32_t grain, Fn&& fn) {
        if (count == 0) return;
        const TinyIsZero quick;
        if (num_threads_ == 1 || count <= grain) {
            fn(0u, 0u, count);
            return;
        }

        begin(count, grain, fn);
        finish();
    }

    // The same in two halves: the workers start, and the caller does something else until it comes to finish() and takes its share of what is left.
    // Until then fn has to stay, and this pool gets nothing else to do.
    template <typename Fn>
    void begin(uint32_t count, uint32_t grain, Fn& fn) {
        task_ = { const_cast<void*>(static_cast<const void*>(std::addressof(fn))), count, std::max(1u, grain) };
        active_trampoline_ = [](void* ctx, uint32_t wid, std::atomic<uint32_t>& cursor) {
            const Task t = *static_cast<const Task*>(ctx);
            for (;;) {
                const uint32_t b = cursor.fetch_add(t.grain, std::memory_order_relaxed);
                if (b >= t.total) break;
                const uint32_t e = std::min(b + t.grain, t.total);
                (*static_cast<Fn*>(t.fn))(wid, b, e);
            }
        };
        active_ctx_ = &task_;
        cursor_.store(0u, std::memory_order_relaxed);
        total_.store(count, std::memory_order_relaxed);
        open_.store(true, std::memory_order_seq_cst);
        generation_.fetch_add(1u, std::memory_order_seq_cst);
        wake_two();
    }
    void finish() {
        const TinyIsZero quick;
        // The caller takes its share as worker 0
        active_trampoline_(active_ctx_, 0u, cursor_);

        // Nothing is left to hand out. Whoever is still inside finishes the last piece; whoever wakes up only now
        // finds the door closed and touches nothing, so nobody has to wait for them.
        open_.store(false, std::memory_order_seq_cst);
        uint32_t spins = 0;
        while (inside_.load(std::memory_order_seq_cst) != 0u) {
            if (++spins < 4096u) {
                _mm_pause();
            } else {
                std::this_thread::yield();
            }
        }
    }

private:
    using TrampolineFn = void (*)(void*, uint32_t, std::atomic<uint32_t>&);
    struct Task { void* fn = nullptr; uint32_t total = 0u, grain = 1u; };

    // Everybody who wakes up wakes two more, so the caller does not pay for all of them
    void wake_two() {
        for (int k = 0; k < 2 && sleeping_workers_.load(std::memory_order_seq_cst) > 0u; ++k) generation_.notify_one();
    }

    void worker_loop(uint32_t wid) {
        const TinyIsZero quick;
        uint64_t seen_gen = 0;
        for (;;) {
            uint64_t cur_gen = generation_.load(std::memory_order_acquire);
            for (int s = 0; s < 1024 && cur_gen == seen_gen; ++s) {
                _mm_pause();
                cur_gen = generation_.load(std::memory_order_acquire);
            }
            const bool slept = cur_gen == seen_gen;
            if (slept) {
                sleeping_workers_.fetch_add(1u, std::memory_order_seq_cst);
                generation_.wait(seen_gen, std::memory_order_seq_cst);
                sleeping_workers_.fetch_sub(1u, std::memory_order_seq_cst);
                cur_gen = generation_.load(std::memory_order_acquire);
            }

            if (shutdown_.load(std::memory_order_acquire)) return;
            seen_gen = cur_gen;

            // First inside, then a look whether the door is open: the caller closes it before it counts who is inside
            inside_.fetch_add(1u, std::memory_order_seq_cst);
            if (open_.load(std::memory_order_seq_cst)) {
                if (slept && cursor_.load(std::memory_order_relaxed) < total_.load(std::memory_order_relaxed)) wake_two();
                active_trampoline_(active_ctx_, wid, cursor_);
            }
            inside_.fetch_sub(1u, std::memory_order_release);
        }
    }

    uint32_t                 num_threads_ = 1;
    std::vector<std::thread> workers_;

    alignas(64) std::atomic<uint64_t> generation_{0};
    alignas(64) std::atomic<uint32_t> cursor_{0};
    alignas(64) std::atomic<uint32_t> inside_{0};
    alignas(64) std::atomic<uint32_t> sleeping_workers_{0};
    alignas(64) std::atomic<bool>     open_{false};
    std::atomic<uint32_t>             total_{0};
    std::atomic<bool>                 shutdown_{false};

    TrampolineFn active_trampoline_ = nullptr;
    void*        active_ctx_ = nullptr;
    Task         task_;
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

} // namespace turncoat::sim
