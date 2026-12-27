#pragma once

// The game dresses up for Christmas: hats, bows, snow, a tree and a few jokes of the server. All of it is decoration, a
// match runs exactly the same without.

#include <cstdint>
#include <ctime>
#include <string_view>

namespace turncoat {

enum class HolidaySpirit : uint8_t { Off, Season, Always, Count }; // OptionsState::holiday_spirit; Season = 24 to 26 December

// The word after --holiday; `otherwise` without one
inline HolidaySpirit HolidaySpiritOf(std::string_view word, HolidaySpirit otherwise) {
    return word.empty() ? otherwise : word == "off" ? HolidaySpirit::Off : word == "on" ? HolidaySpirit::Always : HolidaySpirit::Season;
}

struct Holiday {
    bool on = false;
    bool christmas = false; // it is one of these days
    int year = 0;
};

inline Holiday HolidayOf(HolidaySpirit spirit, int year, int month, int day) {
    const bool christmas = month == 12 && day >= 24 && day <= 26;
    return { spirit == HolidaySpirit::Always || (spirit == HolidaySpirit::Season && christmas), christmas, year };
}

// What everybody goes by. Written by the main thread, when the program starts and when the player changes the option.
inline Holiday& HolidayNow() {
    static Holiday now;
    return now;
}

inline void SetHoliday(HolidaySpirit spirit) { // by the clock of this computer
    const std::time_t t = std::time(nullptr);
    std::tm day{};
    if (localtime_s(&day, &t) != 0) spirit = spirit == HolidaySpirit::Always ? spirit : HolidaySpirit::Off;
    HolidayNow() = HolidayOf(spirit, day.tm_year + 1900, day.tm_mon + 1, day.tm_mday);
}

} // namespace turncoat
