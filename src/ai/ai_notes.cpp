#include "ai_notes.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <system_error>
#include <utility>

namespace turncoat::ai {
namespace {

namespace fs = std::filesystem;

constexpr uintmax_t kLargest = 1u << 20u;  // a file larger than that is none of ours
constexpr float kLooks = 2.0f;             // s between two looks at the files

std::string Trimmed(std::string s) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    while (!s.empty() && space(s.back())) s.pop_back();
    size_t k = 0u;
    while (k < s.size() && space(s[k])) ++k;
    return s.substr(k);
}

bool SameText(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}

std::string FileName(const std::string& map, const std::string& mode, uint8_t team) {
    std::string name = map + "_" + mode + (team == 2u ? "_RU" : "_US");
    for (char& c : name) if (std::isalnum(static_cast<unsigned char>(c)) == 0 && c != '_' && c != '-') c = '_';
    return name + ".txt";
}

} // namespace

sim::ThinkerNote ReadNote(const std::string& line) {
    sim::ThinkerNote n;
    std::string text = Trimmed(line);
    if (const size_t open = text.rfind('['); open != std::string::npos && open > 0u && text.back() == ']') {
        const std::string inside = text.substr(open + 1u, text.size() - open - 2u);
        text = Trimmed(text.substr(0u, open));
        for (size_t at = 0u; at <= inside.size();) {
            const size_t end = std::min(inside.find(',', at), inside.size());
            const std::string part = Trimmed(inside.substr(at, end - at));
            at = end + 1u;
            if (part.starts_with("by ")) {
                const size_t where = part.find(" at ");
                n.by = sim::PlainText(part.substr(3u, where == std::string::npos ? where : where - 3u), 32u);
                if (where != std::string::npos) n.at = sim::PlainText(part.substr(where + 4u), 8u);
            } else if (!part.empty()) {
                n.means = sim::PlainText(part, 24u);
                for (char& c : n.means) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
        }
    }
    n.text = sim::PlainText(text, sim::kLessonMost);
    return n;
}

std::string WriteNote(const sim::ThinkerNote& n) {
    std::string about = n.means;
    if (!n.by.empty()) about += (about.empty() ? "by " : ", by ") + n.by + (n.at.empty() ? "" : " at " + n.at);
    std::string text = n.text;
    std::replace(text.begin(), text.end(), '[', '('); // these are for what comes behind it
    std::replace(text.begin(), text.end(), ']', ')');
    if (!text.empty() && text.front() == '#') text.front() = ' ';
    return Trimmed(text) + (about.empty() ? "" : " [" + about + "]");
}

void Notes::KeepIn(fs::path folder) {
    if (folder == folder_) return;
    folder_ = std::move(folder);
    if (!map_.empty()) {
        const std::string map = std::exchange(map_, {});
        Open(map, mode_);
    }
}

void Notes::Open(const std::string& map, const std::string& mode) {
    if (map == map_ && mode == mode_) return;
    map_ = map;
    mode_ = mode;
    for (uint8_t team = 1u; team <= 2u; ++team) {
        Pages& p = pages_[team - 1u];
        p = {};
        if (folder_.empty() || map.empty()) continue;
        p.file = folder_ / FileName(map, mode, team);
        Read(p);
    }
    next_look_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(1000.0f * kLooks));
}

void Notes::Look() {
    const auto now = std::chrono::steady_clock::now();
    if (now < next_look_) return;
    next_look_ = now + std::chrono::milliseconds(static_cast<int>(1000.0f * kLooks));
    for (Pages& p : pages_) {
        if (p.file.empty()) continue;
        std::error_code ec;
        const bool there = fs::is_regular_file(p.file, ec);
        const auto changed = there ? fs::last_write_time(p.file, ec) : fs::file_time_type{};
        const uintmax_t size = there ? fs::file_size(p.file, ec) : 0u;
        if (!ec && (there != p.there || changed != p.changed || size != p.size)) Read(p);
    }
}

void Notes::Remember(Pages& p) {
    std::error_code ec;
    p.there = fs::is_regular_file(p.file, ec);
    p.changed = p.there ? fs::last_write_time(p.file, ec) : fs::file_time_type{};
    p.size = p.there ? fs::file_size(p.file, ec) : 0u;
}

void Notes::Read(Pages& p) {
    p.lines.clear();
    Remember(p);
    if (p.there && p.size <= kLargest) {
        std::ifstream in(p.file);
        for (std::string line; std::getline(in, line);) {
            if (p.lines.empty() && line.starts_with("\xEF\xBB\xBF")) line.erase(0u, 3u); // Notepad may put that in front
            Line l;
            const std::string text = Trimmed(line);
            if (!text.empty() && text.front() != '#') {
                l.says = ReadNote(text);
                l.note = !l.says.text.empty();
            }
            l.raw = std::move(line);
            p.lines.push_back(std::move(l));
        }
    }
    Gather(p);
}

void Notes::Gather(Pages& p) {
    auto all = std::make_shared<std::vector<sim::ThinkerNote>>();
    for (const Line& l : p.lines) if (l.note) all->push_back(l.says);
    p.notes = std::move(all);
}

bool Notes::Write(Pages& p, std::string* error) {
    if (p.file.empty()) return true;
    std::error_code ec;
    fs::create_directories(p.file.parent_path(), ec);
    fs::path fresh = p.file;
    fresh += ".new";
    bool good = false;
    {
        std::ofstream out(fresh, std::ios::trunc);
        for (const Line& l : p.lines) out << l.raw << "\n";
        out.flush();
        good = out.good();
    }
    if (good) fs::rename(fresh, p.file, ec); // takes the place of the old one
    if (!good || ec) {
        if (error != nullptr) *error = "the notebook " + p.file.string() + " cannot be written" + (ec ? ": " + ec.message() : std::string{});
        fs::remove(fresh, ec);
        return false;
    }
    Remember(p);
    return true;
}

bool Notes::Take(const sim::ThinkerNoteNews& news, std::string* error) {
    if (news.team != 1u && news.team != 2u) return false;
    next_look_ = {};
    Look(); // somebody may have written into it just now
    Pages& p = pages_[news.team - 1u];
    if (p.size > kLargest) return false;
    const auto same = [&](const Line& l) { return l.note && SameText(l.says.text, ReadNote(WriteNote(news.note)).text); };
    const auto it = std::find_if(p.lines.begin(), p.lines.end(), same);
    if (news.out) {
        if (it == p.lines.end()) return false;
        p.lines.erase(it);
    } else {
        const auto by_ai = [](const Line& l) { return l.note && l.says.by.starts_with("AI-"); };
        if (it != p.lines.end()) {
            if (it->says.means == news.note.means || news.note.means.empty()) return false; // they know that already
            p.lines.erase(it);                                                             // the same words, at another place
        } else if (static_cast<size_t>(std::count_if(p.lines.begin(), p.lines.end(), [](const Line& l) { return l.note; })) >= kMost) {
            if (const auto old = std::find_if(p.lines.begin(), p.lines.end(), by_ai); old != p.lines.end()) p.lines.erase(old);
            else if (news.note.by.starts_with("AI-")) return false; // full of what people have written
        }
        if (p.lines.empty()) {
            const std::string side = news.team == 2u ? "RU" : "US";
            for (const std::string& l : { "# What the AI players of the " + side + " know about " + map_ + " (" + mode_ + "). They read it in every match, a line is a note.",
                                          std::string("# Write, change and delete lines as you like, also while you are playing. In the chat of the game it is"),
                                          std::string("#   Qwen, remember: the side stairs are the best way to B"),
                                          std::string("#   Qwen, forget that"),
                                          std::string("# What stands in [ ] at the end is the spot it is about, by its name on the map card, and who has written it where. It may be missing."),
                                          std::string("") }) p.lines.push_back({ l, false, {} });
        }
        Line l;
        l.raw = WriteNote(news.note);
        l.says = ReadNote(l.raw);
        l.note = !l.says.text.empty();
        if (!l.note) return false;
        p.lines.push_back(std::move(l));
    }
    Gather(p);
    (void)Write(p, error);
    return true;
}

std::string Notes::Told(uint8_t team) const {
    std::string r;
    for (const sim::ThinkerNote& n : *Of(team)) {
        r += "- \"" + n.text + "\"";
        if (!n.means.empty() || !n.by.empty()) r += " (" + n.means + (n.means.empty() || n.by.empty() ? "" : ", ") + (n.by.empty() ? "" : n.by) + (n.at.empty() ? "" : " at " + n.at) + ")";
        r += "\n";
    }
    return r;
}

} // namespace turncoat::ai
