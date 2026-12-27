#include "ai_json.h"

namespace turncoat::ai {
namespace {

constexpr int kDeepest = 24;

struct Reader {
    std::string_view t;
    size_t at = 0u;

    void Space() { while (at < t.size() && (t[at] == ' ' || t[at] == '\t' || t[at] == '\n' || t[at] == '\r')) ++at; }
    bool Is(char c) { if (at < t.size() && t[at] == c) { ++at; return true; } return false; }
    bool Word(std::string_view w) { if (t.substr(at, w.size()) != w) return false; at += w.size(); return true; }
    size_t Digits() { const size_t from = at; while (at < t.size() && t[at] >= '0' && t[at] <= '9') ++at; return at - from; }

    bool Hex(uint32_t& out) {
        if (t.size() - at < 4u) return false;
        out = 0u;
        for (int k = 0; k < 4; ++k) {
            const char c = t[at++];
            const int v = c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1));
            if (v < 0) return false;
            out = out * 16u + static_cast<uint32_t>(v);
        }
        return true;
    }
    static void Utf8(uint32_t c, std::string& out) {
        const auto put = [&](uint32_t v) { out.push_back(static_cast<char>(static_cast<uint8_t>(v))); };
        if (c < 0x80u) return put(c);
        if (c < 0x800u) { put(0xC0u | (c >> 6u)); return put(0x80u | (c & 0x3Fu)); }
        if (c < 0x10000u) { put(0xE0u | (c >> 12u)); put(0x80u | ((c >> 6u) & 0x3Fu)); return put(0x80u | (c & 0x3Fu)); }
        put(0xF0u | (c >> 18u)); put(0x80u | ((c >> 12u) & 0x3Fu)); put(0x80u | ((c >> 6u) & 0x3Fu)); put(0x80u | (c & 0x3Fu));
    }
    bool String(std::string& out) {
        out.clear();
        if (!Is('"')) return false;
        while (at < t.size()) {
            const char c = t[at++];
            if (c == '"') return true;
            if (static_cast<uint8_t>(c) < 0x20u) return false;
            if (c != '\\') { out.push_back(c); continue; }
            if (at >= t.size()) return false;
            switch (t[at++]) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                uint32_t a = 0u, b = 0u;
                if (!Hex(a)) return false;
                if (a >= 0xD800u && a < 0xDC00u) { // two halves of one sign
                    if (!Word("\\u") || !Hex(b) || b < 0xDC00u || b > 0xDFFFu) return false;
                    a = 0x10000u + ((a - 0xD800u) << 10u) + (b - 0xDC00u);
                } else if (a >= 0xDC00u && a <= 0xDFFFu) {
                    return false;
                }
                Utf8(a, out);
                break;
            }
            default: return false;
            }
        }
        return false;
    }
    bool Number(std::string& out) {
        const size_t from = at;
        Is('-');
        if (!Is('0') && Digits() == 0u) return false;
        if (Is('.') && Digits() == 0u) return false;
        if (Is('e') || Is('E')) {
            if (!Is('+')) Is('-');
            if (Digits() == 0u) return false;
        }
        out = t.substr(from, at - from);
        return true;
    }
    bool Value(Json& out, int deep) {
        if (deep > kDeepest) return false;
        Space();
        if (at >= t.size()) return false;
        const char c = t[at];
        if (c == '"') { out.kind = Json::Kind::String; return String(out.text); }
        if (c == 't' || c == 'f') { out.kind = Json::Kind::Bool; out.yes = c == 't'; return Word(c == 't' ? "true" : "false"); }
        if (c == 'n') { out.kind = Json::Kind::Null; return Word("null"); }
        if (c != '[' && c != '{') { out.kind = Json::Kind::Number; return Number(out.text); }
        const bool object = c == '{';
        const char end = object ? '}' : ']';
        out.kind = object ? Json::Kind::Object : Json::Kind::Array;
        ++at;
        Space();
        if (Is(end)) return true;
        for (;;) {
            if (object) {
                std::string key;
                Space();
                if (!String(key)) return false;
                Space();
                if (!Is(':')) return false;
                out.keys.push_back(std::move(key));
            }
            out.items.emplace_back();
            if (!Value(out.items.back(), deep + 1)) return false;
            Space();
            if (Is(end)) return true;
            if (!Is(',')) return false;
        }
    }
};

} // namespace

bool Json::Read(std::string_view text, Json& out) {
    out = {};
    Reader r{ text };
    if (!r.Value(out, 0)) return false;
    r.Space();
    return r.at == text.size();
}

const Json* Json::Find(std::string_view key) const {
    for (size_t k = 0u; k < keys.size() && k < items.size(); ++k) if (keys[k] == key) return &items[k];
    return nullptr;
}

std::string Json::Text(std::string_view key) const {
    const Json* const v = Find(key);
    return v != nullptr && v->kind == Kind::String ? v->text : std::string{};
}

std::string Json::Write() const {
    switch (kind) {
    case Kind::Bool: return yes ? "true" : "false";
    case Kind::Number: return text;
    case Kind::String: return Quoted(text);
    case Kind::Array:
    case Kind::Object: {
        const bool object = kind == Kind::Object;
        std::string t(1u, object ? '{' : '[');
        for (size_t k = 0u; k < items.size(); ++k) {
            if (k > 0u) t += ',';
            if (object) t += Quoted(keys[k]) + ':';
            t += items[k].Write();
        }
        return t + (object ? '}' : ']');
    }
    default: return "null";
    }
}

std::string Quoted(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string t = "\"";
    for (const char c : text) {
        const uint8_t v = static_cast<uint8_t>(c);
        if (c == '"' || c == '\\') { t += '\\'; t += c; }
        else if (c == '\n') t += "\\n";
        else if (v < 0x20u) { t += "\\u00"; t += kHex[v >> 4u]; t += kHex[v & 15u]; }
        else t += c;
    }
    return t + '"';
}

} // namespace turncoat::ai
