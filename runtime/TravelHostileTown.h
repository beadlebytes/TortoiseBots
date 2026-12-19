#pragma once
// H-2 (planner 2026-12-19; analyst high_area_2026-12-19: 4 hostile-town death loops from vendor/mail/gather picks):
// AiPlayerbot.TravelAvoidHostileTown (default 0, read once). 1: a masterless bot's travel destinations and rpg targets
// are refused when the relocate's own town test holds there (WorldPosition::IsGuardedHostileTownFor(bot) with its
// defaults: 60 yd, neutral-town bruisers included; MisplacedBotEligible logs that case as "area level 55"). The travel
// pick's older gate leaves neutral towns open; this switch closes them too. Counts per 10 minutes (BotManager):
// "travel hostile-town refused travel= (neutral= of them) rpg=".

#include <atomic>
#include <cstdint>

namespace TortoiseBots {
namespace TravelHostileTown {

bool On(); // BotManager.cpp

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
