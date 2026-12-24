#pragma once

// C1/C2 (AiPlayerbot.BotTurnDeadlineMs): a per-bot turn deadline for pool bots.
//
// updateOneBot sets a thread-local deadline at the start of a pool bot's turn
// (Begin) and clears it at the end (End). Work only yields inside a YieldScope:
// the travel pick visit and the three travel moves (move to travel target,
// move to rpg target, find corpse) open one. Every other caller (group picks,
// GM and debug commands, tools, the seek walkout) never sees Over() true, so
// it behaves as before. With the switch at 0 no deadline is ever set.
//
// A deadline abort is not a failure: the route search returns empty with
// LastRouteFail() == "deadline", and every reader of that result treats it as
// "try again next turn" (no fail tally, no unstuck, no park, no no-path mark).
//
// Progress guard: after kGraceAfter back-to-back aborted turns a bot's next
// turn runs with no deadline (GraceTurn), so a search finishes within at most
// kGraceAfter + 1 turns. Pure parts (GraceTurn, NextStreak, FollowUpAllowed)
// are tested in tools/test_turn_deadline.cpp.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace turndeadline
{
    enum class AbortSite : uint8_t { Route = 0, Pick = 1, Move = 2 };

    constexpr uint8_t kGraceAfter = 3;

    inline uint64_t NowUs()
    {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    // Per-thread turn state (updateOneBot runs on the world thread and on the
    // parallel-phase runner threads; one turn per thread at a time).
    struct TurnState
    {
        uint64_t deadlineUs = 0;   // 0: no deadline this turn
        uint32_t yieldDepth = 0;   // >0 inside a YieldScope
        uint32_t routeAborts = 0;  // route aborts so far on this thread (never reset; compare before/after)
        uint8_t abortedSites = 0;  // bit per AbortSite this turn
        bool grace = false;        // this turn is a grace turn (GraceScope; read by the slow turn line)
    };

    inline TurnState& Local()
    {
        static thread_local TurnState state;
        return state;
    }

    // Read-and-reset counters for the 30 s BOTPERF report.
    struct Stats
    {
        std::atomic<uint32_t> aborts[3]{};             // turns aborted at route / pick / move
        std::atomic<uint32_t> cappedTurns{ 0 };        // pool turns that ran with a deadline
        std::atomic<uint32_t> abortedTurns{ 0 };       // capped turns with any abort
        std::atomic<uint32_t> graceTurns{ 0 };         // pool turns run without a deadline after kGraceAfter aborts
        std::atomic<uint32_t> overrunTurns{ 0 };       // pool turns that ended past the deadline
        std::atomic<uint32_t> overrunNoFollowUp{ 0 };  // follow-ups / due-at-once refused after an abort or overrun
        std::atomic<uint32_t> rpgStops{ 0 };           // rpg target lists cut short (RpgTargetYield)
        std::atomic<uint32_t> graceRanOut{ 0 };        // grace turns that hit their own limit (BotTurnGraceMs)
        std::atomic<uint32_t> setAside{ 0 };           // targets set aside as "no route" by such a turn
    };

    inline Stats& TheStats()
    {
        static Stats stats;
        return stats;
    }

    // True only inside a YieldScope of a turn that has a deadline, once it has passed.
    inline bool Over()
    {
        TurnState const& state = Local();
        return state.deadlineUs != 0 && state.yieldDepth != 0 && NowUs() >= state.deadlineUs;
    }

    // Counts each site at most once per turn.
    inline void NoteAbort(AbortSite site)
    {
        TurnState& state = Local();
        uint8_t const bit = static_cast<uint8_t>(1u << static_cast<uint8_t>(site));
        if (site == AbortSite::Route)
            ++state.routeAborts;
        if (state.abortedSites & bit)
            return;
        state.abortedSites |= bit;
        TheStats().aborts[static_cast<uint8_t>(site)].fetch_add(1, std::memory_order_relaxed);
    }

    inline uint32_t RouteAbortsSoFar() { return Local().routeAborts; }

    // The live switch (AiPlayerbot.BotTurnDeadlineMs), set by the host adapter at
    // start and on .reload config. 0 = off. The key's default (20) lives in the
    // host adapter's read; this holds 0 until the first world tick reads it.
    inline std::atomic<uint32_t>& DeadlineMs()
    {
        static std::atomic<uint32_t> ms{ 0 }; // T4: locked (an atomic)
        return ms;
    }

    // The limit of a grace turn (AiPlayerbot.BotTurnGraceMs), set with DeadlineMs().
    // 0 = a grace turn has no limit.
    inline std::atomic<uint32_t>& GraceMs()
    {
        static std::atomic<uint32_t> ms{ 0 }; // T4: locked (an atomic)
        return ms;
    }

    // Pure: when this turn's searches must stop (0 = never). A capped turn stops at the
    // deadline, a grace turn at its own limit.
    inline uint64_t StopAtUs(uint64_t startUs, uint32_t deadlineMs, uint32_t graceMs, bool capped)
    {
        uint32_t const ms = !deadlineMs ? 0 : capped ? deadlineMs : graceMs;
        return ms ? startUs + static_cast<uint64_t>(ms) * 1000 : 0;
    }

    // This is a grace turn and its limit has passed: the search it cut short already had a
    // full grace turn, so its target is set aside instead of being tried again.
    inline bool GraceRanOut()
    {
        TurnState const& state = Local();
        return state.grace && state.deadlineUs != 0 && NowUs() >= state.deadlineUs;
    }

    inline void NoteSetAside() { TheStats().setAside.fetch_add(1, std::memory_order_relaxed); }

    // MoveTo2 returned false because the route search hit the deadline (not a
    // move failure). The caller takes it (test-and-clear) and reports the action
    // as done, so no fail tally, unstuck or no-path logic runs.
    // SetAside: the search ran out of a grace turn. The caller drops the target instead.
    enum class MoveAbort : uint8_t { None = 0, Retry = 1, SetAside = 2 };

    inline MoveAbort& MoveAbortFlag()
    {
        static thread_local MoveAbort flag = MoveAbort::None;
        return flag;
    }

    // A plan still being made on the think pool: always try again.
    inline void SetMoveAbort() { MoveAbortFlag() = MoveAbort::Retry; }

    // The route search was cut short by the turn's limit.
    inline void SetMoveSearchAbort() { MoveAbortFlag() = GraceRanOut() ? MoveAbort::SetAside : MoveAbort::Retry; }

    inline MoveAbort TakeMoveAbortKind()
    {
        MoveAbort& flag = MoveAbortFlag();
        MoveAbort const was = flag;
        flag = MoveAbort::None;
        return was;
    }

    inline bool TakeMoveAbort() { return TakeMoveAbortKind() != MoveAbort::None; }

    inline void Begin(uint64_t deadlineUs)
    {
        TurnState& state = Local();
        state.deadlineUs = deadlineUs;
        state.abortedSites = 0;
    }

    struct TurnEnd
    {
        bool aborted = false;
    };

    inline TurnEnd End()
    {
        TurnState& state = Local();
        TurnEnd const end{ state.abortedSites != 0 };
        state.deadlineUs = 0;
        state.abortedSites = 0;
        return end;
    }

    class YieldScope
    {
    public:
        explicit YieldScope(bool on = true) : m_on(on) { if (m_on) ++Local().yieldDepth; }
        ~YieldScope() { if (m_on) --Local().yieldDepth; }
        YieldScope(YieldScope const&) = delete;
        YieldScope& operator=(YieldScope const&) = delete;
    private:
        bool m_on;
    };

    // True inside a YieldScope on this thread (a travel move: AsyncMovePlan launches only there).
    inline bool InYieldScope() { return Local().yieldDepth != 0; }

    // AiPlayerbot.RpgTargetYield: may the scoring of a list stop here? Past the deadline and with something to choose from.
    // Not an abort: the turn ends with a choice, so no streak. The scope is open for the check only: what a score asks for
    // is never cut short.
    inline bool StopScoring(bool on, uint32_t scored)
    {
        if (!on || !scored)
            return false;
        YieldScope scope;
        return Over();
    }

    // One bot turn: Begin on construction when it has a deadline (deadlineUs != 0), End on
    // destruction if Finish() was not called (an exception leaves no deadline armed on the thread).
    class TurnScope
    {
    public:
        explicit TurnScope(uint64_t deadlineUs) : m_armed(deadlineUs != 0) { if (m_armed) Begin(deadlineUs); }
        ~TurnScope() { if (m_armed) End(); }
        TurnEnd Finish()
        {
            if (!m_armed)
                return TurnEnd{};
            m_armed = false;
            return End();
        }
        TurnScope(TurnScope const&) = delete;
        TurnScope& operator=(TurnScope const&) = delete;
    private:
        bool m_armed;
    };

    // Marks the thread's current turn as a grace turn while it lives (the slow turn line
    // says grace=1 for it). Restores the old value, so a nested scope is harmless.
    class GraceScope
    {
    public:
        explicit GraceScope(bool grace) : m_was(Local().grace) { Local().grace = grace; }
        ~GraceScope() { Local().grace = m_was; }
        GraceScope(GraceScope const&) = delete;
        GraceScope& operator=(GraceScope const&) = delete;
    private:
        bool m_was;
    };

    inline bool GraceNow() { return Local().grace; }

    // Pure: a turn after kGraceAfter back-to-back aborts runs without a deadline.
    inline bool GraceTurn(uint8_t abortStreak) { return abortStreak >= kGraceAfter; }

    // Pure: the streak after a turn. Any turn without a deadline abort (an
    // uncapped or grace turn included) resets it.
    inline uint8_t NextStreak(uint8_t streak, bool capped, bool aborted)
    {
        if (!capped || !aborted)
            return 0;
        return streak < 255 ? static_cast<uint8_t>(streak + 1) : streak;
    }

    // Pure (C2): a follow-up step this tick only when the turn neither aborted nor overran.
    inline bool FollowUpAllowed(bool aborted, bool overrun) { return !aborted && !overrun; }

    // Pure: a turn overran when it had a deadline budget and ran at least that long.
    inline bool Overran(uint32_t deadlineMs, uint64_t turnUs)
    {
        return deadlineMs != 0 && turnUs >= static_cast<uint64_t>(deadlineMs) * 1000;
    }

    inline std::string TakeLine(uint32_t deadlineMs)
    {
        Stats& s = TheStats();
        char buf[384];
        std::snprintf(buf, sizeof(buf),
            "turnDeadline ms=%u cappedTurns=%u abortedTurns=%u deadlineAborts=%u/%u/%u deadlineGraceTurns=%u overrunTurns=%u overrunNoFollowUp=%u rpgStops=%u graceMs=%u graceRanOut=%u setAside=%u",
            deadlineMs,
            s.cappedTurns.exchange(0, std::memory_order_relaxed),
            s.abortedTurns.exchange(0, std::memory_order_relaxed),
            s.aborts[0].exchange(0, std::memory_order_relaxed),
            s.aborts[1].exchange(0, std::memory_order_relaxed),
            s.aborts[2].exchange(0, std::memory_order_relaxed),
            s.graceTurns.exchange(0, std::memory_order_relaxed),
            s.overrunTurns.exchange(0, std::memory_order_relaxed),
            s.overrunNoFollowUp.exchange(0, std::memory_order_relaxed),
            s.rpgStops.exchange(0, std::memory_order_relaxed),
            GraceMs().load(std::memory_order_relaxed),
            s.graceRanOut.exchange(0, std::memory_order_relaxed),
            s.setAside.exchange(0, std::memory_order_relaxed));
        return buf;
    }
}
}
