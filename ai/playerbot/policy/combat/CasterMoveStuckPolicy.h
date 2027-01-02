#pragma once
// TEMPORARY, log only (AiPlayerbot.CasterMoveStuckLog, default 0; task "Bot module - caster keeps jumping instead of
// casting", step 1). Which move keeps a caster, healer or hunter walking in a fight although its target stands in spell
// range and in sight? A moving bot may not start a spell with a cast time. Remove it with the fix's clean-up.
//
// A stuck stretch: a ranged bot in combat, a living target that is not friendly in spell range and in sight, "moving" (by the test
// that refuses the cast) in every turn, no cast started, not fleeing, not held by a spell. It counts from
// CasterMoveStuckSeconds on. One line when it ends, kGroups lines of totals (by the bot's id) every five minutes.
//
// Plain C++ (tools/test_caster_move_stuck.cpp). The caller locks (runtime/CasterMoveStuckLog.cpp).
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai {
namespace CasterMoveStuck {

constexpr std::uint32_t kDefaultSec = 5;
constexpr std::uint32_t kDefaultLogEverySec = 10;
// The totals by id % 4, so one hour can compare two settings at once: CasterStopsInRange 2 = groups 0 and 2,
// CutCastEndsWait 2 = groups 0 and 1.
constexpr std::uint32_t kGroups = 4;
constexpr std::uint32_t kLongMs = 10000;   // the pass test's "a player notices these"
constexpr std::uint32_t kTurnGapMs = 7000; // no turn for longer, a cast's time added: what lay between is not known, both end
constexpr std::uint32_t kFleeMs = 8000;    // a flee or spread step counts as running at most this long

inline std::uint32_t ClampSec(std::uint32_t sec) { return sec < 1 ? 1 : (sec > 60 ? 60 : sec); }
inline std::uint32_t ClampLogEverySec(std::uint32_t sec) { return sec > 3600 ? 3600 : sec; }

// Live settings, read from any bot thread.
struct Settings
{
    std::atomic<std::uint32_t> on{0};
    std::atomic<std::uint32_t> sec{kDefaultSec};
    std::atomic<std::uint32_t> logEverySec{kDefaultLogEverySec};
};
inline Settings& Conf()
{
    static Settings settings;
    return settings;
}

// Why a turn is no part of a stretch; the first that holds. Also the reason an open stretch ended.
enum class End : std::uint8_t
{
    None, // stuck
    Cast,
    InstantCast,
    Died,
    CombatOver,
    NotRanged, // a druid that changed into a cat or bear, a role change
    NoTurn,    // no turn for kTurnGapMs
    TargetDead,
    TargetGone, // no target any more, and the old one cannot be found
    TargetChanged,
    NotHostile,
    Held, // rooted, stunned, feared, charmed, silenced
    Stopped,
    Flee,
    OutOfRange,
    NoSight,
    Count
};

inline char const* Name(End end)
{
    static char const* const names[] = {"-", "cast", "instant-cast", "died", "combat-over", "not-ranged", "no-turn",
        "target-dead", "target-gone", "target-changed", "not-hostile", "held", "stopped", "flee", "out-of-range", "no-sight"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<std::size_t>(End::Count), "a name for every end");
    return end < End::Count ? names[static_cast<std::size_t>(end)] : "?";
}

// What the bot was doing when a cut from outside reached it.
enum class CutWhile : std::uint8_t
{
    Free,    // it could have gone on at once
    Walking, // most likely its own walk ended the cast
    Held     // stunned, feared, silenced: it could do nothing anyway
};

// What one turn saw, after the engine ran.
struct Turn
{
    std::uint32_t nowMs = 0;
    End end = End::None;     // None = every condition of a stretch holds
    bool hostile = false;    // a living target that is not friendly, for the totals
    std::uint64_t target = 0;
    float x = 0.0f;
    float y = 0.0f;
    float targetYd = 0.0f;
    std::uint32_t manaPct = 0;
    bool spline = false;
    std::uint32_t flags = 0;
    char const* move = "-";       // the running generator
    bool chase = false;
    void const* generator = nullptr;
    std::uint32_t splineId = 0;
    char const* action = "-";     // the newest action of the turn; copied
};

struct Totals
{
    std::uint64_t fights = 0;
    std::uint64_t fightMs = 0;
    std::uint64_t targetMs = 0;
    std::uint64_t fleeMs = 0;
    std::uint64_t stuckMs = 0;
    std::uint64_t stretches = 0;
    std::uint64_t longOnes = 0;
    std::uint64_t casts = 0;
    std::uint64_t instants = 0;
    std::uint64_t cut = 0;
    std::uint64_t deaths = 0;
    std::uint64_t refused = 0;
    std::uint64_t noTurn = 0;
    std::uint64_t heldBack = 0;
    // Cuts that came from outside the bot's own turn, and what was left of the bot's wait for its cast.
    std::uint64_t serverCut = 0;
    std::uint64_t restMs = 0;
    std::uint64_t restMaxMs = 0;
    std::uint64_t walkCut = 0; // CutWhile::Walking and Held: counted apart, not in the three above
    std::uint64_t walkRestMs = 0;
    std::uint64_t heldCut = 0;
    std::uint64_t heldRestMs = 0;
    std::uint64_t stops = 0; // AiPlayerbot.CasterStopsInRange stopped the bot
    // From a cut by the server to the bot's next cast in the same fight: bots that could act, and held ones apart.
    std::uint64_t nextCasts = 0;
    std::uint64_t nextCastMs = 0;
    std::uint64_t nextLate = 0; // later than kNextLateMs after the wait's own end: in neither of the two above
    std::uint64_t heldNextCasts = 0;
    std::uint64_t heldNextCastMs = 0;
    std::uint64_t heldNextLate = 0;
    std::uint64_t waitsEnded = 0; // AiPlayerbot.CutCastEndsWait ended the wait

    void Add(Totals const& o)
    {
        fights += o.fights;
        fightMs += o.fightMs;
        targetMs += o.targetMs;
        fleeMs += o.fleeMs;
        stuckMs += o.stuckMs;
        stretches += o.stretches;
        longOnes += o.longOnes;
        casts += o.casts;
        instants += o.instants;
        cut += o.cut;
        deaths += o.deaths;
        refused += o.refused;
        noTurn += o.noTurn;
        heldBack += o.heldBack;
        serverCut += o.serverCut;
        restMs += o.restMs;
        restMaxMs = restMaxMs > o.restMaxMs ? restMaxMs : o.restMaxMs;
        walkCut += o.walkCut;
        walkRestMs += o.walkRestMs;
        heldCut += o.heldCut;
        heldRestMs += o.heldRestMs;
        stops += o.stops;
        nextCasts += o.nextCasts;
        nextCastMs += o.nextCastMs;
        nextLate += o.nextLate;
        heldNextCasts += o.heldNextCasts;
        heldNextCastMs += o.heldNextCastMs;
        heldNextLate += o.heldNextLate;
        waitsEnded += o.waitsEnded;
    }
};

// A next cast later than this after the wait for a cut cast would have run out is counted apart.
constexpr std::int64_t kNextLateMs = 3000;

// A time that may not be known.
struct Mark
{
    bool set = false;
    std::uint32_t ms = 0;
    void Set(std::uint32_t nowMs) { set = true; ms = nowMs; }
    std::int64_t Ago(std::uint32_t nowMs) const { return set ? static_cast<std::int64_t>(static_cast<std::uint32_t>(nowMs - ms)) : -1; }
};

// A finished stretch, for its line. Times in ms, -1 = not known.
struct Stretch
{
    std::uint32_t ms = 0;
    std::uint32_t turns = 0;
    std::uint32_t walks = 0; // different walks seen in it
    float yards = 0.0f;
    Turn last;               // the last stuck turn (its `action` points nowhere: use lastAction)
    std::string lastAction;
    std::string walkAction;  // the action that began the walk
    std::int64_t walkAgeMs = -1;
    std::int64_t jumpAgoMs = -1;
    std::int64_t knockAgoMs = -1;
    std::uint32_t refused = 0;
    End end = End::None;
};

// A flee or spread step is still running: it began at most kFleeMs ago, and no newer chase took its place.
inline bool Fleeing(std::int64_t fleeAgoMs, bool chase, std::int64_t chaseAgoMs)
{
    if (fleeAgoMs < 0 || fleeAgoMs > static_cast<std::int64_t>(kFleeMs))
        return false;
    return !(chase && chaseAgoMs >= 0 && chaseAgoMs <= fleeAgoMs);
}

class Bot
{
public:
    bool InFight() const { return m_fight; }
    std::uint64_t StuckTarget() const { return m_open ? m_last.target : 0; }

    // The module began a core chase: the only moment its start is known.
    void NoteChase(std::uint32_t nowMs, void const* generator, char const* action)
    {
        m_chase.Set(nowMs);
        m_chaseGenerator = generator;
        m_chaseAction = action ? action : "-";
    }
    std::int64_t ChaseAgoMs(std::uint32_t nowMs, void const* generator) const
    {
        return generator && generator == m_chaseGenerator ? m_chase.Ago(nowMs) : -1;
    }
    void NoteJump(std::uint32_t nowMs) { m_jump.Set(nowMs); }
    void NoteKnockback(std::uint32_t nowMs) { m_knock.Set(nowMs); }
    // A flee to a group member: it leaves no time of its own in "last movement".
    void NoteFlee(std::uint32_t nowMs) { m_flee.Set(nowMs); }
    std::int64_t FleeAgoMs(std::uint32_t nowMs) const { return m_flee.Ago(nowMs); }

    void NoteRefused(Totals& totals)
    {
        if (!m_fight)
            return;
        ++totals.refused;
        if (m_open)
            ++m_refused;
    }

    // A cast the core accepted: its bar and its channel, both 0 = instant. True: a line is due.
    bool NoteCast(std::uint32_t nowMs, std::uint32_t spell, std::uint32_t barMs, std::uint32_t channelMs, Totals& totals,
        std::uint32_t minMs, std::uint32_t logEveryMs, Stretch& out)
    {
        std::uint32_t const castMs = barMs + channelMs;
        bool const gap = Gap(nowMs); // before this cast is noted
        m_castSpell = barMs ? spell : 0;
        m_barMs = barMs;
        m_castMs = castMs;
        m_cast.Set(nowMs);
        if (gap)
        {
            // It comes before its turn's Step: what lay before is over, and the fight begins anew with that Step.
            ++totals.noTurn;
            m_fight = false;
            return Close(nowMs, End::NoTurn, false, totals, minMs, logEveryMs, out);
        }
        if (!m_fight)
            return false;
        ++(castMs ? totals.casts : totals.instants);
        return Close(nowMs, castMs ? End::Cast : End::InstantCast, true, totals, minMs, logEveryMs, out);
    }

    // Any accepted cast but a wand or bow that repeats by itself, before its NoteCast.
    void NoteNextCast(std::uint32_t nowMs, Totals& totals)
    {
        Mark const from = m_cutFrom;
        m_cutFrom = Mark();
        if (!from.set || !m_fight || Gap(nowMs))
            return;
        // A walk to the next target or a stretch with the wand, not the wait: a few of them would drown the rest.
        if (from.Ago(nowMs) > m_cutRestMs + kNextLateMs)
        {
            ++(m_cutHeld ? totals.heldNextLate : totals.nextLate);
            return;
        }
        ++(m_cutHeld ? totals.heldNextCasts : totals.nextCasts);
        (m_cutHeld ? totals.heldNextCastMs : totals.nextCastMs) += static_cast<std::uint64_t>(from.Ago(nowMs));
    }

    // The bar ran to its end: a later refusal of the same spell is no cut.
    void NoteDone(std::uint32_t spell)
    {
        if (spell == m_castSpell)
            m_castSpell = 0;
    }

    // The core or the module cancelled this spell before its bar ended. Both tell us, so it counts once. Twice the cast
    // time is room for casts pushed back by hits. Channels are not in it: the core sends nothing when one is cut.
    void NoteCut(std::uint32_t nowMs, std::uint32_t spell, Totals& totals)
    {
        if (!spell || spell != m_castSpell)
            return;
        m_castSpell = 0;
        if (m_fight && m_cast.Ago(nowMs) <= 2 * static_cast<std::int64_t>(m_barMs))
            ++totals.cut;
    }

    // The bot's update began: its wait was just counted down to this moment.
    void NoteUpdate(std::uint32_t nowMs) { m_update.Set(nowMs); }

    // The core sends "interrupted", on any thread; ownTurn: from inside this bot's own update.
    void NoteCutSent(std::uint32_t nowMs, std::uint32_t spell, bool ownTurn)
    {
        // Another spell's, such as the Auto Shot cut right after an Aimed Shot: the first cut is still on its way.
        if (!spell || spell != m_castSpell)
            return;
        m_cutSent = Mark();
        if (ownTurn || !m_fight || m_cast.Ago(nowMs) > 2 * static_cast<std::int64_t>(m_barMs))
            return;
        m_cutSent.Set(nowMs);
        m_cutCastMs = m_cast.ms;
        m_cutSpell = spell;
    }

    // The same message reached the bot. waitMs: its wait as it stands, counted down only in the bot's updates; so the
    // time from the last update to the cut comes off (a bot updated since then: on).
    void NoteCutRest(std::uint32_t waitMs, std::uint32_t spell, CutWhile state, Totals& totals)
    {
        if (spell != m_cutSpell)
            return;
        Mark const sent = m_cutSent;
        m_cutSent = Mark();
        if (!sent.set || !m_update.set || m_cutCastMs != m_cast.ms)
            return;
        m_cutFrom = state == CutWhile::Walking ? Mark() : sent;
        m_cutHeld = state == CutWhile::Held;
        std::int64_t const left = static_cast<std::int64_t>(waitMs) - static_cast<std::int32_t>(sent.ms - m_update.ms);
        std::uint64_t const restMs = left > 0 ? static_cast<std::uint64_t>(left) : 0;
        m_cutRestMs = static_cast<std::int64_t>(restMs);
        if (state != CutWhile::Free)
        {
            bool const walking = state == CutWhile::Walking;
            ++(walking ? totals.walkCut : totals.heldCut);
            (walking ? totals.walkRestMs : totals.heldRestMs) += restMs;
            return;
        }
        ++totals.serverCut;
        totals.restMs += restMs;
        if (restMs > totals.restMaxMs)
            totals.restMaxMs = restMs;
    }

    // One turn. True: a line is due.
    bool Step(Turn const& turn, Totals& totals, std::uint32_t minMs, std::uint32_t logEveryMs, Stretch& out)
    {
        bool due = false;
        if (Gap(turn.nowMs))
        {
            ++totals.noTurn;
            due = Close(turn.nowMs, End::NoTurn, false, totals, minMs, logEveryMs, out);
            m_fight = false;
        }
        bool const over = turn.end == End::Died || turn.end == End::CombatOver || turn.end == End::NotRanged;
        if (!m_fight && over)
            return due;
        if (!m_fight)
        {
            m_fight = true;
            ++totals.fights;
            m_walkSeen = false;
            m_cutFrom = Mark();
        }
        else
        {
            std::uint64_t const ms = static_cast<std::uint64_t>(m_turn.Ago(turn.nowMs));
            totals.fightMs += ms;
            if (turn.hostile)
                totals.targetMs += ms;
            if (turn.end == End::Flee)
                totals.fleeMs += ms;
        }
        m_turn.Set(turn.nowMs);
        bool const newWalk = !over && SeeWalk(turn);

        End end = turn.end;
        if (end == End::None && m_open && turn.target != m_last.target)
            end = End::TargetChanged;
        if (end != End::None && m_open)
            due = Close(turn.nowMs, end, false, totals, minMs, logEveryMs, out);
        if (over)
        {
            if (turn.end == End::Died)
                ++totals.deaths;
            m_fight = false;
            return due;
        }
        if (turn.end != End::None)
            return due;
        if (!m_open)
        {
            m_open = true;
            m_start = turn.nowMs;
            m_turns = 0;
            m_walks = 1;
            m_yards = 0.0f;
            m_refused = 0;
        }
        else
        {
            m_yards += std::hypot(turn.x - m_last.x, turn.y - m_last.y);
            if (newWalk)
                ++m_walks;
        }
        ++m_turns;
        m_last = turn;
        m_lastAction = turn.action ? turn.action : "-";
        m_last.action = "-"; // the caller's string may go
        // Kept now: the turn that ends the stretch may begin another walk before it is closed.
        bool const known = turn.chase && m_chase.set && turn.generator == m_chaseGenerator;
        m_lastWalkAgeMs = turn.chase ? (known ? m_chase.Ago(turn.nowMs) : -1) : m_walkFirst.Ago(turn.nowMs);
        m_lastWalkAction = turn.chase ? (known ? m_chaseAction : std::string("-")) : m_walkAction;
        return due;
    }

private:
    // No turn for too long in a fight. A casting bot gets none until its cast ends.
    bool Gap(std::uint32_t nowMs) const
    {
        constexpr std::int64_t limit = kTurnGapMs;
        return m_fight && m_turn.Ago(nowMs) > limit && (!m_cast.set || m_cast.Ago(nowMs) > limit + static_cast<std::int64_t>(m_castMs));
    }

    // Notes which walk runs. True: another one than in the turn before.
    bool SeeWalk(Turn const& turn)
    {
        // A chase keeps its generator while it starts spline after spline behind its target. Any other walk is a launch.
        std::uint32_t const spline = turn.chase ? 0 : turn.splineId;
        if (m_walkSeen && m_walkGenerator == turn.generator && m_walkSpline == spline && m_walkChase == turn.chase &&
            (!turn.chase || m_walkChaseMs == m_chase.ms))
            return false;
        m_walkSeen = true;
        m_walkGenerator = turn.generator;
        m_walkSpline = spline;
        m_walkChase = turn.chase;
        m_walkChaseMs = m_chase.ms;
        m_walkFirst.Set(turn.nowMs);
        m_walkAction = turn.action ? turn.action : "-";
        return true;
    }

    bool Close(std::uint32_t nowMs, End end, bool movedTillNow, Totals& totals, std::uint32_t minMs,
        std::uint32_t logEveryMs, Stretch& out)
    {
        if (!m_open)
            return false;
        m_open = false;
        std::uint32_t const until = movedTillNow ? nowMs : m_last.nowMs;
        std::uint32_t const ms = until - m_start;
        if (ms < minMs)
            return false;
        ++totals.stretches;
        totals.stuckMs += ms;
        if (ms >= kLongMs)
            ++totals.longOnes;
        if (m_line.set && logEveryMs && m_line.Ago(nowMs) < static_cast<std::int64_t>(logEveryMs))
        {
            ++totals.heldBack;
            return false;
        }
        m_line.Set(nowMs);
        out = Stretch();
        out.ms = ms;
        out.turns = m_turns;
        out.walks = m_walks;
        out.yards = m_yards;
        out.last = m_last;
        out.lastAction = m_lastAction;
        out.walkAgeMs = m_lastWalkAgeMs;
        out.walkAction = m_lastWalkAction;
        out.jumpAgoMs = m_jump.Ago(nowMs);
        out.knockAgoMs = m_knock.Ago(nowMs);
        out.refused = m_refused;
        out.end = end;
        return true;
    }

    bool m_fight = false;
    bool m_open = false;
    bool m_walkSeen = false;
    bool m_walkChase = false;
    std::uint32_t m_start = 0;
    std::uint32_t m_turns = 0;
    std::uint32_t m_walks = 0;
    std::uint32_t m_refused = 0;
    float m_yards = 0.0f;
    Turn m_last;
    std::string m_lastAction;
    std::string m_lastWalkAction;
    std::int64_t m_lastWalkAgeMs = -1;
    Mark m_turn;
    Mark m_line;
    Mark m_jump;
    Mark m_knock;
    Mark m_flee;
    Mark m_chase;
    void const* m_chaseGenerator = nullptr; // compared, never followed
    std::string m_chaseAction;
    void const* m_walkGenerator = nullptr;
    std::uint32_t m_walkSpline = 0;
    std::uint32_t m_walkChaseMs = 0;
    Mark m_walkFirst;
    std::string m_walkAction;
    std::uint32_t m_castSpell = 0;
    std::uint32_t m_barMs = 0;
    std::uint32_t m_castMs = 0; // bar and channel
    Mark m_cast;
    Mark m_update;
    Mark m_cutSent;
    std::uint32_t m_cutCastMs = 0; // the cast it cut
    std::uint32_t m_cutSpell = 0;
    Mark m_cutFrom; // the cut the next cast is timed from
    bool m_cutHeld = false;
    std::int64_t m_cutRestMs = 0; // the wait left at that cut
};

// "reach spell" -> "reach_spell": one word per field.
inline std::string Word(std::string text)
{
    for (char& c : text)
        if (c == ' ')
            c = '_';
    return text.empty() ? std::string("-") : text;
}

inline std::string StretchLine(Stretch const& s, std::string const& bot, std::uint32_t id, char const* cls, std::uint32_t level)
{
    char buf[512];
    std::snprintf(buf, sizeof(buf), " id=%u class=%s lvl=%u secs=%.1f turns=%u yards=%.1f spline=%d move=%s flags=%x att_d=%.1f "
        "mana=%u lastmove=%s moveage_ms=%lld walks=%u lastjump_ms=%lld lastknock_ms=%lld refused=%u newest=%s end=%s",
        id, cls, level, s.ms / 1000.0, s.turns, s.yards, s.last.spline ? 1 : 0, s.last.move, s.last.flags, s.last.targetYd,
        s.last.manaPct, Word(s.walkAction).c_str(), static_cast<long long>(s.walkAgeMs), s.walks,
        static_cast<long long>(s.jumpAgoMs), static_cast<long long>(s.knockAgoMs), s.refused, Word(s.lastAction).c_str(),
        Name(s.end));
    return "caster stuck moving: bot=" + bot + buf;
}

inline std::string TotalsLine(Totals const& t, std::uint32_t sec, std::uint32_t group)
{
    char buf[1024];
    std::snprintf(buf, sizeof(buf), "caster stuck totals id%%%u=%u: last %u s fights=%llu fightsec=%llu targetsec=%llu fleesec=%llu "
        "stucksec=%llu stretches=%llu over10s=%llu casts=%llu instants=%llu cut=%llu deaths=%llu refused=%llu noturn=%llu "
        "linesheldback=%llu servercut=%llu restms=%llu restmaxms=%llu walkcut=%llu walkrestms=%llu "
        "heldcut=%llu heldrestms=%llu stops=%llu "
        "nextcasts=%llu nextcastms=%llu nextlate=%llu heldnextcasts=%llu heldnextcastms=%llu heldnextlate=%llu waitsended=%llu", kGroups, group, sec,
        static_cast<unsigned long long>(t.fights), static_cast<unsigned long long>(t.fightMs / 1000),
        static_cast<unsigned long long>(t.targetMs / 1000), static_cast<unsigned long long>(t.fleeMs / 1000),
        static_cast<unsigned long long>(t.stuckMs / 1000), static_cast<unsigned long long>(t.stretches),
        static_cast<unsigned long long>(t.longOnes), static_cast<unsigned long long>(t.casts),
        static_cast<unsigned long long>(t.instants), static_cast<unsigned long long>(t.cut),
        static_cast<unsigned long long>(t.deaths), static_cast<unsigned long long>(t.refused),
        static_cast<unsigned long long>(t.noTurn), static_cast<unsigned long long>(t.heldBack),
        static_cast<unsigned long long>(t.serverCut), static_cast<unsigned long long>(t.restMs),
        static_cast<unsigned long long>(t.restMaxMs), static_cast<unsigned long long>(t.walkCut),
        static_cast<unsigned long long>(t.walkRestMs), static_cast<unsigned long long>(t.heldCut),
        static_cast<unsigned long long>(t.heldRestMs), static_cast<unsigned long long>(t.stops),
        static_cast<unsigned long long>(t.nextCasts), static_cast<unsigned long long>(t.nextCastMs),
        static_cast<unsigned long long>(t.nextLate),
        static_cast<unsigned long long>(t.heldNextCasts), static_cast<unsigned long long>(t.heldNextCastMs),
        static_cast<unsigned long long>(t.heldNextLate),
        static_cast<unsigned long long>(t.waitsEnded));
    return buf;
}

} // namespace CasterMoveStuck
} // namespace ai
