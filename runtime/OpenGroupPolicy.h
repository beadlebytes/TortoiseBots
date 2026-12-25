#pragma once
// Bots that share an open quest pair up near a player (AiPlayerbot.OpenGroupQuest): the settings' limits, who may be
// paired with whom, the caps, what ends a pair, and the texts of the log lines and bot_events.csv rows. Pure: no core
// includes (test: tools/test_open_group_policy.cpp). The service: OpenGroupService.h.

#include "TownDuelPolicy.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace OpenGroup
{

constexpr uint32_t kMatchMs = 5000;        // between two looks for partners
constexpr uint32_t kMaxAverageTickMs = 45; // no new pair above it: the server is busy
constexpr uint32_t kLeaseMs = 60 * 1000;   // the claim, renewed every second
constexpr uint32_t kGoneMs = 30 * 1000;    // between two maps or to the graveyard: not gone yet
constexpr uint32_t kRestMs = 3 * 60 * 1000; // after a pair, before the bot is picked again
constexpr uint32_t kNextPointMs = 90 * 1000; // no kill at a spawn point for so long: the next one
constexpr uint32_t kMaxGoalSets = 5;       // the leader lost its goal so often without a kill in between: give up
constexpr float kArriveYards = 60.0f;      // the leader is this near a spawn point of the target: there
constexpr float kTogetherYards = 60.0f;    // counted as together in the rows

enum class Mode : uint8_t { Off, Count, Form };

struct Settings
{
    Mode mode = Mode::Off;
    uint32_t maxNear = 2;
    uint32_t nearPct = 33;
    uint32_t maxBots = 24;
    uint32_t levels = 3;
    uint32_t partnerYards = 100;
    uint32_t targetYards = 500;
    uint32_t minutes = 20;
    uint32_t loseYards = 150;
    uint32_t loseSeconds = 60;
    uint32_t deadMinutes = 5;
    uint32_t stallMinutes = 5;
    uint32_t townYards = 150;
    uint32_t controlPct = 0;
    uint32_t playerYards = 200; // AiPlayerbot.LivingNearRadiusYd
};

// get(name): the setting's text, empty when it is not set.
template <class Get>
Settings ReadSettings(Get const& get)
{
    Settings s;
    auto const number = [&get](char const* name, uint32_t fallback, uint32_t low, uint32_t high)
    { return TownDuel::ReadNumber(get(name), fallback, low, high); };
    s.mode = static_cast<Mode>(number("AiPlayerbot.OpenGroupQuest", 0, 0, 2));
    s.maxNear = number("AiPlayerbot.OpenGroupMaxNear", s.maxNear, 0, 20);
    s.nearPct = number("AiPlayerbot.OpenGroupNearPct", s.nearPct, 0, 100);
    s.maxBots = number("AiPlayerbot.OpenGroupMaxBots", s.maxBots, 0, 200);
    s.levels = number("AiPlayerbot.OpenGroupLevels", s.levels, 0, 10);
    s.partnerYards = number("AiPlayerbot.OpenGroupPartnerYards", s.partnerYards, 10, 300);
    s.targetYards = number("AiPlayerbot.OpenGroupTargetYards", s.targetYards, 50, 2000);
    s.minutes = number("AiPlayerbot.OpenGroupMinutes", s.minutes, 1, 120);
    s.loseYards = number("AiPlayerbot.OpenGroupLoseYards", s.loseYards, 60, 1000);
    s.loseSeconds = number("AiPlayerbot.OpenGroupLoseSeconds", s.loseSeconds, 5, 600);
    s.deadMinutes = number("AiPlayerbot.OpenGroupDeadMinutes", s.deadMinutes, 1, 60);
    s.stallMinutes = number("AiPlayerbot.OpenGroupStallMinutes", s.stallMinutes, 1, 60);
    s.townYards = number("AiPlayerbot.OpenGroupTownYards", s.townYards, 0, 1000);
    s.controlPct = number("AiPlayerbot.OpenGroupControlPct", s.controlPct, 0, 100);
    s.playerYards = number("AiPlayerbot.LivingNearRadiusYd", s.playerYards, 10, 2000);
    return s;
}

// Every setting in one line: logged when it differs from the last one.
inline std::string SettingsText(Settings const& s)
{
    auto const n = [](uint32_t v) { return std::to_string(v); };
    return "AiPlayerbot.OpenGroupQuest: " + n(static_cast<uint32_t>(s.mode)) + " (maxNear=" + n(s.maxNear) + " nearPct=" +
        n(s.nearPct) + " maxBots=" + n(s.maxBots) + " levels=" + n(s.levels) + " partnerYards=" + n(s.partnerYards) +
        " targetYards=" + n(s.targetYards) + " minutes=" + n(s.minutes) + " loseYards=" + n(s.loseYards) + " loseSeconds=" +
        n(s.loseSeconds) + " deadMinutes=" + n(s.deadMinutes) + " stallMinutes=" + n(s.stallMinutes) + " townYards=" +
        n(s.townYards) + " controlPct=" + n(s.controlPct) + " playerYards=" + n(s.playerYards) + ")";
}

// Half of the pairs only watched, for a test. Counting: all of them. roll: 0 to 99.
inline bool OnlyWatched(Settings const& s, uint32_t roll) { return s.mode != Mode::Form || roll < s.controlPct; }

// Why a bot near a player is not looked at as a partner. The first that holds; the ones up to Town are no free field bots.
enum class Skip : uint8_t { None, Gone, Grouped, Owned, Town, Fighting, Trip, NoTravel, Errand, Rested, NoQuest, Count };
inline char const* SkipName(Skip skip)
{
    static char const* const names[] = { "free", "gone", "grouped", "busy", "town", "fighting", "trip", "noTravel", "errand",
        "rested", "noQuest" };
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(Skip::Count), "a name for every Skip");
    return skip < Skip::Count ? names[static_cast<size_t>(skip)] : "?";
}
struct Facts
{
    bool present = false; // in the open world, alive, awake, not between maps, on a flight or a boat
    bool grouped = false; // a group or an invite to one
    bool owned = false;   // hired, claimed, held by a run, in a queue, on a downtime errand
    bool town = false;
    bool fighting = false;
    bool trip = false;    // a forced trip, a guild order, or a search for the next trip is running
    bool travels = false; // has the strategies to walk to a quest target
    bool errand = false;  // needs to sell or repair
    bool rested = true;   // not in a pair in the last minutes
    bool quest = false;   // an open kill or drop objective
};
inline Skip SkipOf(Facts const& f)
{
    if (!f.present)
        return Skip::Gone;
    if (f.grouped)
        return Skip::Grouped;
    if (f.owned)
        return Skip::Owned;
    if (f.town)
        return Skip::Town;
    if (f.fighting)
        return Skip::Fighting;
    if (f.trip)
        return Skip::Trip;
    if (!f.travels)
        return Skip::NoTravel;
    if (f.errand)
        return Skip::Errand;
    if (!f.rested)
        return Skip::Rested;
    return f.quest ? Skip::None : Skip::NoQuest;
}
// A free bot in the field, whether it can be paired now or not: the third is taken of these.
inline bool IsThere(Skip skip)
{
    return skip != Skip::Gone && skip != Skip::Grouped && skip != Skip::Owned && skip != Skip::Town;
}

// The caps. there: the free field bots around the player, the paired ones included.
inline uint32_t Share(uint32_t there, uint32_t pct) { return (there * pct + 50) / 100; }
struct Crowd
{
    uint32_t there = 0;
    uint32_t pairs = 0;  // around this player, or sent off from there
    uint32_t paired = 0; // of the bots there
};
inline bool MayAddPair(Crowd const& crowd, uint32_t pairedOnServer, Settings const& s)
{
    return crowd.pairs < s.maxNear && crowd.paired + 2 <= Share(crowd.there, s.nearPct) && pairedOnServer + 2 <= s.maxBots;
}

enum class Side : uint8_t { None, Alliance, Horde };
inline char const* SideName(Side side) { return side == Side::Alliance ? "alliance" : side == Side::Horde ? "horde" : "none"; }
// Jeff's rule: one side per group. Asked for the candidates and once more right before the join.
inline bool SameSide(Side a, Side b) { return a == b && a != Side::None; }

enum class Role : uint8_t { Damage, Tank, Heal };

struct Candidate
{
    uint32_t guid = 0;
    Side side = Side::None;
    Role role = Role::Damage;
    uint32_t level = 0;
    uint32_t map = 0;
    float x = 0.0f, y = 0.0f;
    std::vector<uint32_t> needs; // ObjectiveKey of every open kill or drop objective, ascending
};
inline uint32_t ObjectiveKey(uint32_t quest, uint32_t objective) { return quest * 4 + objective; }
inline uint32_t QuestOf(uint32_t key) { return key / 4; }
inline uint32_t ObjectiveOf(uint32_t key) { return key % 4; }

struct Match
{
    size_t a = 0, b = 0; // places in the candidates
    std::vector<uint32_t> shared; // objective keys
    bool rolesDiffer = false;
    float yards = 0.0f;
};
// Every possible pair, the best first: two roles before two alike, then the nearest. The sides are parted before any two
// bots are compared, so two of different sides are never even looked at together.
inline std::vector<Match> Matches(std::vector<Candidate> const& all, Settings const& s)
{
    std::vector<Match> found;
    for (Side const side : { Side::Alliance, Side::Horde })
    {
        std::vector<size_t> own;
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].side == side)
                own.push_back(i);
        for (size_t i = 0; i < own.size(); ++i)
            for (size_t j = i + 1; j < own.size(); ++j)
            {
                Candidate const& a = all[own[i]];
                Candidate const& b = all[own[j]];
                if (a.guid == b.guid || a.map != b.map || std::max(a.level, b.level) - std::min(a.level, b.level) > s.levels)
                    continue;
                Match m;
                m.yards = TownDuel::Distance2d(a.x, a.y, b.x, b.y);
                if (m.yards > static_cast<float>(s.partnerYards))
                    continue;
                std::set_intersection(a.needs.begin(), a.needs.end(), b.needs.begin(), b.needs.end(), std::back_inserter(m.shared));
                if (m.shared.empty())
                    continue;
                m.a = own[i];
                m.b = own[j];
                m.rolesDiffer = a.role != b.role;
                found.push_back(std::move(m));
            }
    }
    std::sort(found.begin(), found.end(), [](Match const& l, Match const& r)
    {
        if (l.rolesDiffer != r.rolesDiffer)
            return l.rolesDiffer;
        if (l.yards != r.yards)
            return l.yards < r.yards;
        return l.a != r.a ? l.a < r.a : l.b < r.b;
    });
    return found;
}

enum class End : uint8_t { None, Off, Offline, Gone, Player, Taken, Done, Time, Errand, Dead, Lost, NoTarget, GoalLost, NotArrived,
    Stall, Invited, Count };
inline char const* EndName(End end)
{
    static char const* const names[] = { "none", "off", "offline", "gone", "player", "taken", "done", "time", "errand", "dead",
        "lost", "noTarget", "goalLost", "notArrived", "stall", "invited" };
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(End::Count), "a name for every End");
    return end < End::Count ? names[static_cast<size_t>(end)] : "?";
}
struct EndFacts
{
    bool real = true;      // false: only watched
    bool off = false;      // the switch
    bool offline = false;  // one of them
    uint32_t goneMs = 0;   // one is between maps, in a dungeon or on a flight
    bool player = false;   // a real player is in the party: it is theirs now
    bool taken = false;    // claimed, hired, queued, or its group is not ours any more
    bool done = false;     // neither needs anything of the quest any more
    uint32_t ageMs = 0;
    bool errand = false;   // full bags or broken gear
    uint32_t deadMs = 0;
    uint32_t lostMs = 0;   // too far apart, both alive and out of combat
    bool noTarget = false; // nothing left of the quest within reach
    uint32_t goalSets = 0; // the leader's goal had to be given again, since the last kill
    bool arrived = false;  // the leader has been at the target
    uint32_t idleMs = 0;   // since the last kill, the arrival or (never there) the start
};
// A watched pair does what it wants: it ends only with the switch, its bots, the quest or the time.
inline End EndOf(EndFacts const& f, Settings const& s)
{
    if (f.off)
        return End::Off;
    if (f.offline)
        return End::Offline;
    if (f.goneMs >= kGoneMs)
        return End::Gone;
    if (f.player)
        return End::Player;
    if (f.taken)
        return End::Taken;
    if (f.done)
        return End::Done;
    if (f.ageMs >= s.minutes * 60000)
        return End::Time;
    if (!f.real)
        return End::None;
    if (f.errand)
        return End::Errand;
    if (f.deadMs >= s.deadMinutes * 60000)
        return End::Dead;
    if (f.lostMs >= s.loseSeconds * 1000)
        return End::Lost;
    if (f.noTarget)
        return End::NoTarget;
    if (f.goalSets > kMaxGoalSets)
        return End::GoalLost;
    if (f.idleMs < s.stallMinutes * 60000)
        return End::None;
    return f.arrived ? End::Stall : End::NotArrived; // no kill there, or never got there
}
// Jeff's rule: the service touches only parties it made. A pair that is over leaves its own party; a bot that turned up in
// another group (a raid, a crew), or whose party is another's by now (a real player is in it, or a commander bound it), only
// loses the claim.
inline bool LeavesParty(uint32_t ownParty, uint32_t partyNow, bool othersNow)
{
    return ownParty && partyNow == ownParty && !othersNow;
}
// A real player invites one of the two: the core refuses an invite to a bot in a party, so the pair ends first (Invited).
// Not for an invite the core refuses anyway, and not across the sides.
inline bool GivesWay(bool sameSide, bool ignoresPlayer, bool playerMayInvite, bool playersGroupFull)
{
    return sameSide && !ignoresPlayer && playerMayInvite && !playersGroupFull;
}
// The lost clock: runs apart, stands still while one is dead or fights, starts over once they are near again.
inline uint32_t LostMs(uint32_t lostMs, uint32_t passedMs, float yards, bool bothFree, Settings const& s)
{
    if (yards <= static_cast<float>(s.loseYards))
        return 0;
    return bothFree ? lostMs + passedMs : lostMs;
}

// Who began the fight with an elite, from looks a second apart. Pair: the elite was not after the two (or their pets) when
// one of them went for it. Unclear: both were already at it at the first look. Helps: the other one of the pair had begun.
enum class Began : uint8_t { Elite, Pair, Helps, Unclear };
inline char const* BeganName(Began began)
{
    return began == Began::Elite ? "elite" : began == Began::Pair ? "pair" : began == Began::Helps ? "helps" : "unclear";
}
// partnerFought: the other one fights or fought this elite; onThemBefore, onThemNow: it was after them at the last look, is now.
inline Began BeganOf(bool partnerFought, bool onThemBefore, bool onThemNow)
{
    return partnerFought ? Began::Helps : onThemBefore ? Began::Elite : onThemNow ? Began::Unclear : Began::Pair;
}

// The rows. Fixed form: the test's judge reads them. -1: nothing to measure yet.
struct BotText
{
    std::string name;
    uint32_t level = 0;
    Side side = Side::None;
    uint32_t kills = 0, eliteKills = 0, eliteFights = 0, deaths = 0;
    uint32_t progressFrom = 0, progressTo = 0, progressNeed = 0; // over all objectives of the quest
};
struct PairText
{
    uint32_t id = 0;
    bool real = true;
    uint32_t quest = 0, objective = 0;
    int32_t target = 0;       // the creature's entry
    BotText bot[2];           // 0: the leader
    int playerYards = -1;     // the nearest player or test anchor
};
inline std::string HeadText(PairText const& p)
{
    std::string text = "id=" + std::to_string(p.id) + " kind=" + (p.real ? "real" : "watched") + " reason=quest quest=" +
        std::to_string(p.quest) + " objective=" + std::to_string(p.objective + 1) + " target=" + std::to_string(p.target);
    for (int i = 0; i < 2; ++i)
    {
        std::string const which = i ? " b" : " a";
        text += which + "=" + p.bot[i].name + which + "Level=" + std::to_string(p.bot[i].level) + which + "Side=" +
            SideName(p.bot[i].side);
    }
    return text + " playerYards=" + std::to_string(p.playerYards);
}
inline std::string MatchedText(PairText const& p, int yards, int targetYards)
{
    return HeadText(p) + " yards=" + std::to_string(yards) + " targetYards=" + std::to_string(targetYards);
}
inline std::string EliteText(uint32_t id, bool real, BotText const& bot, uint32_t elite, uint32_t eliteLevel, Began began)
{
    return "id=" + std::to_string(id) + " kind=" + (real ? "real" : "watched") + " bot=" + bot.name + " level=" +
        std::to_string(bot.level) + " elite=" + std::to_string(elite) + " eliteLevel=" + std::to_string(eliteLevel) + " began=" +
        BeganName(began);
}
struct Life
{
    uint32_t seconds = 0;
    int arrivedSec = -1;   // after the start
    int firstKillSec = -1; // after the arrival
    uint32_t atTarget = 0, together = 0; // looks (one a second) at the target, and those within kTogetherYards
    uint32_t looks = 0, inSight = 0;     // all looks, and those with one of them within playerYards of a player
    uint32_t points = 0;                 // spawn points sent to
    uint32_t deadMaxSec = 0;             // the longest one of them lay dead, up to its return to life or the end
    char const* strategies = "-";        // same, changed; - for a watched pair or a bot that is gone
};
inline int Pct(uint32_t part, uint32_t all) { return all ? static_cast<int>((part * 100ull + all / 2) / all) : -1; }
inline std::string EndedText(PairText const& p, End end, Life const& l)
{
    std::string text = HeadText(p) + " end=" + EndName(end) + " seconds=" + std::to_string(l.seconds) + " arrivedSec=" +
        std::to_string(l.arrivedSec) + " firstKillSec=" + std::to_string(l.firstKillSec) + " kills=" +
        std::to_string(p.bot[0].kills + p.bot[1].kills) + " deaths=" + std::to_string(p.bot[0].deaths + p.bot[1].deaths) +
        " togetherPct=" + std::to_string(Pct(l.together, l.atTarget)) + " inSightPct=" + std::to_string(Pct(l.inSight, l.looks)) +
        " points=" + std::to_string(l.points) + " deadMaxSec=" + std::to_string(l.deadMaxSec);
    for (int i = 0; i < 2; ++i)
    {
        BotText const& b = p.bot[i];
        std::string const which = i ? " b" : " a";
        text += which + "Kills=" + std::to_string(b.kills) + which + "Deaths=" + std::to_string(b.deaths) + which + "Quest=" +
            std::to_string(b.progressFrom) + "/" + std::to_string(b.progressTo) + "/" + std::to_string(b.progressNeed) + which +
            "EliteFights=" + std::to_string(b.eliteFights) + which + "EliteKills=" + std::to_string(b.eliteKills);
    }
    return text + " strategies=" + l.strategies;
}

// The minute line's counts since the last one.
struct Minute
{
    uint32_t matched = 0, formed = 0, joinFailed = 0;
    uint32_t mixedRefused = 0; // two sides at the second look, right before the join: must stay 0
    uint32_t noGoal = 0;       // a match without a target both may go to
    uint32_t capped = 0;       // looks at a player whose caps were full
    uint32_t busy = 0;         // looks skipped above kMaxAverageTickMs
    uint32_t ended[static_cast<size_t>(End::Count)] = {};
    uint32_t skipped[static_cast<size_t>(Skip::Count)] = {}; // of the last look
};
inline std::string MinuteLine(Mode mode, uint32_t real, uint32_t watched, uint32_t oldestSec, Minute const& m)
{
    std::string text = "TortoiseBots: open groups mode=" + std::to_string(static_cast<uint32_t>(mode)) + " real=" +
        std::to_string(real) + " watched=" + std::to_string(watched) + " oldestSec=" + std::to_string(oldestSec) + " matched=" +
        std::to_string(m.matched) + " formed=" + std::to_string(m.formed) + " joinFailed=" + std::to_string(m.joinFailed) +
        " mixedRefused=" + std::to_string(m.mixedRefused) + " noGoal=" + std::to_string(m.noGoal) + " capped=" +
        std::to_string(m.capped) + " busy=" + std::to_string(m.busy) + " | ended";
    for (size_t i = 1; i < static_cast<size_t>(End::Count); ++i)
        text += std::string(" ") + EndName(static_cast<End>(i)) + "=" + std::to_string(m.ended[i]);
    text += " | near players";
    for (size_t i = 0; i < static_cast<size_t>(Skip::Count); ++i)
        text += std::string(" ") + SkipName(static_cast<Skip>(i)) + "=" + std::to_string(m.skipped[i]);
    return text;
}

} // namespace OpenGroup
} // namespace TortoiseBots
