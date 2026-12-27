#include "net_tc_letters.h"

namespace turncoat::net {

namespace {
constexpr size_t kPartOfReport = kMostLetter - 2u; // after the byte for what the letter is about and whether another part follows
constexpr size_t kMostReport = 256u * 1024u;
}

std::vector<Letter> WriteReport(const TcRoundReport& r) {
    HudWriter w;
    VisitReport(w, r);
    const std::vector<uint8_t>& all = w.to.Done();
    std::vector<Letter> out;
    for (size_t from = 0u; from < all.size(); from += kPartOfReport) {
        const size_t n = std::min(kPartOfReport, all.size() - from);
        HudWriter head;
        head.Kind(LetterAbout::Report, static_cast<uint32_t>(LetterAbout::Count));
        head.Flag(from + n == all.size()); // the last one
        Letter& l = out.emplace_back(head.to.Done());
        l.insert(l.end(), all.begin() + static_cast<std::ptrdiff_t>(from), all.begin() + static_cast<std::ptrdiff_t>(from + n));
    }
    return out;
}

void LettersRead::Open(const Letter& letter) {
    if (letter.empty()) return;
    HudReader io(letter.data(), letter.size());
    LetterAbout about{};
    io.Kind(about, static_cast<uint32_t>(LetterAbout::Count));
    if (about == LetterAbout::Deeds) {
        uint32_t n = 0u;
        io.Whole(n, 0, kDeedsPerLetter);
        std::vector<TcDeed> here(io.ok ? n : 0u);
        for (TcDeed& d : here) VisitDeed(io, d);
        if (io.Done()) deeds.insert(deeds.end(), here.begin(), here.end());
        return;
    }
    bool last = false;
    io.Flag(last);
    report_.insert(report_.end(), letter.begin() + 1, letter.end());
    if (report_.size() > kMostReport) report_.clear();
    if (!last) return;
    HudReader all(report_.data(), report_.size());
    TcRoundReport r;
    VisitReport(all, r);
    if (all.Done()) reports.push_back(std::move(r));
    report_.clear();
}

} // namespace turncoat::net
