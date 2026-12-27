#pragma once

// Where the player's own Turncoat and Turncoat are installed. This program contains no files of either game and reads
// everything from them, so it needs both. Nothing in here opens a window or writes a file: the clients ask the player
// (src/app/required_games.h), programs that run without a person end with a text and an exit code.
//
// To try out what happens without a game: TURNCOAT_HIDE_GAMES=tc2,tc makes the search find nothing by itself.
// Folders that somebody names still count.

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace turncoat::assets {

enum class OwnGame : uint8_t { TurncoatClassic, Turncoat };

struct GamePlace {
    enum class From : uint8_t { CommandLine, Ini, Environment, Picked, Registry, Usual };
    From from = From::Usual;
    std::filesystem::path folder; // empty: the registry has no entry
};

struct GameFolder {
    OwnGame game = OwnGame::Turncoat;
    std::filesystem::path folder;  // empty: not found
    std::wstring missing;          // the game is in the folder, but this file of it is not
    std::string root;              // the folder as the loaders take it; empty: they cannot read its name
    std::vector<GamePlace> looked; // every place that was looked at, in that order

    bool Ready() const { return missing.empty() && !root.empty(); }
    bool NoMetro() const;          // installed, but Operation Metro is not there
};

struct OwnGames {
    GameFolder tc2{ OwnGame::TurncoatClassic, {}, {}, {}, {} };
    GameFolder tc{ OwnGame::Turncoat, {}, {}, {}, {} };
    bool Ready() const { return tc2.Ready() && tc.Ready(); }
};

// The exit code of every program that ends because a game is missing
inline constexpr int kGameMissingExitCode = 20;

// Looks for a game: folders somebody named, then TC2_ROOT or TC_ROOT, the registry entry of its installer, the usual folders.
GameFolder FindOwnGame(OwnGame game, const std::filesystem::path& by_command_line = {}, const std::filesystem::path& by_ini = {});

// The parts of it. LookForGame ends at the first folder that has every file the loaders cannot do without (then true) and
// otherwise keeps the first one that at least holds the game.
std::vector<GamePlace> UsualPlaces(OwnGame game, const std::vector<std::filesystem::path>& drives);
bool LookForGame(GameFolder& g, const std::vector<GamePlace>& places);

// The game in a folder the player chose, or just above or below it
GameFolder GameInPickedFolder(OwnGame game, const std::filesystem::path& picked);

// Folder names as text: arguments come in the code page of the computer, turncoat.ini is UTF-8 or, from older versions, that code page.
std::filesystem::path PathFromArgument(const std::string& text);
std::filesystem::path PathFromIni(const std::string& text);
std::string PathForIni(const std::filesystem::path& folder);

// Which expansions of TC are installed: bit 0 = Xpack1 (Back to Karkand), bit 1 = Xpack2 (Close Quarters) and so on
uint32_t TcExpansions(const std::filesystem::path& tc_folder);

// What to tell the player when games.Ready() is false
std::wstring MissingGamesTitle(const OwnGames& games);
std::wstring MissingGamesText(const OwnGames& games);
std::wstring LookedForText(const OwnGames& games);
std::wstring WrongFolderText(const GameFolder& result, const std::filesystem::path& picked);
const wchar_t* GameName(OwnGame game);

// One line per game on stdout, or everything about the missing ones on stderr
void SayOwnGames(const OwnGames& games);

// For programs that run without a person (the server, the tests): fills in the two folders, looking for those that are empty.
// False: one is missing and stderr says which; the program then ends with kGameMissingExitCode.
bool RequireOwnGames(std::string& tc2_root, std::string& tc_root);
bool RequireOwnGames();

} // namespace turncoat::assets
