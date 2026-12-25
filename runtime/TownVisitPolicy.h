#ifndef TORTOISEBOTS_TOWN_VISIT_POLICY_H
#define TORTOISEBOTS_TOWN_VISIT_POLICY_H

// Town visits: how long a bot stays at a bank, an auction house, a mailbox or another place, and how long it keeps the city
// spot it walks to. Pure rules, no game types (tools/test_town_visit_policy.cpp); the store is runtime/TownVisit.h.
// Every setting at 0 is the old behaviour. Every bot gets the settings; with LivingVisitHalfOnly only the even ids do, and odd
// ids stay as they were (the A/B halves).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace TortoiseBots
{
namespace TownVisit
{
enum class Place : uint8_t { Auction, Bank, Mail, Vendor, Trainer, Inn, Other, Count };
constexpr size_t kPlaces = static_cast<size_t>(Place::Count);
inline char const* PlaceName(Place place)
{
    static char const* const names[] = {"auction", "bank", "mail", "vendor", "trainer", "inn", "other"};
    static_assert(sizeof(names) / sizeof(names[0]) == kPlaces, "a name for each");
    return names[static_cast<size_t>(place)];
}
// What the target offers. One that offers several counts as the first of these: an innkeeper sells too, and is an inn.
struct Offers
{
    bool mailbox = false, auctioneer = false, banker = false, innkeeper = false, trainer = false, vendor = false, repair = false;
};
inline Place PlaceOf(Offers const& o)
{
    return o.mailbox ? Place::Mail : o.auctioneer ? Place::Auction : o.banker ? Place::Bank : o.innkeeper ? Place::Inn :
        o.trainer ? Place::Trainer : o.vendor || o.repair ? Place::Vendor : Place::Other;
}
// The same for a city spot (NearStay::Spot::kind). Null and unknown kinds are Other.
inline Place PlaceOfSpot(char const* kind)
{
    struct Row { char const* kind; Place place; };
    static Row const rows[] = {{"mailbox", Place::Mail}, {"auctioneer", Place::Auction}, {"banker", Place::Bank},
        {"innkeeper", Place::Inn}, {"trainer", Place::Trainer}, {"vendor", Place::Vendor}, {"repair", Place::Vendor}};
    for (Row const& row : rows)
        if (kind && !std::strcmp(row.kind, kind))
            return row.place;
    return Place::Other;
}

struct Range
{
    uint32_t minMs = 0, maxMs = 0; // both 0: off; max is never below min
    bool On() const { return maxMs != 0; }
};
inline Range ReadRange(uint32_t minSec, uint32_t maxSec)
{
    return Range{minSec * 1000, std::max(minSec, maxSec) * 1000};
}
// roll: 0 to 1.
inline uint32_t Draw(Range const& range, float roll)
{
    return range.minMs + static_cast<uint32_t>((range.maxMs - range.minMs) * std::min(1.0f, std::max(0.0f, roll)));
}

struct Rules
{
    Range stay[kPlaces];
    bool hold = false;         // LivingSpotHold
    uint32_t holdMaxMs = 0;    // LivingSpotHoldMaxSec, read with hold on and for idle stands
    float objectStandYd = 0.0f; // LivingObjectStandYd
    float idleShare = 0.0f;     // LivingIdleStandShare
    Range idle;                 // LivingIdleStandMinSec/MaxSec
    bool halfOnly = false;      // LivingVisitHalfOnly
    Range const& Of(Place place) const { return stay[static_cast<size_t>(place)]; }
};
inline bool TestHalf(uint32_t guidLow) { return guidLow % 2 == 0; }
// Does this bot get the settings above? `uses` below is this answer.
inline bool Uses(Rules const& rules, uint32_t guidLow) { return !rules.halfOnly || TestHalf(guidLow); }

// Who gets a longer first pause: a free bot alone, on a near stay or in the near band of a player (a test anchor is one).
struct Who
{
    bool uses = false, alone = false, nearStay = false, nearBand = false;
};
inline bool Applies(Who const& w) { return w.uses && w.alone && (w.nearStay || w.nearBand); }

// The pause for one step at a target. first: the bot's first pause there. todayMs: what the old rule gives (2 s, or 10 s
// with real business), which a visit never cuts short.
inline uint32_t PauseMs(Rules const& rules, Who const& who, Place place, bool first, uint32_t todayMs, float roll)
{
    Range const& range = rules.Of(place);
    return first && range.On() && Applies(who) ? std::max(todayMs, Draw(range, roll)) : todayMs;
}

// Why a visit is over. Dead to Order are in the order of the check: a bot killed in a group's fight is dead first.
//   trip: a new goal won. done: it was finished there. noway: no path to a city spot, or stuck on the way. stay: its near
//   stay ended. away: found gone from the place, or out of the world, with none of the others seen.
enum class End : uint8_t { None, Dead, Fight, Group, Order, Trip, Done, NoWay, Stay, Away, Count };
inline char const* EndName(End end)
{
    static char const* const names[] = {"none", "dead", "fight", "group", "order", "trip", "done", "noway",
        "stay", "away"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(End::Count), "a name for each");
    return names[static_cast<size_t>(end)];
}
struct Now
{
    bool dead = false, hurt = false, fighting = false, grouped = false, ordered = false;
};
// What ends a long pause at once. None: the bot stays.
inline End Interrupt(Now const& n)
{
    return n.dead ? End::Dead : n.hurt || n.fighting ? End::Fight : n.grouped ? End::Group : n.ordered ? End::Order : End::None;
}

// LivingSpotHold: a bot with a city spot starts no leisure trip until it has stood there for standMs.
struct Held
{
    uint32_t spotId = 0;    // 0: no spot
    uint32_t pickMs = 0;    // when it picked the spot
    uint32_t arrivedMs = 0; // 0: still walking
    uint32_t standMs = 0;   // drawn at the pick, from the range of the spot's kind
    bool idle = false;      // an idle stand: held with LivingSpotHold off too
};
// Differences, not sums: the clock wraps.
inline bool Holds(Rules const& rules, bool uses, Held const& h, uint32_t nowMs)
{
    if ((!rules.hold && !h.idle) || !uses || !h.spotId || nowMs - h.pickMs >= rules.holdMaxMs)
        return false;
    return !h.arrivedMs || nowMs - h.arrivedMs < h.standMs;
}

// The next pick of the city routine is an idle stand instead of a spot; never twice in a row. roll: 0 to 1.
inline bool WantsIdle(Rules const& rules, bool uses, bool inCity, bool lastWasIdle, float roll)
{
    return rules.idleShare > 0.0f && rules.idle.On() && uses && inCity && !lastWasIdle && roll < rules.idleShare;
}
// From the point p to the line between a and b, in yards on the map.
inline float SegmentYd(float px, float py, float ax, float ay, float bx, float by)
{
    float const dx = bx - ax, dy = by - ay, sq = dx * dx + dy * dy;
    float const t = sq > 0.0f ? std::clamp(((px - ax) * dx + (py - ay) * dy) / sq, 0.0f, 1.0f) : 0.0f;
    float const ex = px - ax - t * dx, ey = py - ay - t * dy;
    return std::sqrt(ex * ex + ey * ey);
}

// LivingObjectStandYd: a stand nearer to the object's middle than this moves out on the same line. dx, dy: the stand as seen
// from the middle. No direction (a stand on the middle): angle is used. True when it moved.
constexpr float kMaxStandYd = 4.0f; // the bot must still reach the object (5 yd)
inline bool StandOff(float standYd, float angle, float& dx, float& dy)
{
    float const want = std::min(standYd, kMaxStandYd);
    float const yd = std::sqrt(dx * dx + dy * dy);
    if (want <= 0.0f || yd >= want)
        return false;
    if (yd < 0.01f)
    {
        dx = std::cos(angle) * want;
        dy = std::sin(angle) * want;
        return true;
    }
    dx *= want / yd;
    dy *= want / yd;
    return true;
}

// The same setting on the first pause at an object, however the bot got there: it walks out of the middle first. A bot
// less than kStepSlackYd short of the distance stays, so nobody takes a step of a few inches.
constexpr float kStepSlackYd = 0.25f;
inline bool StepsOut(float standYd, bool uses, bool object, float yd)
{
    return uses && object && yd < std::min(standYd, kMaxStandYd) - kStepSlackYd;
}
// Where a point near the wanted one may end up once it is put on the ground.
inline bool StepFits(float standYd, float yd)
{
    return yd >= std::min(standYd, kMaxStandYd) - kStepSlackYd && yd <= kMaxStandYd + 0.5f;
}
// The point for try number i (0 to kStepTries - 1), as seen from the middle: the bot's own side first, then further and
// further round to both sides. dx, dy: the bot as seen from the middle; angle: used when it stands on the middle.
constexpr int kStepTries = 8;
inline void StepPoint(float standYd, float angle, int i, float& dx, float& dy)
{
    if (dx * dx + dy * dy >= 0.0001f)
        angle = std::atan2(dy, dx);
    angle += (i % 2 ? 1 : -1) * ((i + 1) / 2) * 0.785398f;
    float const want = std::min(standYd, kMaxStandYd);
    dx = std::cos(angle) * want;
    dy = std::sin(angle) * want;
}
// What a bot on such a point has to see: not the middle, since an object's own model stops every look at it (NearStay::LookAt
// has the same rule for mailboxes), but the point this far out on the bot's side. dx, dy: the bot as seen from the middle,
// then the point to look at. Nearer than that it stays the middle.
constexpr float kStepLookYd = 1.5f;
inline void StepLook(float& dx, float& dy)
{
    float const yd = std::sqrt(dx * dx + dy * dy);
    float const part = yd > kStepLookYd ? kStepLookYd / yd : 0.0f;
    dx *= part;
    dy *= part;
}
// What became of the step. None: none was needed. Unseen: it set out, and the visit ended before the bot's next turn.
// Moving: it still walked when its pause was over. Cast to Walk: it stayed, and why; Snap to Walk are in the order of the
// check and the furthest one any try reached is kept.
enum class Step : uint8_t { None, Unseen, Ok, Moving, Cast, Held, Snap, Dist, Height, Water, Sight, Path, Walk, Count };
inline char const* StepName(Step step)
{
    static char const* const names[] = {"-", "unseen", "ok", "moving", "cast", "held", "snap", "dist", "height", "water",
        "sight", "path", "walk"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Step::Count), "a name for each");
    return names[static_cast<size_t>(step)];
}

// TOWNSTAND: what the near bots of one city and one test half do, summed over the samples of a minute.
constexpr size_t kLevelGroups = 3;
inline size_t LevelGroup(uint32_t level) { return level < 18 ? 0 : level < 40 ? 1 : 2; }
// Diagnostic (round 2 of the town visits): why a bot stands somewhere else. Stopped: on its way to a city spot. NoGoal: it
// waits for a new one. GoalStill: it has one to go to and does not move. AtGoal: at one it reached. Other: no goal to read.
enum class Still : uint8_t { Stopped, NoGoal, GoalStill, AtGoal, Other, Count };
constexpr size_t kStills = static_cast<size_t>(Still::Count);
// Diagnostic (step 2a of the riding count): why a moving bot of level 18 and up outdoors goes on foot, as the mount rule sees
// it (CheckMountStateAction::Decide). Printed in this order; WhyFoot has the order of the check. NoMount: none it can use
// here. Enemy: an enemy or attacker holds the rule back. Spot: it walks to a city spot. RpgNear: an rpg target the rule keeps
// it on foot for. Short: it has a target, too near to ride. Long: far enough, it should ride and does not. NoTarget: neither
// a travel nor an rpg target. Other: the rest. Working: it works at its travel target, where the rule wants it on foot. Form:
// it runs in travel form or ghost wolf, which `foot` counts as on foot.
enum class Why : uint8_t { NoMount, Enemy, Spot, RpgNear, Short, Long, NoTarget, Other, Working, Form, Count };
constexpr size_t kWhys = static_cast<size_t>(Why::Count);
struct FootFacts
{
    bool form = false;     // travel form or ghost wolf
    bool canMount = false; // a mount it owns and may use here
    bool enemy = false;    // an enemy or attacker the rule knows of, or the combat engine runs
    bool barred = false;   // the rule may not mount it now: no mount strategy, or in water
    bool toSpot = false;   // walking to a city spot
    bool working = false;  // it works at its travel target
    bool hasGoal = false;  // a travel target to go to
    bool goalHeld = false; // "can move around" is false: the rule does not mount it for the travel target
    float goalYd = 0.0f;
    bool hasRpg = false;
    float rpgYd = 0.0f;
    float breakEvenYd = 0.0f; // a shorter ride does not pay off
    float rpgNearYd = 0.0f;   // an rpg target nearer than this keeps it on foot (FarDistance)
    float rpgRideYd = 0.0f;   // and one must be further than this too to ride to it (SightDistance)
};
inline Why WhyFoot(FootFacts const& f)
{
    if (f.form)
        return Why::Form;
    if (!f.canMount)
        return Why::NoMount;
    if (f.enemy)
        return Why::Enemy;
    if (f.toSpot)
        return Why::Spot;
    if (f.working)
        return Why::Working;
    if (f.hasRpg && f.rpgYd < f.rpgNearYd)
        return Why::RpgNear;
    if (!f.hasGoal && !f.hasRpg)
        return Why::NoTarget;
    bool const goalFar = f.hasGoal && f.goalYd > f.breakEvenYd;
    bool const rpgFar = f.hasRpg && f.rpgYd > std::max(f.rpgRideYd, f.breakEvenYd);
    if (!goalFar && !rpgFar)
        return Why::Short;
    return !f.barred && (rpgFar || !f.goalHeld) ? Why::Long : Why::Other;
}
struct Seen // one bot in one sample: near a player, alive, not fighting, not grouped
{
    uint32_t level = 1;
    bool moving = false;
    bool atPlace = false;  // on a visit, or standing at its city spot
    bool outdoors = false; // these three are only read for a moving bot
    bool mounted = false;
    bool toSpot = false;   // walking to a city spot
    bool idle = false;     // on a planned idle stand, so not at a place
    Still still = Still::Other; // only read for one that stands elsewhere
    Why why = Why::Other;       // only read for one of level 18 and up that moves outdoors on foot
};
struct Stand
{
    uint32_t bots = 0, place = 0, idle = 0, elsewhere = 0, moving = 0;
    uint32_t foot[kLevelGroups] = {}, ride[kLevelGroups] = {}, footToSpot[kLevelGroups] = {}; // moving, outdoors
    uint32_t stills[kStills] = {}; // elsewhere, by reason
    uint32_t whys[kLevelGroups][kWhys] = {}; // foot, by reason; nothing in the first group
    void Add(Seen const& s)
    {
        ++bots;
        if (!s.moving)
        {
            ++(s.atPlace ? place : s.idle ? idle : elsewhere);
            if (!s.atPlace && !s.idle)
                ++stills[static_cast<size_t>(s.still)];
            return;
        }
        ++moving;
        if (!s.outdoors)
            return;
        size_t const group = LevelGroup(s.level);
        ++(s.mounted ? ride : foot)[group];
        if (s.mounted)
            return;
        if (s.toSpot)
            ++footToSpot[group];
        if (group)
            ++whys[group][static_cast<size_t>(s.why)];
    }
    std::string Text() const
    {
        static char const* const groups[kLevelGroups] = {"lvl1-17", "lvl18-39", "lvl40+"};
        std::string text = "bots=" + std::to_string(bots) + " place=" + std::to_string(place) + " idle=" + std::to_string(idle) + " elsewhere=" +
            std::to_string(elsewhere) + " moving=" + std::to_string(moving) + " standPct=" +
            (bots ? std::to_string((place + idle + elsewhere) * 100 / bots) : std::string("-1")) + " outdoors foot/ride/footToSpot";
        for (size_t i = 0; i < kLevelGroups; ++i)
            text += std::string(" ") + groups[i] + "=" + std::to_string(foot[i]) + "/" + std::to_string(ride[i]) + "/" +
                std::to_string(footToSpot[i]);
        static char const* const reasons[] = {"stopped", "noGoal", "goalStill", "atGoal", "other"};
        static_assert(sizeof(reasons) / sizeof(reasons[0]) == kStills, "a name for each");
        for (size_t i = 0; i < kStills; ++i)
            text += std::string(" ") + reasons[i] + "=" + std::to_string(stills[i]);
        // Commas: riding-count.py reads the "lvl..=a/b/c" columns above.
        text += " whyFoot";
        for (size_t g = 1; g < kLevelGroups; ++g)
        {
            text += std::string(" ") + groups[g] + "=";
            for (size_t i = 0; i < kWhys; ++i)
                text += (i ? "," : "") + std::to_string(whys[g][i]);
        }
        return text;
    }
};
} // namespace TownVisit
} // namespace TortoiseBots

#endif
