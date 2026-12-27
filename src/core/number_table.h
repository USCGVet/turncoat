#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace turncoat {

// Numbers that lead to other numbers for the length of a picture: to forget all of them costs nothing, and it keeps its memory
class NumberTable {
public:
    void Clear() {
        count_ = 0u;
        if (++round_ == 0u) { // after four billion pictures the oldest marks would count again
            slots_.assign(slots_.size(), {});
            round_ = 1u;
        }
    }
    const uint32_t* Find(uint32_t number) const { // null: not there
        if (count_ == 0u) return nullptr;
        const Slot& s = slots_[SlotOf(number)];
        return s.round == round_ ? &s.to : nullptr;
    }
    // Leads `number` to `to` unless it leads somewhere already -> where it leads now
    uint32_t& Add(uint32_t number, uint32_t to) {
        if ((count_ + 1u) * 2u > slots_.size()) Grow();
        Slot& s = slots_[SlotOf(number)];
        if (s.round != round_) {
            s = { number, round_, to };
            ++count_;
        }
        return s.to;
    }

private:
    struct Slot { uint32_t number = 0u, round = 0u, to = 0u; };

    size_t SlotOf(uint32_t number) const { // its own, or the empty one it would get
        const size_t mask = slots_.size() - 1u;
        size_t i = (number * 2654435769u >> 7) & mask;
        while (slots_[i].round == round_ && slots_[i].number != number) i = (i + 1u) & mask;
        return i;
    }
    void Grow() {
        std::vector<Slot> old(slots_.empty() ? 256u : slots_.size() * 2u);
        old.swap(slots_);
        for (const Slot& s : old) if (s.round == round_) slots_[SlotOf(s.number)] = s;
    }

    std::vector<Slot> slots_; // a power of two of them, at most half full; those of other rounds are empty
    uint32_t round_ = 1u;
    size_t count_ = 0u;
};

} // namespace turncoat
