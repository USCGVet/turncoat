#pragma once

#include <cstddef>
#include <vector>

namespace turncoat {

// A list that is filled anew for every picture. It keeps its memory, and what Add() hands out still holds what was there
// before: whoever asks for places fills them.
template <class T>
class Refilled {
public:
    void clear() { n_ = 0u; }
    T* Add(size_t more) { // good until something else is added
        n_ += more;
        if (all_.size() < n_) all_.resize(n_ + n_ / 2u);
        return all_.data() + (n_ - more);
    }
    void push_back(const T& t) { *Add(1u) = t; }
    T& emplace_back() { return *Add(1u) = T{}; }

    size_t size() const { return n_; }
    bool empty() const { return n_ == 0u; }
    T& operator[](size_t i) { return all_[i]; }
    const T& operator[](size_t i) const { return all_[i]; }
    const T* data() const { return all_.data(); }

private:
    std::vector<T> all_;
    size_t n_ = 0u;
};

} // namespace turncoat
