#pragma once

// Finds bots that want to move and cannot, with nothing in the game to explain it. Changes nothing a bot does.
//
// Two walk tests on 2026-12-28 had a bot that chose trips and targets for four minutes and never took a step. A movement
// action asks PlayerbotAI::CanMove() first, and a no leaves no trace. Each no to a bot that wants to move is noted here; at
// AiPlayerbot.FrozenBotLogSec without a yes in between comes a "frozen bot start" line, and a "frozen bot end" line with the
// seconds and every reason once it can move or logs out. kind=real: nothing explains it. kind=spell and kind=hold (a dungeon
// run's hold) get lines too but count apart; dead, eating, on a boat or in flight is only counted.
// Question to settle: which test of CanMove() says no, and how often an hour? Then the line goes, with the fix.
// Watch is one bot's, touched only in its own turn. The counters are atomics. Tested in tools/test_move_freeze.cpp.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace MoveFreeze
{
    // CanMove()'s tests, in its order. None = it says yes.
    enum class Block : std::uint8_t
    {
        None, ReturnHold, FrozenMark, Roots, Fear, Charm, StunState, Redemption, Polymorph, Taxi, Dead, Teleport,
        LostControl, Jumping, Falling, FlightMotion, Count
    };

    inline char const* Name(Block block)
    {
        static char const* const names[] = { "none", "return-hold", "frozen-mark", "roots", "fear", "charm", "stun-state",
            "redemption", "polymorph", "taxi", "dead", "teleport", "lost-control", "jumping", "falling", "flight-motion" };
        static_assert(sizeof(names) / sizeof(names[0]) == static_cast<std::size_t>(Block::Count), "a name for each test");
        return block < Block::Count ? names[static_cast<std::uint8_t>(block)] : "?";
    }

    // Real: nothing explains the no.
    enum class Kind : std::uint8_t { Real, Dead, Spell, Meal, Boat, Flight, Hold, Count };

    inline char const* Name(Kind kind)
    {
        static char const* const names[] = { "real", "dead", "spell", "meal", "boat", "flight", "hold" };
        static_assert(sizeof(names) / sizeof(names[0]) == static_cast<std::size_t>(Kind::Count), "a name for each kind");
        return kind < Kind::Count ? names[static_cast<std::uint8_t>(kind)] : "?";
    }

    struct Facts
    {
        bool dead = false;       // dead and no ghost
        bool controlled = false; // an aura on the bot that roots, stuns, scares, confuses, charms or feigns death
        bool meal = false;       // seated, eating or drinking
        bool boat = false;
        bool flying = false;     // on a flight path or being teleported
    };

    inline Kind KindOf(Block block, Facts const& f)
    {
        if (block == Block::ReturnHold)
            return Kind::Hold;
        if (f.dead)
            return Kind::Dead;
        if (f.flying)
            return Kind::Flight;
        if (f.controlled)
            return Kind::Spell;
        if (f.boat)
            return Kind::Boat;
        return f.meal ? Kind::Meal : Kind::Real;
    }

    constexpr std::uint32_t kGapMs = 30000; // no movement wanted for this long: a new wait (a bot at rest has a turn every 10 s)

    struct Stats
    {
        std::atomic<std::uint32_t> waits{0};     // every first no
        std::atomic<std::uint32_t> kinds[static_cast<std::size_t>(Kind::Count)] = {}; // of those, the ones that reached the limit
        std::atomic<std::uint32_t> longestMs{0}; // the longest real one
        std::atomic<std::uint32_t> realTotal{0}; // since the start; TakeLine leaves it
        std::uint64_t seconds = 0;               // T4: world-thread, TakeLine only
    };

    inline Stats& Counters()
    {
        static Stats stats; // T4: locked (atomics; seconds is the world thread's)
        return stats;
    }

    // AiPlayerbot.FrozenBotLogSec, 0 = off.
    constexpr std::uint32_t kDefaultSec = 10;
    inline std::uint32_t ClampSec(std::uint32_t sec) { return std::min<std::uint32_t>(sec, 600); }
    inline std::atomic<std::uint32_t>& LimitSec()
    {
        static std::atomic<std::uint32_t> sec{kDefaultSec}; // T4: locked (atomic)
        return sec;
    }

    inline void Raise(std::atomic<std::uint32_t>& most, std::uint32_t value)
    {
        std::uint32_t seen = most.load(std::memory_order_relaxed);
        while (seen < value && !most.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {}
    }

    // A start and an end line? A spell's hold is shown too, but never counted as a real freeze.
    inline bool Shown(Kind kind) { return kind == Kind::Real || kind == Kind::Spell || kind == Kind::Hold; }

    struct Watch
    {
        bool open = false;
        bool told = false; // the start line is out; from here only a yes, a logout or the setting ends the wait
        Kind kind = Kind::Real;
        std::uint32_t startMs = 0;
        std::uint32_t kindMs = 0; // since when this kind holds
        std::uint32_t lastMs = 0;
        std::uint32_t jumpMs = 0;
        std::uint32_t blocks = 0;  // a bit for each test that said no
        std::uint32_t kinds = 0;   // a bit for each kind seen
        std::uint32_t counted = 0; // a bit for each kind already counted in this wait

        // The bot wanted to move and could not, or (told) still cannot. jumpMs: when its jump lands, 0 = none; before the start
        // line another jump or another kind is another wait, so a bot that hops on the spot never adds up. True once a wait: the
        // start line is due.
        bool Blocked(Stats& s, Block block, Kind now, std::uint32_t nowMs, std::uint32_t jumpLandsMs, std::uint32_t limitMs)
        {
            if (!open || (!told && (now != kind || nowMs - lastMs > kGapMs || (jumpLandsMs && jumpLandsMs != jumpMs))))
            {
                *this = Watch();
                open = true;
                kind = now;
                startMs = kindMs = nowMs;
                s.waits.fetch_add(1, std::memory_order_relaxed);
            }
            else if (now != kind)
            {
                kind = now;
                kindMs = nowMs;
            }
            lastMs = nowMs;
            jumpMs = jumpLandsMs;
            std::uint32_t const kindBit = 1u << static_cast<std::uint32_t>(kind);
            blocks |= 1u << static_cast<std::uint32_t>(block);
            kinds |= kindBit;
            std::uint32_t const sinceMs = nowMs - kindMs;
            if (sinceMs < limitMs)
                return false;
            if (kind == Kind::Real)
                Raise(s.longestMs, sinceMs);
            if (!(counted & kindBit))
            {
                counted |= kindBit;
                s.kinds[static_cast<std::size_t>(kind)].fetch_add(1, std::memory_order_relaxed);
                if (kind == Kind::Real)
                    s.realTotal.fetch_add(1, std::memory_order_relaxed);
            }
            if (told || !Shown(kind))
                return false;
            told = true;
            return true;
        }

        std::uint32_t Ms(std::uint32_t nowMs) const { return open ? nowMs - startMs : 0; }
    };

    // "falling+stun-state": the name of each bit set.
    template <class T>
    std::string Names(std::uint32_t bits)
    {
        std::string out;
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(T::Count); ++i)
            if (bits & (1u << i))
                out += (out.empty() ? "" : "+") + std::string(Name(static_cast<T>(i)));
        return out.empty() ? "-" : out;
    }

    // The five-minute line; the counts start over, except total and hours.
    inline std::string TakeLine(Stats& s, std::uint32_t sec, std::uint32_t limitSec)
    {
        s.seconds += sec;
        auto const take = [&](Kind kind) { return s.kinds[static_cast<std::size_t>(kind)].exchange(0, std::memory_order_relaxed); };
        std::uint32_t const real = take(Kind::Real), dead = take(Kind::Dead), spell = take(Kind::Spell), meal = take(Kind::Meal),
            boat = take(Kind::Boat), flight = take(Kind::Flight), hold = take(Kind::Hold);
        std::uint32_t const total = s.realTotal.load(std::memory_order_relaxed);
        double const hours = static_cast<double>(s.seconds) / 3600.0;
        char line[320];
        std::snprintf(line, sizeof(line), "frozen bots sec=%u limit=%u waits=%u frozen=%u longest=%us explained: dead=%u spell=%u "
            "meal=%u boat=%u flight=%u hold=%u | since start: frozen=%u hours=%.2f perhour=%.1f", sec, limitSec,
            s.waits.exchange(0, std::memory_order_relaxed), real, s.longestMs.exchange(0, std::memory_order_relaxed) / 1000, dead,
            spell, meal, boat, flight, hold, total, hours, s.seconds ? total / hours : 0.0);
        return line;
    }
}
}
