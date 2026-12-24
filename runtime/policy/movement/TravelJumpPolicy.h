#pragma once

// R7 J1 travel-jump bursts (AiPlayerbot.TravelJump, default 0): pure policy, no
// core types, so tools/test_travel_jump_policy.cpp builds it standalone.
//
// Some bots (a stable guid hash, TravelJumpJumpyShare) jump while they travel
// near a player, in short bursts: after 60-120 s of running with the gate open,
// a 3-5 s burst of forward jumps with 100-500 ms of running between them. A
// mounted bot under TravelJumpMountedChain jumps again on the landing itself.
// Burst state is per bot (BurstState, held by the bot's own AI value); only the
// config and the minute counters are shared, and those are atomics.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ai::TravelJumpPolicy
{
    // ---- who jumps --------------------------------------------------------

    inline std::uint64_t Mix(std::uint64_t x)
    {
        // splitmix64 finaliser: guids are sequential, so hash before the share cut.
        x += 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    }

    // share is per 10000 (2500 = 25%). The same bot every session.
    inline bool IsJumpy(std::uint64_t guid, std::uint32_t sharePer10k)
    {
        if (sharePer10k >= 10000)
            return true;
        return (Mix(guid) % 10000u) < sharePer10k;
    }

    // The old non-combat random-jump roll (JumpNoCombatChance) as a stable per-bot
    // trait: salted so it is independent of IsJumpy, checked live by the trigger.
    inline bool InRandomJumpShare(std::uint64_t guid, float chance)
    {
        if (chance >= 1.0f)
            return true;
        if (chance <= 0.0f)
            return false;
        return (Mix(guid ^ 0x52414E444A554D50ull) % 10000u) < static_cast<std::uint32_t>(chance * 10000.0f);
    }

    // lo..hi inclusive from a random roll; hi < lo gives lo.
    inline std::uint32_t Pick(std::uint32_t lo, std::uint32_t hi, std::uint32_t roll)
    {
        if (hi <= lo)
            return lo;
        return lo + roll % (hi - lo + 1);
    }

    // getMSTime wraps: "at" has come once the signed difference is not negative.
    inline bool Reached(std::uint32_t nowMs, std::uint32_t atMs)
    {
        return static_cast<std::int32_t>(nowMs - atMs) >= 0;
    }

    inline std::uint32_t Until(std::uint32_t nowMs, std::uint32_t atMs)
    {
        return Reached(nowMs, atMs) ? 0u : atMs - nowMs;
    }

    // ---- straight ahead ---------------------------------------------------

    constexpr float kFootMinAheadYd = 8.0f;
    constexpr float kMountedExtraYd = 3.0f;
    constexpr float kMaxAngleDeg = 15.0f;

    // The next path point (dx, dy from the bot) is at least minDist away and
    // within kMaxAngleDeg of the facing. A corner skips that one jump.
    inline bool StraightAhead(float facing, float dx, float dy, float minDist)
    {
        float const dist = std::sqrt(dx * dx + dy * dy);
        if (dist < minDist)
            return false;
        float diff = std::atan2(dy, dx) - facing;
        float const pi = 3.14159265358979f;
        while (diff > pi)
            diff -= 2.0f * pi;
        while (diff < -pi)
            diff += 2.0f * pi;
        return std::fabs(diff) <= kMaxAngleDeg * pi / 180.0f;
    }

    inline float MinAheadYd(bool mounted, float jumpLengthYd)
    {
        return mounted ? std::max(kFootMinAheadYd, jumpLengthYd + kMountedExtraYd) : kFootMinAheadYd;
    }

    // ---- gate -------------------------------------------------------------

    enum Stop : int
    {
        StopWater = 0,
        StopCombat,
        StopNoPlayer,
        StopNotMoving,
        StopTransport,
        StopOther, // dead, out of world, map not allowed, not jumpy any more, walking
        StopCount
    };

    inline char const* StopName(int s)
    {
        static char const* const names[StopCount] = {"water", "combat", "noPlayer", "notMoving", "transport", "other"};
        return s >= 0 && s < StopCount ? names[s] : "?";
    }

    struct GateFacts
    {
        bool alive = true;
        bool jumpy = true;
        bool mapAllowed = true;
        bool walking = false;
        bool combat = false;
        bool water = false;     // swimming or standing in water
        bool transport = false; // on a transport or taxi
        bool playerNear = true;
        bool moving = true;
    };

    // -1 when the gate is open, else the Stop that closes it (first that fails).
    inline int GateStop(GateFacts const& f)
    {
        if (!f.alive || !f.jumpy || !f.mapAllowed || f.walking)
            return StopOther;
        if (f.combat)
            return StopCombat;
        if (f.transport)
            return StopTransport;
        if (f.water)
            return StopWater;
        if (!f.playerNear)
            return StopNoPlayer;
        if (!f.moving)
            return StopNotMoving;
        return -1;
    }

    // ---- per-bot state ----------------------------------------------------

    struct Point
    {
        float x, y, z;
    };

    struct BurstState
    {
        // gate clock (runs only while the gate is seen open)
        std::uint32_t lastOpenMs = 0;  // when the gate was last seen open (0 = never)
        std::uint32_t openMs = 0;      // gate-open time banked toward the next burst
        std::uint32_t dueAfterMs = 0;  // bank needed for the next burst (0 = not picked yet)
        // burst
        bool inBurst = false;
        bool mounted = false;
        std::uint32_t burstEndMs = 0;
        std::uint32_t nextJumpAtMs = 0;
        std::uint32_t landAtMs = 0;    // when the jump in the air lands (0 = not known yet)
        std::uint32_t jumps = 0;
        // the travel path kept across the jump
        bool pathSaved = false;
        std::uint32_t mapId = 0;
        std::vector<Point> points;
        // repaths are counted until this (a burst and 10 s after it)
        std::uint32_t recentUntilMs = 0;
    };

    // A turn gap longer than this means the gate was not watched: bank nothing.
    constexpr std::uint32_t kMaxClockStepMs = 5000;
    constexpr std::uint32_t kRecentAfterBurstMs = 10000;

    // Banks gate-open time; true when the next burst is due. dueMs is the
    // bank wanted, picked by the caller from BurstEveryMin/MaxSec when 0.
    inline bool AdvanceClock(BurstState& s, std::uint32_t nowMs, bool gateOpen)
    {
        if (!gateOpen)
        {
            s.lastOpenMs = 0;
            return false;
        }
        if (s.lastOpenMs)
        {
            std::uint32_t const step = nowMs - s.lastOpenMs;
            if (step <= kMaxClockStepMs)
                s.openMs += step;
        }
        s.lastOpenMs = nowMs ? nowMs : 1;
        return s.dueAfterMs && s.openMs >= s.dueAfterMs;
    }

    inline void StartBurst(BurstState& s, std::uint32_t nowMs, bool mounted, std::uint32_t burstMs)
    {
        s.inBurst = true;
        s.mounted = mounted;
        s.burstEndMs = nowMs + burstMs;
        s.nextJumpAtMs = nowMs;
        s.landAtMs = 0;
        s.jumps = 0;
        s.openMs = 0;
        s.dueAfterMs = 0; // the caller picks the next one
        s.recentUntilMs = s.burstEndMs + kRecentAfterBurstMs;
    }

    inline void EndBurst(BurstState& s, std::uint32_t nowMs)
    {
        s.inBurst = false;
        s.landAtMs = 0;
        s.pathSaved = false;
        s.points.clear();
        s.lastOpenMs = 0;
        s.recentUntilMs = nowMs + kRecentAfterBurstMs;
    }

    // How soon the bot looks again when the moment is due now, or not known yet.
    constexpr std::uint32_t kTurnPollMs = 50;

    // The wait until the bot's next turn. The engine is held to the end of the
    // burst through the AI delay (delayMs), but the bot itself must be back for
    // the landing, the next jump and the burst's end: waiting out delayMs left it
    // standing about 2 s after each jump. Only ever shortens delayMs.
    inline std::uint32_t TurnWaitMs(BurstState const& s, std::uint32_t nowMs, bool airborne, std::uint32_t delayMs)
    {
        if (!s.inBurst)
            return delayMs;
        std::uint32_t wait = 0;
        if (airborne)
        {
            // The landing step lands once the jump time is past, not on it.
            if (s.landAtMs)
                wait = Until(nowMs, s.landAtMs + 1);
        }
        else
            wait = std::min(Until(nowMs, s.nextJumpAtMs), Until(nowMs, s.burstEndMs));
        return std::min(delayMs, wait ? wait : kTurnPollMs);
    }

    // ---- config (re-read live on `.reload config`) -------------------------

    struct Config
    {
        std::atomic<bool> on{false};
        std::atomic<bool> mountedChain{false};
        std::atomic<std::uint32_t> sharePer10k{2500};
        std::atomic<std::uint32_t> everyMinMs{60000};
        std::atomic<std::uint32_t> everyMaxMs{120000};
        std::atomic<std::uint32_t> burstMinMs{3000};
        std::atomic<std::uint32_t> burstMaxMs{5000};
        std::atomic<std::uint32_t> gapMinMs{100};
        std::atomic<std::uint32_t> gapMaxMs{500};
    };

    inline Config& Cfg()
    {
        static Config c;
        return c;
    }

    // One key (name without "AiPlayerbot.TravelJump") from its text. False
    // for an unknown key or an empty value.
    inline bool ApplyKey(Config& c, std::string const& suffix, std::string const& value)
    {
        if (value.empty())
            return false;
        long const n = std::atol(value.c_str());
        std::uint32_t const u = n > 0 ? static_cast<std::uint32_t>(n) : 0u;
        if (suffix.empty())
            c.on.store(n != 0);
        else if (suffix == "MountedChain")
            c.mountedChain.store(n != 0);
        else if (suffix == "JumpyShare")
        {
            double const share = std::atof(value.c_str());
            double const clamped = share < 0.0 ? 0.0 : share > 1.0 ? 1.0 : share;
            c.sharePer10k.store(static_cast<std::uint32_t>(clamped * 10000.0 + 0.5));
        }
        else if (suffix == "BurstEveryMinSec")
            c.everyMinMs.store(u * 1000u);
        else if (suffix == "BurstEveryMaxSec")
            c.everyMaxMs.store(u * 1000u);
        else if (suffix == "BurstMinMs")
            c.burstMinMs.store(u);
        else if (suffix == "BurstMaxMs")
            c.burstMaxMs.store(u);
        else if (suffix == "GapMinMs")
            c.gapMinMs.store(u);
        else if (suffix == "GapMaxMs")
            c.gapMaxMs.store(u);
        else
            return false;
        return true;
    }

    // ---- minute counters ----------------------------------------------------

    // 10 ms buckets to 2 s, then one overflow bucket, and the real longest value.
    struct Hist
    {
        static constexpr std::uint32_t kStepMs = 10;
        static constexpr std::uint32_t kBuckets = 201;
        std::atomic<std::uint32_t> b[kBuckets];
        std::atomic<std::uint32_t> maxMs{0};

        Hist()
        {
            for (auto& x : b)
                x.store(0, std::memory_order_relaxed);
        }

        void Add(std::uint32_t ms)
        {
            std::uint32_t seen = maxMs.load(std::memory_order_relaxed);
            while (seen < ms && !maxMs.compare_exchange_weak(seen, ms, std::memory_order_relaxed))
            {
            }
            std::uint32_t const i = std::min(ms / kStepMs, kBuckets - 1);
            b[i].fetch_add(1, std::memory_order_relaxed);
        }

        // Takes the counts and clears them (the minute line's window). Returns the
        // longest value added in the window, 0 when there was none.
        std::uint32_t Take(std::uint32_t (&out)[kBuckets])
        {
            for (std::uint32_t i = 0; i < kBuckets; ++i)
                out[i] = b[i].exchange(0, std::memory_order_relaxed);
            return maxMs.exchange(0, std::memory_order_relaxed);
        }

        // The bucket's upper edge at percentile p (0-100); 0 when empty. 2010 means
        // "2 s or more": the line's max says how long it really was.
        static std::uint32_t Percentile(std::uint32_t const (&c)[kBuckets], std::uint32_t p)
        {
            std::uint64_t total = 0;
            for (std::uint32_t v : c)
                total += v;
            if (!total)
                return 0;
            std::uint64_t const want = (total * p + 99) / 100;
            std::uint64_t seen = 0;
            for (std::uint32_t i = 0; i < kBuckets; ++i)
            {
                seen += c[i];
                if (seen >= want && c[i])
                    return (i + 1) * kStepMs;
            }
            return kBuckets * kStepMs;
        }
    };

    struct Stats
    {
        std::atomic<std::uint32_t> burstsFoot{0};
        std::atomic<std::uint32_t> burstsMounted{0};
        std::atomic<std::uint32_t> jumps{0};
        std::atomic<std::uint32_t> stops[StopCount];
        std::atomic<std::uint32_t> cornerSkips{0};
        std::atomic<std::uint32_t> idleJumps{0};
        std::atomic<std::uint32_t> repaths{0};
        Hist landToNext; // mounted chain: landing -> next jump
        Hist resumeGap;  // landing -> travel path re-launched

        Stats()
        {
            for (auto& s : stops)
                s.store(0, std::memory_order_relaxed);
        }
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

    // The minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s)
    {
        std::uint32_t const foot = s.burstsFoot.exchange(0, std::memory_order_relaxed);
        std::uint32_t const mounted = s.burstsMounted.exchange(0, std::memory_order_relaxed);
        std::uint32_t const jumps = s.jumps.exchange(0, std::memory_order_relaxed);
        std::uint32_t stops[StopCount];
        for (int i = 0; i < StopCount; ++i)
            stops[i] = s.stops[i].exchange(0, std::memory_order_relaxed);
        std::uint32_t const corners = s.cornerSkips.exchange(0, std::memory_order_relaxed);
        std::uint32_t const idle = s.idleJumps.exchange(0, std::memory_order_relaxed);
        std::uint32_t const repaths = s.repaths.exchange(0, std::memory_order_relaxed);
        std::uint32_t land[Hist::kBuckets];
        std::uint32_t gap[Hist::kBuckets];
        std::uint32_t const landMax = s.landToNext.Take(land);
        std::uint32_t const gapMax = s.resumeGap.Take(gap);

        char buf[640];
        std::snprintf(buf, sizeof(buf),
            "TRAVELJUMP bursts %u (foot %u, mounted %u) jumps %u | ended early: water %u, combat %u, noPlayer %u, "
            "notMoving %u, transport %u, other %u | corner skips %u | idleJumps %u | landing->next jump p50/p95/max %u/%u/%u ms "
            "(mounted) | resume gap p50/p95/max %u/%u/%u ms, repaths %u",
            foot + mounted, foot, mounted, jumps, stops[StopWater], stops[StopCombat], stops[StopNoPlayer],
            stops[StopNotMoving], stops[StopTransport], stops[StopOther], corners, idle,
            Hist::Percentile(land, 50), Hist::Percentile(land, 95), landMax, Hist::Percentile(gap, 50),
            Hist::Percentile(gap, 95), gapMax, repaths);
        return buf;
    }
}
