#pragma once

// The minimal-move hop's path cut (R106 2026-12-18 04:44:45: Emberblade acked 40 near teleports to its own spot in
// 4.9 s, "walk path 2 steps, hop set 1"). MovementAction::MinimalMove trimmed the walked steps with
// TravelPath::cutTo(*step), which finds the step by value: in a path whose steps repeat a point, the find stops at the
// first copy, nothing is erased, and each passive tick hops the bot to the same spot again (a hop of 0 yd costs no
// travel time, so the next-teleport clock never waits). AiPlayerbot.MinimalMoveHopCut (default 0) on: the leading
// steps the bot already stands on are dropped without a hop, and the walked steps are cut by position.
//
// Pure: no core includes. Test: tools/test_minimal_move_hop_policy.cpp.

#include <cstddef>

namespace TortoiseBots
{
namespace MinimalMoveHop
{

// A step this close to the bot (3D, yards) is where the bot stands: no hop to it.
constexpr float kSameSpotYd = 1.0f;

// The first step worth a hop: leading steps within kSameSpotYd of the bot are skipped. distSq(i): the squared
// distance from the bot to step i. Returns count when every step is the bot's own spot (nothing left to walk).
template <class DistSqFn>
std::size_t FirstHopStep(std::size_t count, DistSqFn distSq)
{
    std::size_t i = 0;
    while (i < count && distSq(i) < kSameSpotYd * kSameSpotYd)
        ++i;
    return i;
}

// The steps a cut before `keep` erases (all of them up to, not including, keep). By position, so repeated points
// cannot stop it short. keep past the end: every step.
inline std::size_t CutCount(std::size_t count, std::size_t keep)
{
    return keep < count ? keep : count;
}

} // namespace MinimalMoveHop
} // namespace TortoiseBots
