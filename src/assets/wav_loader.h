#pragma once

#include "../core/types.h"
#include "vfs.h"

#include <cstdint>
#include <string>

namespace turncoat::assets {

// Parses a standard RIFF/WAVE (.wav) file from raw memory into WavSoundData.
bool ParseWav(const uint8_t* bytes, size_t byte_len, WavSoundData& out_wav, const std::string& debug_name = "");

// Loads and parses a .wav file directly from VFS.
bool LoadWavFromVFS(const VirtualFileSystem& vfs, const std::string& virtual_path, WavSoundData& out_wav);

} // namespace turncoat::assets
