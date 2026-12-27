#pragma once

#include <algorithm>
#include <thread>

#include "../sim/thread_pool.h"

namespace turncoat::render {

// Threads for what can be shared out while a picture is made. One thread at a time hands out work: the one that draws while a picture is drawn,
// the window's otherwise.
// They stay until the program ends: nobody waits for them on the way out.
inline sim::ThreadPool& Helpers() {
    static sim::ThreadPool& pool = *new sim::ThreadPool(std::clamp(std::thread::hardware_concurrency(), 1u, 12u));
    return pool;
}

} // namespace turncoat::render
