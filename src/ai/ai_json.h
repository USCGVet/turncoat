#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace turncoat::ai {

// As much JSON as the door needs (ai_door.h)
struct Json {
    enum class Kind : uint8_t { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool yes = false;
    std::string text;               // a string, or a number exactly as it was written
    std::vector<Json> items;        // of an array; the values of an object,
    std::vector<std::string> keys;  // and what they are called, as many

    static bool Read(std::string_view text, Json& out); // the whole text has to be one value
    const Json* Find(std::string_view key) const;       // null: there is no such thing
    std::string Text(std::string_view key) const;       // the string of that name, or nothing
    std::string Write() const;
};

std::string Quoted(std::string_view text);

} // namespace turncoat::ai
