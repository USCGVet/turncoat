#pragma once

// Runs work(0) .. work(count - 1) on all cores and comes back when everything is done. For work whose result does not depend on the order.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace turncoat {

template <class Work>
void OnAllCores(size_t count, Work&& work, bool really = true) {
    std::atomic<size_t> next{ 0u };
    std::exception_ptr failed;
    std::mutex failing;
    const auto run = [&] {
        try {
            for (size_t i = next++; i < count; i = next++) work(i);
        } catch (...) {
            next = count;
            const std::lock_guard<std::mutex> lock(failing);
            if (!failed) failed = std::current_exception();
        }
    };
    std::vector<std::thread> threads;
    const size_t most = really ? std::min<size_t>(count, std::max(1u, std::thread::hardware_concurrency())) : 1u;
    for (size_t t = 1u; t < most; ++t) threads.emplace_back(run);
    run();
    for (std::thread& t : threads) t.join();
    if (failed) std::rethrow_exception(failed);
}

} // namespace turncoat
