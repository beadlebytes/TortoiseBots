// `.bot make ... park` (WOW Desktop, R113): bots made at a gathering point waited 40-70 s for their group bind and
// acted as free pool bots meanwhile; one walked about 200 yd out and fought a Greater Fleshripper, so its summon was
// refused ("in combat 1 ... 813.9 yd from the lead"), and every one of them cost AI turns while it waited. A parked
// bot gets no AI turn until it is bound: in a group (the run leader's bind forms it) or held by a run. It still gets
// its turn when it is in a fight, dead or teleporting (it defends itself, releases, acks the transfer). A park ends
// after kParkMaxMs at most, so a bot nobody binds is a pool bot again. Pure policy: BotManager's pool scan asks it.
#pragma once

#include "BotTurnScheduler.h"

#include <cstdint>

namespace TortoiseBots {
namespace BotPark {

constexpr uint32_t kParkMaxMs = 600000; // 10 min

enum class Verdict : uint8_t
{
    Hold,     // no AI turn this pass
    RunTurn,  // a fight, a death or a teleport: its turn as usual, still parked
    Bound,    // in a group or a run: the park ends
    TimedOut, // kParkMaxMs passed: the park ends
};

inline Verdict Decide(bool inGroup, bool heldByRun, uint32_t parkedMs, TurnSituation situation)
{
    if (inGroup || heldByRun)
        return Verdict::Bound;
    if (parkedMs >= kParkMaxMs)
        return Verdict::TimedOut;
    if (situation == TurnSituation::Combat || situation == TurnSituation::Dead ||
        situation == TurnSituation::Teleport)
        return Verdict::RunTurn;
    return Verdict::Hold;
}

inline char const* ReleaseWhy(Verdict verdict)
{
    switch (verdict)
    {
        case Verdict::Bound:    return "bound";
        case Verdict::TimedOut: return "timed out";
        default:                return "held";
    }
}

} // namespace BotPark
} // namespace TortoiseBots
