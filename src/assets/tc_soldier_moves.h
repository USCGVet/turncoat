#pragma once

// How Turncoat's soldiers move: standing, kneeling, lying, walking, running, sprinting, crawling, getting down and up, diving,
// jumping, stepping round, loading, throwing and falling. See tc_soldier_moves.cpp.

#include "tc_ant_decoder.h"
#include "../core/tc_rules.h"

namespace turncoat::assets {

// Whether assets/animations/soldier_moves.tcmove is there. Without it everything below does nothing, and the older clips play.
bool HasSoldierMoves();
const TcSkeleton& SoldierMovesSkeleton();

void FillSoldierMovesBank(TcSoldierAnimBank& bank);

// How far somebody gets who throws themselves down out of a sprint, and when: as in the movement itself.
void TeachTheDive(TcMovementRules& rules);

// Where every bone is in this state, next to the one it hangs on. `kind` changes whenever the body goes over to something else.
void PoseSoldier(const SoldierAntState& state, std::vector<BoneTrs>& pose, const char** what = nullptr, uint32_t* kind = nullptr);

// Lets one movement go over into the next: the hands stay on the gun and the feet on the ground meanwhile.
void CarrySoldierOver(TcPoseBlend& blend, const SoldierAntState& state, std::vector<BoneTrs>& pose, uint32_t kind, float dt);

// The arms of the models hang in another way than those of the skeleton they came with. This finds them by their shape and puts
// them onto the arms of the new skeleton, fingers and all. False: no arms found, nothing changed.
bool FitSoldierArms(LoadedMesh& mesh);

} // namespace turncoat::assets
