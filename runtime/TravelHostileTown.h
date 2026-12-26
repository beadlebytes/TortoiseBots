#pragma once
// H-2 (planner 2026-12-19; analyst high_area_2026-12-19: 4 hostile-town death loops from vendor/mail/gather picks):
// AiPlayerbot.TravelAvoidHostileTown (default 0, read once), for a masterless bot's travel destinations and rpg
// targets, by the relocate's own town test (WorldPosition::IsGuardedHostileTownFor, 60 yd):
//   1 = towns guarded by the bot's enemy faction only (neutralTowns=false; the travel gate already did this, so 1 adds
//       the test to rpg targets, which had none). The value the planner runs: neutral towns (Booty Bay, Gadgetzan,
//       Ratchet, Everlook) stay open, they are where the world looks busy.
//   2 = neutral-town bruisers too (the relocate's default call): all of them, or with BruiserByReputation=1 only
//       the towns the bot is Hostile with.
// Counts per 10 minutes (BotManager): "travel hostile-town refused travel= (neutral= of them) rpg= mode=".

#include <atomic>
#include <cstdint>

namespace TortoiseBots {
namespace TravelHostileTown {

uint32_t Mode(); // BotManager.cpp: 0 off, 1 enemy-faction towns, 2 also neutral towns
inline bool On() { return Mode() != 0; }
inline bool NeutralToo() { return Mode() >= 2; }
// AiPlayerbot.BruiserByReputation (default 0, read once; BotManager.cpp). 1: the shared town test
// (WorldPosition::IsGuardedHostileTownFor, used by the relocate, the H-1 picker and the travel gates) counts a
// neutral-town bruiser only against a bot at war with, or Hostile or worse with, the town's faction. 0: all bots
// (the old rule, which made the relocate evict bots from neutral towns that welcome them: "area level 55").
bool BruiserByReputation();

// AiPlayerbot.LivingNearStayNeutralTown (default 0). Written on the world thread with the near stay's settings, about every
// 10 s; read on bot turns by the three checks of a place to stand in ChooseTravelTargetAction.cpp. 1: there, and only
// there, a neutral town's guard counts by the bot's standing, as with BruiserByReputation.
inline std::atomic<bool>& StayNeutralTown()
{
    static std::atomic<bool> on{false};  // T4: locked (atomics only)
    return on;
}

// Does a neutral town's guard within reach close the place for this bot? countThem: the caller asks about neutral towns at
// all. byStanding: only against a bot the town does not want; else against everybody, since those guards kill whoever
// fights in town. unwelcome(): is the bot at war with the guard's faction, or Hostile or worse? Asked only if it matters.
template <class Unwelcome>
bool NeutralGuardCloses(bool countThem, bool byStanding, Unwelcome&& unwelcome)
{
    return countThem && (!byStanding || unwelcome());
}

// Is the bot at war with the guard's faction, or Hostile or worse with it? No faction row: yes, to be safe. At war counts at
// any standing. A faction without a reputation list answers "not at war" and Neutral: such a guard does not attack first.
template <class AtWar, class Rank>
bool GuardFactionRefuses(bool factionKnown, AtWar&& atWar, Rank&& rank, int hostileRank)
{
    return !factionKnown || atWar() || static_cast<int>(rank()) <= hostileRank;
}

struct Counts
{
    std::atomic<uint32_t> travel{0};  // travel destinations refused by the town test
    std::atomic<uint32_t> neutral{0}; // of those, ones the older gate (neutral towns open) let through
    std::atomic<uint32_t> rpg{0};     // rpg targets refused
};

inline Counts& TheCounts()
{
    static Counts counts;  // T4: locked (atomics only)
    return counts;
}

} // namespace TravelHostileTown
} // namespace TortoiseBots
