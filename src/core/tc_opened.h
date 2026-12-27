#pragma once

// To count what of TC nobody asks for: with TURNCOAT_OPENED=<file> everything that is read of its files, started or
// shown is listed there, once each. Without it this costs a look at a pointer.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <unordered_set>

namespace turncoat {

class TcOpenedList {
public:
    static TcOpenedList* Get() {
        static TcOpenedList list;
        return list.file_ ? &list : nullptr;
    }

    // One line "kind text", if it is new.
    void Note(char kind, const std::string& text) {
        if (First(std::hash<std::string>{}(text) * 31u + static_cast<uint64_t>(kind))) Write(std::string(1u, kind) + ' ' + text + '\n');
    }
    void Bytes(char kind, const uint8_t* bytes, size_t count, uint64_t at = 0u, const char* field = "") {
        uint64_t key = 1469598103934665603ull + static_cast<uint64_t>(kind);
        const auto mix = [&key](uint64_t v) { key = (key ^ v) * 1099511628211ull; key ^= key >> 29; };
        for (size_t i = 0; i < count; ++i) mix(bytes[i]);
        mix(at);
        for (const char* c = field; *c; ++c) mix(static_cast<uint8_t>(*c));
        if (!First(key)) return;
        std::string line(1u, kind);
        line += ' ';
        char digits[24];
        for (size_t i = 0; i < count; ++i) { std::snprintf(digits, sizeof(digits), "%02x", bytes[i]); line += digits; }
        std::snprintf(digits, sizeof(digits), " %llu ", static_cast<unsigned long long>(at));
        Write(line + digits + field + '\n');
    }

private:
    TcOpenedList() {
        char* name = nullptr;
        size_t length = 0;
        if (_dupenv_s(&name, &length, "TURNCOAT_OPENED") == 0 && name && *name) file_ = _fsopen(name, "ab", 0x40);
        std::free(name);
    }
    ~TcOpenedList() { if (file_) std::fclose(file_); }

    bool First(uint64_t key) {
        std::lock_guard<std::mutex> lock(mutex_);
        return seen_.insert(key).second;
    }
    void Write(const std::string& line) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::fwrite(line.data(), 1u, line.size(), file_);
        if (++lines_ % 512u == 0u) std::fflush(file_);
    }

    std::FILE* file_ = nullptr;
    uint32_t lines_ = 0;
    std::mutex mutex_;
    std::unordered_set<uint64_t> seen_;
};

} // namespace turncoat
