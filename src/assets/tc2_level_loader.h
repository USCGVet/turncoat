#pragma once

#include "../core/engine_interfaces.h"
#include "vfs.h"

#include <array>
#include <string>

namespace turncoat::assets {

struct TcSoldierPartEntry;
struct TcSkeleton;

// Helper to mount the TC2/AIX2 priority archive stack for a given game root, mod, and map.
bool MountLevelVFS(const LoadLevelOptions& opts, VirtualFileSystem& out_vfs,
                   std::string* out_resolved_level_dir = nullptr,
                   std::string* out_error = nullptr);

// M2 & M3 test helpers (server-safe, zero D3D headers)
void CleanTcHelperSubmeshesForTest(LoadedMesh& mesh, bool strip_detached_opfor_mag = false);
void AttachMuzzleFlashToSoldierForTest(LoadedMesh& soldier);
bool AssembleSkinnedTcSoldierForTest(
    const std::array<TcSoldierPartEntry, 4>& parts,
    const TcSkeleton& skel_3p,
    const std::string& mesh_name,
    std::vector<TextureData>& level_textures,
    LoadedMesh& out_mesh);

} // namespace turncoat::assets
