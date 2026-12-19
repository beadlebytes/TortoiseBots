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
