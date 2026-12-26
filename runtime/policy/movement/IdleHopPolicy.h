#pragma once

// Hops of a bot that waits (AiPlayerbot.LivingWaitJumpShare, default 0): pure policy, no core
// types, so tools/test_idle_hop_policy.cpp builds it standalone.
//
// A bot that stands at its city spot or idle stand (LivingNearStay) near a player hops on the spot,
// always with one full turn in the air, like a bored player who swings the camera. The share is
// rolled once per stop at a spot; LivingWaitJumpEverySec lets the same stop hop again. The hop
// changes neither the stop nor its length, and the bot lands facing the way it stood.
// The hop's state is per bot (the bot's own AI value). The settings and the counters are shared by
// bot turns on several threads, so they are atomics.

#include "TravelJumpPolicy.h"

namespace ai::IdleHopPolicy
{
    namespace TJ = ai::TravelJumpPolicy;

    // The first hop comes this long after the bot got there, the next look after a refusal this much later.
    constexpr std::uint32_t kFirstMinMs = 1000;
    constexpr std::uint32_t kFirstMaxMs = 8000;
    constexpr std::uint32_t kRetryMs = 1000;

    // ---- settings (re-read live on `.reload config`) -------------------------

    struct Config
    {
        std::atomic<std::uint32_t> sharePer10k{0};
        std::atomic<std::uint32_t> everyMs{0}; // 0 = one hop per stop
        // The share was above 0 once since the start: a hop can be in the air also after a reload set it to 0.
        std::atomic<bool> used{false};
    };

    inline Config& Cfg()
    {
        static Config c;
        return c;
    }

    inline std::uint32_t ParseShare(std::string const& value)
    {
        double const share = std::atof(value.c_str());
        return static_cast<std::uint32_t>((share > 1.0 ? 1.0 : share > 0.0 ? share : 0.0) * 10000.0 + 0.5);
    }

    // Seconds, at most an hour.
    inline std::uint32_t ParseEveryMs(std::string const& value)
    {
        long const sec = std::atol(value.c_str());
        return sec > 0 ? static_cast<std::uint32_t>(std::min(sec, 3600L)) * 1000u : 0u;
    }

    // ---- why not now ----------------------------------------------------------

    enum Refusal : int
    {
        NotShown = 0, // ShowJumpsToPlayers is off: nobody would see it
        NoPlayer,
        Combat,
        Mounted,
        Water,
        Casting,
        Seated, // sits, eats, drinks or sleeps
        Trading,
        Duel,
        Moving, // walks, is in the air or falls
        Held,   // dead, being teleported, rooted, stunned, on a boat or flight
        Refused, // the jump itself: no room above, a dungeon, too short for a turn
        RefusalCount
    };

    struct Facts
    {
        bool shown = false, playerNear = false, combat = false, mounted = false, water = false, casting = false, seated = false,
            trading = false, duel = false, moving = false, held = false;
    };

    // The first reason that holds, -1 for none.
    inline int Refuses(Facts const& f)
    {
        return !f.shown ? NotShown : f.held ? Held : f.combat ? Combat : f.duel ? Duel : f.trading ? Trading : f.mounted ? Mounted :
            f.water ? Water : f.casting ? Casting : f.seated ? Seated : f.moving ? Moving : !f.playerNear ? NoPlayer : -1;
    }

    // ---- per-bot state ----------------------------------------------------------

    struct State
    {
        // the stop at a spot it is on: the stay's start and how many spots it has seen
        std::uint32_t stayMs = 0;
        std::uint32_t spotsSeen = 0;   // 0 = none yet
        std::uint32_t rollPer10k = 0;  // under the share: this stop hops
        std::uint32_t nextAtMs = 0;    // the first hop, or the next look after a refusal
        std::uint32_t lastHopMs = 0;
        std::uint32_t hops = 0;        // on this stop
        bool refused = false;          // it was due and could not
        // the hop in the air
        bool takesOff = false;         // its jump is being made right now
        bool inAir = false;
        std::uint32_t landAtMs = 0;    // 0 = not known yet
        bool seen = false;             // a player's client got the hop
        bool turnSeen = false;         // ... and a step of its turn
        TJ::Spin spin;
    };

    // The bot stands at a spot. True for a new stop; it is then rolled.
    inline bool Arrive(State& s, std::uint32_t stayMs, std::uint32_t spotsSeen, std::uint32_t rollPer10k,
        std::uint32_t firstMs, std::uint32_t nowMs)
    {
        if (s.spotsSeen == spotsSeen && s.stayMs == stayMs)
            return false;
        s.stayMs = stayMs;
        s.spotsSeen = spotsSeen;
        s.rollPer10k = rollPer10k;
        s.nextAtMs = nowMs + firstMs;
        s.hops = 0;
        s.refused = false;
        return true;
    }

    // Does this stop have a hop to come? With everyMs 0 only the first one.
    inline bool Wants(State const& s, std::uint32_t sharePer10k, std::uint32_t everyMs)
    {
        return s.spotsSeen && s.rollPer10k < sharePer10k && (!s.hops || everyMs);
    }

    inline std::uint32_t WaitMs(State const& s, std::uint32_t everyMs, std::uint32_t nowMs)
    {
        std::uint32_t const next = TJ::Until(nowMs, s.nextAtMs);
        return s.hops ? std::max(next, TJ::Until(nowMs, s.lastHopMs + everyMs)) : next;
    }

    inline void Refuse(State& s, std::uint32_t nowMs)
    {
        s.nextAtMs = nowMs + kRetryMs;
        s.refused = true;
    }

    inline void TookOff(State& s, std::uint32_t nowMs)
    {
        s.inAir = true;
        s.landAtMs = 0;
        s.lastHopMs = nowMs;
        s.nextAtMs = nowMs;
        s.refused = false;
        ++s.hops;
    }

    // The wait until the bot's next turn: back for each step of the turn in the air, the landing and the
    // next hop. After a refusal the bot's own pace is enough. Only ever shortens delayMs.
    inline std::uint32_t TurnWaitMs(State const& s, std::uint32_t sharePer10k, std::uint32_t everyMs,
        std::uint32_t nowMs, bool airborne, std::uint32_t delayMs)
    {
        std::uint32_t wait = 0;
        if (s.inAir)
        {
            if (airborne)
            {
                if (s.landAtMs)
                    wait = TJ::Until(nowMs, s.landAtMs + 1); // the landing step lands once the jump time is past
                if (s.spin.on && !s.spin.done && nowMs - s.spin.takeoffMs < s.spin.airMs)
                {
                    std::uint32_t const step = TJ::Until(nowMs, s.spin.nextAtMs);
                    wait = s.landAtMs ? std::min(wait, step) : step;
                }
            }
        }
        else if (!airborne && !s.refused && Wants(s, sharePer10k, everyMs))
            wait = WaitMs(s, everyMs, nowMs);
        else
            return delayMs;
        return std::min(delayMs, wait ? wait : TJ::kTurnPollMs);
    }

    // ---- minute counters ----------------------------------------------------------

    struct Stats
    {
        std::atomic<std::uint32_t> stops{0};      // arrivals at a spot
        std::atomic<std::uint32_t> stopsHop{0};   // ... whose first hop came
        std::atomic<std::uint32_t> hops{0};
        std::atomic<std::uint32_t> unfinished{0}; // landed before the last step of the turn
        std::atomic<std::uint32_t> cut{0};        // the hop was replaced (knockback, teleport)
        std::atomic<std::uint32_t> off{0};        // landed over 1 yd from where it stood, or not facing its way
        // counted where the packet goes to a real player's client (ShowJumpMove)
        std::atomic<std::uint32_t> seenHops{0};
        std::atomic<std::uint32_t> seenNoTurn{0}; // ... of which no step of the turn got to one
        std::atomic<std::uint32_t> seenLandings{0};
        std::atomic<std::uint32_t> refused[RefusalCount];

        Stats()
        {
            for (auto& r : refused)
                r.store(0, std::memory_order_relaxed);
        }
    };

    inline Stats& Counters()
    {
        static Stats s;
        return s;
    }

    // The minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s)
    {
        auto const take = [](std::atomic<std::uint32_t>& c) { return c.exchange(0, std::memory_order_relaxed); };
        std::uint32_t const stops = take(s.stops), stopsHop = take(s.stopsHop), hops = take(s.hops);
        std::uint32_t const unfinished = take(s.unfinished), cut = take(s.cut), off = take(s.off);
        std::uint32_t const seen = take(s.seenHops), noTurn = take(s.seenNoTurn), seenLand = take(s.seenLandings);
        std::uint32_t r[RefusalCount];
        for (int i = 0; i < RefusalCount; ++i)
            r[i] = take(s.refused[i]);
        char buf[640];
        std::snprintf(buf, sizeof(buf),
            "IDLEHOP stops %u (first hops %u) hops %u (turn unfinished %u, cut %u, landed off %u) | seen by players: "
            "hops %u, without a turn %u, landings %u | not now: notShown %u, noPlayer %u, combat %u, mounted %u, water %u, casting %u, seated %u, trading %u, duel %u, moving %u, held %u, refused %u",
            stops, stopsHop, hops, unfinished, cut, off, seen, noTurn, seenLand, r[NotShown], r[NoPlayer], r[Combat], r[Mounted], r[Water], r[Casting],
            r[Seated], r[Trading], r[Duel], r[Moving], r[Held], r[Refused]);
        return buf;
    }
}
