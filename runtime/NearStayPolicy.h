#pragma once

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

// AiPlayerbot.LivingNearStay: a bot that arrived near a player keeps its own goals near the spot it was sent to, for
// 10-20 minutes. Without it 15% of the woken bots picked a goal a zone away and were parked again within 5 minutes.
// Only the rules, no game types: tools/test_near_stay_policy.cpp. The marks are in NearStay.h.
// It is not a parking exemption: FarParkPolicy.h must never ask about a mark.
namespace TortoiseBots
{
namespace NearStay
{
constexpr uint32_t kCheckMs = 5 * 1000;  // how often the director looks at the marks
constexpr uint32_t kIdleMs = 90 * 1000;  // without a goal; the module sends a bot out of the zone at 2 minutes
constexpr float kMovedYd = 400.0f;       // no viewer this close to the centre: the player went on
constexpr uint32_t kBlockSec = 60;       // a kind of goal the stay emptied is tried again after this

// Where the player stood when the bot arrived. It does not follow the player.
struct Centre
{
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f;
};

// Another map is never near.
inline float Yd(Centre const& centre, uint32_t map, float x, float y)
{
    return map == centre.map ? std::hypot(x - centre.x, y - centre.y) : FLT_MAX;
}
inline bool Allowed(Centre const& centre, float radiusYd, uint32_t map, float x, float y)
{
    return Yd(centre, map, x, y) <= radiusYd;
}

// How far a search looks. It only saves work: the pick still tests every point against the centre, and the bot may
// stand on the far side of it, hence twice the radius.
inline float SearchYd(float asked, float radiusYd) { return std::min(asked, 2.0f * radiusYd); }

struct MarkFacts
{
    bool toPlayer = false; // the trip was to a player or the test anchor
    bool group = false;
    bool instance = false; // in one, in a battleground or in its queue
    bool owned = false;    // a master, a player's bot, hired
    bool run = false;      // on a lease, or held by a dungeon run
    bool order = false;    // carries an unfinished guild order
};
inline bool MayMark(MarkFacts const& f)
{
    return f.toPlayer && !f.group && !f.instance && !f.owned && !f.run && !f.order;
}

// roll: 0 to 1.
inline uint32_t StayMs(uint32_t minMin, uint32_t maxMin, float roll)
{
    uint32_t const lo = std::min(minMin, maxMin) * 60000u;
    uint32_t const hi = std::max(minMin, maxMin) * 60000u;
    return lo + static_cast<uint32_t>((hi - lo) * static_cast<double>(std::min(1.0f, std::max(0.0f, roll))));
}

enum class End { None, Time, Idle, Moved, Order, Need, Outgrown, Group, Parked, Gone, Off, Count };
inline char const* EndName(End end)
{
    static char const* const names[] = {"none", "time", "idle", "moved", "order", "need", "outgrown", "group", "parked",
        "gone", "off"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(End::Count), "a name for every End");
    return end < End::Count ? names[static_cast<size_t>(end)] : "?";
}

struct EndFacts
{
    bool on = true;         // the switch
    bool parked = false;
    bool inWorld = true;
    bool sameMap = true;    // as the centre
    bool taken = false;     // in a group, or it got an owner
    End asked = End::None;  // by the bot itself: Order, Need or Outgrown
    float viewerYd = 0.0f;  // the nearest viewer, from the centre
    bool timeUp = false;
    uint32_t noGoalMs = 0;
};
// The first that holds, so one bot gives one reason. Parked before gone: a parked bot is out of the world too.
inline End EndReason(EndFacts const& f)
{
    if (!f.on)
        return End::Off;
    if (f.parked)
        return End::Parked;
    if (!f.inWorld)
        return End::Gone;
    if (f.taken)
        return End::Group;
    if (f.asked != End::None)
        return f.asked;
    if (!f.sameMap)
        return End::Gone;
    if (f.timeUp)
        return End::Time;
    if (f.viewerYd > kMovedYd)
        return End::Moved;
    if (f.noGoalMs >= kIdleMs)
        return End::Idle;
    return End::None;
}

// Did the stay empty this search? rejects: SetBestTargetSliced's "reason=count,..." ("" without a candidate). A pick can
// take several turns and the stay can end between them; what it rejected stays rejected, so that counts without limited.
// capped: the search itself looked no further than SearchYd.
inline bool MissedByStay(bool limited, std::string const& rejects, bool noCandidates, bool capped)
{
    return noCandidates ? limited && capped : rejects.find("nearstay=") != std::string::npos;
}

// How long an empty search blocks its kind of goal; normalSec: without a stay. A quest search keeps that time while the bot
// carries a finished quest: the hand-in outranks grinding, so a search every minute would leave no time to grind.
inline uint32_t BlockSec(bool stayMiss, bool finishedQuest, uint32_t normalSec)
{
    return stayMiss && !finishedQuest ? std::min(kBlockSec, normalSec) : normalSec;
}

inline std::string EndLine(char const* bot, uint32_t level, uint32_t zone, End end, uint32_t ms, uint32_t goals, float farYd)
{
    char buf[256];
    std::snprintf(buf, sizeof(buf), "near stay end bot=%.32s level=%u zone=%u end=%s sec=%u goals=%u farYd=%.0f", bot, level,
        zone, EndName(end), ms / 1000, goals, farYd >= FLT_MAX ? -1.0f : farYd);
    return buf;
}
} // namespace NearStay
} // namespace TortoiseBots
