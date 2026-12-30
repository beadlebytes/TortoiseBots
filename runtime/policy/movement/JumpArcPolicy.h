#pragma once

// Landing a jump that players see (AiPlayerbot.ShowJumpsToPlayers) where their game client has the bot. Pure policy, no
// core types, so tools/test_jump_arc_policy.cpp builds it standalone.
//
// A client that gets a jump flies the bot along the arc of its two speeds until the landing arrives, and then puts it where
// the landing says. The jump code planned that spot with an arc of a fixed 48 degrees and landed the bot two server updates
// after the planned time plus the wait for its next turn: on 2026-12-25 the client flew it 1.03 s instead of 0.83 s and
// pulled it back about 1 yd at each landing. So a shown running jump
//  - ends where the client's own arc meets the floor (LandMs), and at that time;
//  - does not start when something stands in the way before that, or when it would come down well below the planned spot
//    (Blocked): the client would fly through a wall and back, and a slow jump planned across a gap would end in it;
//  - lands further along the same line when the bot's turn comes late (Carry), as far as the floor goes on.
// That the client keeps the forward speed of a jump that is past its floor is inferred, not read anywhere.

#include "TravelJumpPolicy.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ai::JumpArcPolicy
{
    using TravelJumpPolicy::Point;

    constexpr std::uint32_t kFirstLookMs = 100; // before that the arc is still at the bot's own feet
    constexpr std::uint32_t kLookStepMs = 50;
    constexpr std::uint32_t kMaxAirMs = 2000;
    constexpr float kPlanSlackYd = 1.0f;  // the plan measures in steps of a tenth of the jump
    constexpr float kPlanDropYd = 2.0f;   // lower than the planned landing: into a gap, or a floor the lookup missed
    constexpr float kFarUpYd = 4.0f;      // higher over both the start and the planned spot than this: the core answered a hilltop, not a floor
    constexpr std::uint64_t kFarUpLineMs = 60000; // one line with a place in this time, for all bots together
    constexpr float kCarryMaxYd = 9.0f;   // 0.6 s late on a fast mount
    constexpr float kCarryStepYd = 1.0f;
    constexpr float kCarryStepUpYd = 1.0f; // floor up or down from one step to the next

    struct Arc
    {
        bool on = false;
        bool mounted = false;
        Point from{0.0f, 0.0f, 0.0f};
        Point land{0.0f, 0.0f, 0.0f};
        float cosA = 1.0f, sinA = 0.0f, hSpeed = 0.0f, vSpeed = 0.0f;
        std::uint32_t takeoffMs = 0;
        std::uint32_t airMs = 0;
        std::uint32_t landAtMs = 0; // the jump time this arc belongs to: another jump (knockback, teleport) has another
    };

    // Where the client has the bot this long after take-off.
    inline Point At(Arc const& a, std::uint32_t elapsedMs)
    {
        float const t = static_cast<float>(elapsedMs) / 1000.0f;
        return {a.from.x + a.cosA * a.hSpeed * t, a.from.y + a.sinA * a.hSpeed * t,
            a.from.z + a.vSpeed * t - 0.5f * TravelJumpPolicy::kGravityYd * t * t};
    }

    // When the arc meets the floor, 0 = not within kMaxAirMs. floorAt(Point) gives the floor's height there and may answer
    // with the point's own height when it is above the floor.
    template <class FloorAt>
    std::uint32_t LandMs(Arc const& a, FloorAt&& floorAt)
    {
        for (std::uint32_t ms = kFirstLookMs; ms <= kMaxAirMs; ms += kLookStepMs)
        {
            Point const p = At(a, ms);
            float const floor = floorAt(p);
            if (!(floor > p.z))
                continue;
            // Between the last look and this one, on a floor as high as here.
            std::uint32_t lo = ms - kLookStepMs, hi = ms;
            while (hi - lo > 1)
            {
                std::uint32_t const mid = (lo + hi) / 2;
                (At(a, mid).z > floor ? lo : hi) = mid;
            }
            return hi;
        }
        return 0;
    }

    inline float ReachYd(Arc const& a, std::uint32_t airMs)
    {
        return a.hSpeed * static_cast<float>(airMs) / 1000.0f;
    }

    // The planned landing (with its look for walls) ends before the client's arc does, or the arc ends well below it.
    inline bool Blocked(float reachYd, float planYd, float landZ, float planZ)
    {
        return reachYd > planYd + kPlanSlackYd || landZ < planZ - kPlanDropYd;
    }

    // How far above both its start and its planned spot the jump ends. Over kFarUpYd it is counted: no jump rises so far, but
    // under a wall set into a hill the core finds no building floor and answers the hill's surface. The start counts because
    // the plan reaches farther than the client's arc: at an edge it lands below, and the arc rightly on the ledge.
    inline float OverYd(float landZ, float planZ, float fromZ)
    {
        return landZ - std::max(planZ, fromZ);
    }

    // Where a landing at elapsedMs goes: along the line of flight as far as the client is, or as far as the way is free.
    // stepTo(from, to) sets to.z to the floor and says whether the bot can stand there with nothing in between.
    template <class StepTo>
    Point Carry(Arc const& a, std::uint32_t elapsedMs, StepTo&& stepTo)
    {
        Point at = a.land;
        if (elapsedMs <= a.airMs)
            return at;
        float const want = std::min(ReachYd(a, elapsedMs - a.airMs), kCarryMaxYd);
        for (float done = 0.0f; done < want;)
        {
            float const step = std::min(kCarryStepYd, want - done);
            Point next{at.x + a.cosA * step, at.y + a.sinA * step, at.z};
            if (!stepTo(at, next) || std::fabs(next.z - at.z) > kCarryStepUpYd)
                break;
            at = next;
            done += step;
        }
        return at;
    }

    // How far the landing moves the bot on the client's screen, flat.
    inline float PullYd(Arc const& a, std::uint32_t elapsedMs, Point const& at)
    {
        Point const seen = At(a, elapsedMs);
        return std::hypot(seen.x - at.x, seen.y - at.y);
    }

    struct Stats
    {
        std::atomic<std::uint32_t> landed[2]{};    // 0 foot, 1 mounted
        std::atomic<std::uint32_t> cutShort[2]{};  // late, and the way on was not free
        TravelJumpPolicy::Hist late[2];            // ms
        TravelJumpPolicy::Hist pull[2];            // the same steps, in hundredths of a yard
        std::atomic<std::uint32_t> blocked{0};     // jumps not started
        std::atomic<std::uint32_t> planKept{0};    // running jumps landed the old way: to a chosen spot, or a player's order
        std::atomic<std::uint32_t> replaced{0};    // another jump took over, or the floor guard moved the landing
        std::atomic<std::uint32_t> farUp{0};       // jumps started to a landing far above start and planned spot
        std::atomic<std::uint32_t> farUpMostCm{0};
        std::atomic<std::uint64_t> farUpNextMs{0}; // when the next line with a place may be written
    };

    inline Stats& Counters()
    {
        static Stats s;
        return s;
    }

    inline void Count(std::atomic<std::uint32_t>& c)
    {
        c.fetch_add(1, std::memory_order_relaxed);
    }

    // Counts one such jump; true when its place gets the line. nowMs is a steady clock.
    inline bool NoteFarUp(Stats& s, float byYd, std::uint64_t nowMs)
    {
        Count(s.farUp);
        std::uint32_t const cm = static_cast<std::uint32_t>(byYd * 100.0f + 0.5f);
        std::uint32_t most = s.farUpMostCm.load(std::memory_order_relaxed);
        while (cm > most && !s.farUpMostCm.compare_exchange_weak(most, cm, std::memory_order_relaxed)) {}
        std::uint64_t next = s.farUpNextMs.load(std::memory_order_relaxed);
        return nowMs >= next && s.farUpNextMs.compare_exchange_strong(next, nowMs + kFarUpLineMs, std::memory_order_relaxed);
    }

    inline void Landed(Stats& s, Arc const& a, std::uint32_t elapsedMs, Point const& at)
    {
        int const i = a.mounted ? 1 : 0;
        std::uint32_t const lateMs = elapsedMs > a.airMs ? elapsedMs - a.airMs : 0;
        Count(s.landed[i]);
        if (std::hypot(at.x - a.land.x, at.y - a.land.y) + 0.05f < ReachYd(a, lateMs))
            Count(s.cutShort[i]);
        s.late[i].Add(lateMs);
        s.pull[i].Add(static_cast<std::uint32_t>(PullYd(a, elapsedMs, at) * 100.0f));
    }

    // The minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s)
    {
        using TravelJumpPolicy::Hist;
        static char const* const names[2] = {"foot", "mounted"};
        std::string line = "JUMPLAND";
        char buf[240];
        for (int i = 0; i < 2; ++i)
        {
            std::uint32_t late[Hist::kBuckets], pull[Hist::kBuckets];
            std::uint32_t const lateMax = s.late[i].Take(late), pullMax = s.pull[i].Take(pull);
            std::snprintf(buf, sizeof(buf), " %s %u (late p50/p95/max %u/%u/%u ms, pull-back p50/p95/max %.2f/%.2f/%.2f yd, cut short %u) |",
                names[i], s.landed[i].exchange(0, std::memory_order_relaxed), Hist::Percentile(late, 50), Hist::Percentile(late, 95), lateMax,
                Hist::Percentile(pull, 50) / 100.0, Hist::Percentile(pull, 95) / 100.0, pullMax / 100.0,
                s.cutShort[i].exchange(0, std::memory_order_relaxed));
            line += buf;
        }
        std::snprintf(buf, sizeof(buf), " blocked %u, plan kept %u, replaced %u, far up %u (at most %.2f yd)", s.blocked.exchange(0, std::memory_order_relaxed),
            s.planKept.exchange(0, std::memory_order_relaxed), s.replaced.exchange(0, std::memory_order_relaxed),
            s.farUp.exchange(0, std::memory_order_relaxed), s.farUpMostCm.exchange(0, std::memory_order_relaxed) / 100.0);
        return line + buf;
    }
}
