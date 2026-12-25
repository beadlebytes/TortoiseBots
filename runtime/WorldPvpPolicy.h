#pragma once

// Open-world PvP seek rules for pool bots: which enemy players a bot holding
// the seek role may start a fight with. Level-gap odds come from the owner
// spec (never 5+ above; 4 apart or 5+ below 25 %, 3 -> 50 %, 2 -> 75 %,
// closer 100 %); the yes/no stays stable per (bot, target) pair for about
// two minutes so the bot does not re-roll every tick until it says yes.
//
// With AiPlayerbot.WorldPvpOddsSameLevel set, the settings' curve replaces those
// odds and a bot rolls once per meeting: the answer holds until the bot has not
// seen the target for WorldPvpOddsKeepMinutes.
//
// Pure and core-free, so tools/test_world_pvp_policy.cpp includes it directly.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace TortoiseBots
{

// A target this many levels above the bot, or more, is never attacked, whatever the settings say.
constexpr std::int32_t kWorldPvpNeverAbove = 5;

// Odds (0-100) of accepting a target `targetLevel - botLevel` levels apart.
// A return of 0 means never, 100 means always.
inline std::uint32_t WorldPvpLevelGapOdds(std::int32_t levelGap)
{
    if (levelGap >= kWorldPvpNeverAbove)
        return 0;
    std::int32_t const apart = levelGap < 0 ? -levelGap : levelGap;
    if (apart >= 4)
        return 25;
    if (apart == 3)
        return 50;
    if (apart == 2)
        return 75;
    return 100;
}

// Window in seconds during which one (bot, target) pair keeps its level-gap
// decision.
inline std::uint32_t WorldPvpLevelGapStabilitySeconds()
{
    return 120;
}

// True when a stored level-gap decision made at `decidedAtSec` still holds
// at `nowSec`.
inline bool WorldPvpLevelGapDecisionFresh(std::uint64_t decidedAtSec, std::uint64_t nowSec)
{
    if (nowSec < decidedAtSec)
        return true;
    return nowSec - decidedAtSec < WorldPvpLevelGapStabilitySeconds();
}

// The AiPlayerbot.WorldPvpOdds* settings: written on the world thread when the config is read, read on bot turns.
struct WorldPvpOddsConfig
{
    std::atomic<std::int32_t> sameLevel{-1}; // percent at the same level; -1 = off, the old odds above
    std::atomic<std::int32_t> perLevel{10};  // points less per level of difference
    std::atomic<std::int32_t> floor{5};      // never less than this for a target below the bot
    std::atomic<std::int32_t> keepMinutes{10};
};

inline WorldPvpOddsConfig& WorldPvpOdds()
{
    static WorldPvpOddsConfig config; // T4: locked (atomics)
    return config;
}

inline std::int32_t WorldPvpClampSameLevel(std::int32_t value) { return value < 0 ? -1 : std::min(value, 100); }
inline std::int32_t WorldPvpClampPoints(std::int32_t value) { return std::max(0, std::min(value, 100)); }
inline std::int32_t WorldPvpClampKeepMinutes(std::int32_t value) { return std::max(1, std::min(value, 1440)); }

// Odds (0-100) of the settings' curve for a target `levelGap` levels above (below: negative) the bot.
inline std::uint32_t WorldPvpCurveOdds(std::int32_t levelGap, std::int32_t sameLevel, std::int32_t perLevel, std::int32_t floor)
{
    if (levelGap >= kWorldPvpNeverAbove)
        return 0;
    std::int32_t const apart = levelGap < 0 ? -levelGap : levelGap;
    std::int32_t odds = std::max(0, sameLevel - perLevel * apart);
    if (levelGap < 0)
        odds = std::max(odds, floor);
    return static_cast<std::uint32_t>(std::min(odds, 100));
}

// The stored answers of one bot. `Slot` has targetGuidLow (0 = free), decidedAtSec, lastSeenSec and accept.
// True while the meeting an answer belongs to goes on.
template <class Slot>
bool WorldPvpMeetingHolds(Slot const& slot, std::uint32_t nowSec, std::uint32_t keepSec)
{
    return nowSec < slot.lastSeenSec || nowSec - slot.lastSeenSec < keepSec;
}

template <class Slot>
Slot* WorldPvpFindMeeting(Slot* slots, std::size_t count, std::uint32_t target, std::uint32_t nowSec, std::uint32_t keepSec)
{
    for (std::size_t i = 0; i < count; ++i)
        if (slots[i].targetGuidLow == target)
            return WorldPvpMeetingHolds(slots[i], nowSec, keepSec) ? &slots[i] : nullptr;
    return nullptr;
}

// The bot sees the target: a meeting that goes on is kept from now. One that ended stays ended.
template <class Slot>
void WorldPvpMeetingSeen(Slot* slots, std::size_t count, std::uint32_t target, std::uint32_t nowSec, std::uint32_t keepSec)
{
    if (Slot* slot = WorldPvpFindMeeting(slots, count, target, nowSec, keepSec))
        slot->lastSeenSec = nowSec;
}

// One of the two killed the other: the meeting is over, whatever the answer was.
template <class Slot>
void WorldPvpMeetingEnds(Slot* slots, std::size_t count, std::uint32_t target)
{
    for (std::size_t i = 0; i < count; ++i)
        if (target && slots[i].targetGuidLow == target)
            slots[i] = Slot{};
}

// Stores an answer in the target's own slot, else a free one, else the one not seen for longest. True when that
// dropped an answer that still held, so its target would be rolled again too early.
template <class Slot>
bool WorldPvpStoreAnswer(Slot* slots, std::size_t count, std::uint32_t target, std::uint32_t nowSec, std::uint32_t keepSec,
    bool accept)
{
    Slot* use = nullptr;
    for (std::size_t i = 0; i < count && !use; ++i)
        if (slots[i].targetGuidLow == target)
            use = &slots[i];
    for (std::size_t i = 0; i < count && !use; ++i) // a kill can free one in front of the target's own
        if (slots[i].targetGuidLow == 0)
            use = &slots[i];
    bool dropped = false;
    if (!use)
    {
        use = &slots[0];
        for (std::size_t i = 1; i < count; ++i)
            if (slots[i].lastSeenSec < use->lastSeenSec)
                use = &slots[i];
        dropped = WorldPvpMeetingHolds(*use, nowSec, keepSec);
    }
    use->targetGuidLow = target;
    use->decidedAtSec = nowSec;
    use->lastSeenSec = nowSec;
    use->accept = accept;
    return dropped;
}

struct WorldPvpAnswer
{
    bool accept = false;
    bool rolled = false;  // a new roll: write its log line
    bool dropped = false; // storing it dropped an answer that still held
};

// The answer for a target the bot could attack now. `chasing`: the bot's running chase is after this target, which
// stays a yes even when its answer is gone. `roll` gives 0-99 and is asked only for a new meeting with odds above 0.
template <class Slot, class Roll>
WorldPvpAnswer WorldPvpAskMeeting(Slot* slots, std::size_t count, std::uint32_t target, std::uint32_t nowSec,
    std::uint32_t keepSec, std::int32_t levelGap, std::uint32_t odds, bool chasing, Roll&& roll)
{
    WorldPvpAnswer answer;
    if (levelGap >= kWorldPvpNeverAbove)
        return answer;
    if (Slot* slot = WorldPvpFindMeeting(slots, count, target, nowSec, keepSec))
    {
        slot->lastSeenSec = nowSec;
        answer.accept = slot->accept;
        return answer;
    }
    if (!chasing && odds == 0)
        return answer;
    answer.rolled = !chasing;
    answer.accept = chasing || static_cast<std::uint32_t>(roll()) < odds;
    answer.dropped = WorldPvpStoreAnswer(slots, count, target, nowSec, keepSec, answer.accept);
    return answer;
}

// The "pvp minute" line, written while the curve is on.
struct WorldPvpMinute
{
    std::atomic<std::uint32_t> rolls{0};
    std::atomic<std::uint32_t> yes{0};
    std::atomic<std::uint32_t> engaged{0};
    std::atomic<std::uint32_t> dropped{0};
};

inline WorldPvpMinute& WorldPvpCounts()
{
    static WorldPvpMinute counts; // T4: locked (atomics)
    return counts;
}

inline std::string WorldPvpTakeLine(WorldPvpMinute& counts, WorldPvpOddsConfig const& config)
{
    char line[200];
    std::snprintf(line, sizeof(line), "pvp minute rolls=%u yes=%u engaged=%u dropped=%u sameLevel=%d perLevel=%d floor=%d keepMin=%d",
        counts.rolls.exchange(0), counts.yes.exchange(0), counts.engaged.exchange(0), counts.dropped.exchange(0),
        config.sameLevel.load(), config.perLevel.load(), config.floor.load(), config.keepMinutes.load());
    return line;
}

}
