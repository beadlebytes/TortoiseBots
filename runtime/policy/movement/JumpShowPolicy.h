#pragma once

// Showing a bot's jump to players (AiPlayerbot.ShowJumpsToPlayers, default 0): the switch, the
// counters and the "JUMPSHOW" minute line. Pure policy, no core types, so
// tools/test_jump_show_policy.cpp builds it standalone.
//
// A bot's jump, turn in the air and landing used to go through its own session, as a client's
// packets do. The core drops them there: a packet a bot makes has receive time 0, and
// HandleMovementOpcodes refuses every time up to the last rejected one, which starts at 0. So the
// server moved the bot, and no player saw it leave the ground. With the switch on
// ai::ShowJumpMove (PlayerbotAI.cpp) sends each of them straight to the players that have the bot
// in sight. Nothing changes for the bot itself: its place, falls and casts stay with the jump code.
//
// The counts are made where a packet is handed to a real player's session, not where the bot
// decides to jump. Bot turns can run on several threads, so everything shared is an atomic.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai::JumpShowPolicy
{
    inline std::atomic<bool>& On()
    {
        static std::atomic<bool> on{false};
        return on;
    }

    enum Move : int
    {
        MoveJump = 0,
        MoveTurn, // facing in the air
        MoveLand,
        MoveRun,  // the start of the run that goes with a jump
        MovePlace, // where the bot is on a path players did not get (JumpRunPolicy.h)
        MoveStop,  // the end of a run players were left with
        MoveCount
    };

    // Why no player got it.
    enum Refusal : int
    {
        NoPlayer = 0, // no real player has the bot in sight (a test anchor is nobody)
        Teleporting,  // or not in the world
        OnTransport,  // on a ship or zeppelin: the landing has no place on its deck
        OnPath,       // a server path moves the bot, the client would mix the two
        BadPlace,     // coordinates a client must not get
        RefusalCount
    };

    struct Stats
    {
        std::atomic<std::uint32_t> seen[MoveCount];    // moves at least one player got
        std::atomic<std::uint32_t> packets[MoveCount]; // packets, one per player that got it
        std::atomic<std::uint32_t> refused[MoveCount][RefusalCount];

        Stats()
        {
            for (int m = 0; m < MoveCount; ++m)
            {
                seen[m].store(0, std::memory_order_relaxed);
                packets[m].store(0, std::memory_order_relaxed);
                for (auto& r : refused[m])
                    r.store(0, std::memory_order_relaxed);
            }
        }
    };

    inline Stats& Counters()
    {
        static Stats s;
        return s;
    }

    inline void Refuse(Stats& s, Move move, Refusal why)
    {
        s.refused[move][why].fetch_add(1, std::memory_order_relaxed);
    }

    // The move went to this many real players.
    inline void Sent(Stats& s, Move move, std::uint32_t players)
    {
        if (!players)
        {
            Refuse(s, move, NoPlayer);
            return;
        }
        s.seen[move].fetch_add(1, std::memory_order_relaxed);
        s.packets[move].fetch_add(players, std::memory_order_relaxed);
    }

    // The minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s)
    {
        static char const* const names[MoveCount] = {"jumps", "turns", "landings", "run-ups", "places", "stops"};
        std::string line = "JUMPSHOW sent to players:";
        char buf[200];
        for (int m = 0; m < MoveCount; ++m)
        {
            std::uint32_t const seen = s.seen[m].exchange(0, std::memory_order_relaxed);
            std::uint32_t const packets = s.packets[m].exchange(0, std::memory_order_relaxed);
            std::uint32_t why[RefusalCount];
            for (int r = 0; r < RefusalCount; ++r)
                why[r] = s.refused[m][r].exchange(0, std::memory_order_relaxed);
            std::snprintf(buf, sizeof(buf),
                "%s %s %u (packets %u; not sent: noPlayer %u, teleporting %u, onTransport %u, onPath %u, badPlace %u)",
                m ? " |" : "", names[m], seen, packets, why[NoPlayer], why[Teleporting], why[OnTransport], why[OnPath], why[BadPlace]);
            line += buf;
        }
        return line;
    }
}
