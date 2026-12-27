#pragma once

#include <cstdlib>
#include <filesystem>
#include <string>

namespace turncoat {

// Per-user cache root for data derived from the player's own game installs
// (decoded audio, converted meshes/textures, compiled shaders).
//
// Derived game data must never sit next to the executable or inside the source
// tree: anything stored there ends up in release archives and repositories,
// which would redistribute content that belongs to the games' publisher.
// Keeping it under %LOCALAPPDATA% ties it to the machine that owns the install.
//
//   TURNCOAT_CACHE_DIR set  -> that directory
//   otherwise              -> %LOCALAPPDATA%\Turncoat\cache
//   no LOCALAPPDATA        -> <system temp>\Turncoat\cache
inline std::filesystem::path UserCacheRoot() {
    namespace fs = std::filesystem;
    auto read_env = [](const char* name) -> std::string {
        char* buf = nullptr;
        size_t len = 0;
        std::string out;
        if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr) {
            out.assign(buf);
            std::free(buf);
        }
        return out;
    };

    if (const std::string custom = read_env("TURNCOAT_CACHE_DIR"); !custom.empty()) {
        return fs::path(custom);
    }
    if (const std::string local = read_env("LOCALAPPDATA"); !local.empty()) {
        return fs::path(local) / "Turncoat" / "cache";
    }
    std::error_code ec;
    fs::path tmp = fs::temp_directory_path(ec);
    if (ec || tmp.empty()) tmp = fs::path(".");
    return tmp / "Turncoat" / "cache";
}

// Where the player's own progress is kept. The caches may be deleted at any time, this should not be.
inline std::filesystem::path UserDataRoot() {
    const std::filesystem::path cache = UserCacheRoot();
    return cache.filename() == "cache" ? cache.parent_path() : cache;
}

// Returns <UserCacheRoot>/<sub> as a string (the directory is not created here).
inline std::string UserCacheDir(const char* sub) {
    return (UserCacheRoot() / sub).string();
}

} // namespace turncoat
