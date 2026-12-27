#pragma once

// Which key does what. One table holds everything a key can do, in the groups of TC's page, with the keys it has to begin with.
// The window reports what is pressed, and the rest of the program asks for what the player does, never for a key.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace turncoat {
struct PlayerInputState;
}

namespace turncoat::input {

// 0 = none, up to 255 = the key codes of Windows, which has the mouse buttons among them, and then the wheel
using KeyCode = uint16_t;
inline constexpr KeyCode kNoKey = 0u, kMouseLeft = 0x01u, kKeyEscape = 0x1Bu, kKeyDelete = 0x2Eu, kWheelUp = 256u, kWheelDown = 257u;
inline constexpr size_t kKeyCodes = 258u;

enum class KeyGroup : uint8_t { Foot, Land, Jet, Heli, Common, Extra, Count };

enum class Act : uint8_t {
    Forward, Back, Left, Right,
    Up, Down,                       // jump and crouch, in an aircraft more and less lift
    CrouchHold, Prone, Sprint, Breath, Fire, Zoom, Reload, Mode, Melee, Grenade, Light, Interact,
    ItemUp, ItemDown, Item1, Item2, Item3, Item4, Item5, Item6, Item7, Item8, Item9,
    Radar, Flares, Camera, Thermal, Seat1, Seat2,
    Spot, Scores, ChatAll, ChatTeam, ChatSquad, Map,
    Outside, GiveUp, FreeCamera, Fps, Screenshot, Rose, Artillery, Uav, Laser,
    View1, View2, View3, Weather, Inspector, Lab, WakeIsland, Archipelago, MoreBots, FewerBots
};

inline constexpr uint8_t kOnTc = 1u, kOnTc2 = 2u, kOnBoth = 3u;

struct KeyRow {
    KeyGroup group;
    Act act;
    uint8_t maps;                   // where it does something
    bool listed;                    // on the page; the others give way without a word when somebody wants their key
    const char* ini;
    const char* id;                 // TC's text ...
    const char* text;               // ... and the same in English
    std::array<KeyCode, 2> keys;
};
inline constexpr size_t kKeyRows = 96u;
std::span<const KeyRow, kKeyRows> KeyTable();

// The player's own keys. Whatever is as in the table is not in here, so these are the ones to save.
struct KeyBindings {
    static constexpr KeyCode kAsInTable = 0xFFFFu;
    std::array<std::array<KeyCode, 2>, kKeyRows> own;

    KeyBindings() { for (auto& row : own) row.fill(kAsInTable); }
    KeyCode Key(size_t row, size_t column) const;
    void Set(size_t row, size_t column, KeyCode key);
    // The rows that would answer to `key` together with `row`. Two that share a key in the table may share any.
    std::vector<size_t> Taken(size_t row, KeyCode key) const;
    // `row` gets the key and whoever had it goes without, or takes over the one that `row` had in this column.
    void Give(size_t row, size_t column, KeyCode key, bool swap);
    bool CanSwap(size_t row, size_t column, KeyCode key) const;
    friend bool operator==(const KeyBindings&, const KeyBindings&) = default;
};

struct KeyName {
    const char* id = "";            // TC's text for it, if it has one
    std::string text;
};
KeyName NameOf(KeyCode key);
bool Bindable(KeyCode key);

// The [Keys] section of the ini file: "crouch = CTRL, MOUSE4"
std::string KeysToIni(const KeyBindings& keys);
bool KeyFromIni(KeyBindings& keys, std::string_view name, std::string_view value);
bool KeyOfIniName(std::string_view name, KeyCode& out); // of one key, as it stands there

// What is pressed. Once a frame whatever came in since the last one becomes this frame's.
class Keys {
public:
    KeyBindings bound;
    bool listening = false;         // the page waits for a key: [Alt] is one as well then, and no key does what it is for

    void Press(KeyCode key, bool again = false);
    void Release(KeyCode key);
    void ReleaseAll();
    void Wheel(int travel);         // small steps are summed up to whole notches, and turning back starts afresh
    void ForgetWheel() { travel_ = 0; }
    void NextFrame();
    // Which group counts, on which maps, and whether somebody is typing: then keys that write are no keys
    void Stand(KeyGroup group, bool tc_map, bool typing);

    bool Held(Act act) const;
    int Pressed(Act act) const;     // how often, since a wheel can turn by more than one notch
    bool IsDown(KeyCode key) const { return key < kKeyCodes && down_[key]; }
    bool Hit(KeyCode key) const { return key < kKeyCodes && hits_[key] != 0u; }
    bool AnyDown() const;
    int Digit() const;              // 1-9 as just pressed, for lists that have such numbers, otherwise 0
    KeyCode Struck() const { return struck_; } // the first key of this frame, whatever it is for
    bool WantsAlt() const;          // or Windows would keep [Alt] and [F10] to itself

    struct Player {
        bool aims = false;
        bool free_camera = true;    // [F] would move the camera, not the knife
        bool seats = false;         // in a vehicle by TC's rules: F1 to F8 are its seats, 1 to 9 and the wheel its weapons
    };
    void Fill(PlayerInputState& in, const Player& who) const;

    // A prompt names the key of the table; this is the player's own for the same thing
    KeyName Prompt(std::string_view key) const;
    std::string Prompts(std::string_view text) const; // the same for every "[E]" in a text of the TC2 maps; "{E}" is one without brackets

private:
    bool Counts(const KeyRow& row) const;
    bool Answers(const KeyRow& row, KeyCode key) const;

    KeyGroup group_ = KeyGroup::Foot;
    bool tc_ = true, typing_ = false;
    int travel_ = 0;
    KeyCode struck_ = kNoKey, next_struck_ = kNoKey;
    std::array<bool, kKeyCodes> down_{};
    std::array<uint8_t, kKeyCodes> hits_{}, next_{};
};

Keys& TheKeys();

} // namespace turncoat::input
