#pragma once

// Torn plaster round the holes of breakable walls. Worked out anew for every frame from the pieces the walls have lost, so it
// is the same for whoever joined a server, and the match knows nothing of it.

#include "../core/types.h"

namespace turncoat::render {

void AddWallEdges(RenderFrameData& frame, const LoadedLevel& level);

} // namespace turncoat::render
