#pragma once

// What players see between two running jumps (AiPlayerbot.ShowJumpRunStyle, default 0). Pure policy, no core types, so
// tools/test_jump_run_policy.cpp builds it standalone.
//
// A game client plays the movements of a player (jump, landing, place) a little later, by their time stamp. A server path
// starts at once and throws away what still waits. A jumping bot sent its next path within 1 ms of each landing, so about
// half of the landings never played, and the path's stop at the next take-off pulled the bot to the server's spot
// (2026-12-26). So:
//  0  as before: a stop, a start forward and a jump; a landing and at once two paths.
//  1  the jump and the landing keep "forward" on, so the client runs the bot on by itself. The take-off's stop is not
//     sent, and the next path goes out PathHoldMs after the landing, from the spot the bot has reached by then.
//  2  the path between two jumps is not sent at all. The client gets the bot's place instead, as from a player's client:
//     at each bend, each half yard up or down, and at least every HeartbeatMs. The path is sent again when the jumps end.
//
// LeadMs, style 2 only: a client starts the jump pose only for a jump that reaches it before it is due, as a real player's
// does. One that is due at once flies with running legs. So players get the bot's place now and, right after it, the jump
// with a stamp LeadMs later, from the spot the bot runs to by then. The server takes off at that time too.
//
// PlaceAgain, with LeadMs only: a client may let the bot fall a little by itself while the jump waits, and a falling bot gets no
// jump pose (read in the client, not proven on screen). So the bot's place at the take-off goes out too, due 1 ms before the jump.
//
// With "forward" on the client runs the bot straight on until it hears something else. clientRuns remembers that, and
// Next() pays it back on every way out: a place, a path or a stop.
//
// State is per bot (an AI value). It is written by the bot's own turn and by the path hook, on the thread that moves the
// bot. Config and counters are shared, and atomics.

#include "TravelJumpPolicy.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ai::JumpRunPolicy
{
    using TravelJumpPolicy::Point;
    using TravelJumpPolicy::Reached;
    using TravelJumpPolicy::Until;

    // ---- config (re-read live on `.reload config`) -------------------------

    constexpr std::uint32_t kMaxHoldMs = 1000;
    constexpr std::uint32_t kMinHeartbeatMs = 100;
    constexpr std::uint32_t kMaxHeartbeatMs = 2000;
    constexpr std::uint32_t kMaxLeadMs = 300;

    struct Config
    {
        std::atomic<std::uint32_t> style{0};
        std::atomic<std::uint32_t> holdMs{150};
        std::atomic<std::uint32_t> heartbeatMs{500};
        std::atomic<std::uint32_t> leadMs{0};
        std::atomic<bool> placeAgain{false};
        // A style above 0 was set since the start: until then nothing here runs, and after a switch back to 0 the bots
        // that still run hidden are put right.
        std::atomic<bool> used{false};
    };

    inline Config& Cfg()
    {
        static Config c;
        return c;
    }

    inline std::uint32_t ParseClamped(std::string const& value, std::uint32_t lo, std::uint32_t hi, std::uint32_t fallback)
    {
        if (value.empty())
            return fallback;
        long const n = std::atol(value.c_str());
        return n <= static_cast<long>(lo) ? lo : n >= static_cast<long>(hi) ? hi : static_cast<std::uint32_t>(n);
    }

    inline void Apply(Config& c, std::string const& style, std::string const& hold, std::string const& heartbeat,
        std::string const& lead, std::string const& placeAgain)
    {
        c.placeAgain.store(std::atoi(placeAgain.c_str()) > 0, std::memory_order_relaxed);
        c.leadMs.store(ParseClamped(lead, 0, kMaxLeadMs, 0), std::memory_order_relaxed);
        c.holdMs.store(ParseClamped(hold, 0, kMaxHoldMs, 150), std::memory_order_relaxed);
        c.heartbeatMs.store(ParseClamped(heartbeat, kMinHeartbeatMs, kMaxHeartbeatMs, 500), std::memory_order_relaxed);
        std::uint32_t const s = ParseClamped(style, 0, 2, 0);
        c.style.store(s, std::memory_order_relaxed);
        if (s)
            c.used.store(true, std::memory_order_relaxed);
    }

    // ---- a place on the route ----------------------------------------------

    constexpr float kMinLegYd = 0.05f; // shorter, flat: no direction of its own
    constexpr float kBendRad = 0.05f;  // about 3 degrees
    constexpr float kSlopeYd = 0.5f;
    constexpr std::uint32_t kMinPlaceMs = 50; // no two places closer than a server update

    inline float Length(Point const& a, Point const& b)
    {
        return std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z));
    }

    inline float Length(std::vector<Point> const& pts)
    {
        float yd = 0.0f;
        for (std::size_t i = 1; i < pts.size(); ++i)
            yd += Length(pts[i - 1], pts[i]);
        return yd;
    }

    // Where a leg from here leads. False when it is too short to say.
    inline bool Heading(Point const& a, Point const& b, float& facing)
    {
        if (std::hypot(b.x - a.x, b.y - a.y) < kMinLegYd)
            return false;
        facing = std::atan2(b.y - a.y, b.x - a.x);
        if (facing < 0.0f)
            facing += TravelJumpPolicy::kFullTurn;
        return true;
    }

    inline float Between(float a, float b)
    {
        return std::fabs(std::remainder(a - b, TravelJumpPolicy::kFullTurn));
    }

    struct Place
    {
        Point at{0.0f, 0.0f, 0.0f};
        float facing = 0.0f;
        bool faces = false;   // there is a direction to run in
        std::size_t next = 0; // the first point still ahead, pts.size() at the end
    };

    // The spot this far along the route pts, and where the bot runs from there.
    inline Place Along(std::vector<Point> const& pts, float yd)
    {
        Place p;
        if (pts.empty())
            return p;
        p.at = pts[0];
        p.next = 1;
        float left = std::max(yd, 0.0f);
        for (; p.next < pts.size(); ++p.next)
        {
            Point const& to = pts[p.next];
            float const leg = Length(p.at, to);
            if (left < leg)
            {
                float const part = left / leg;
                p.at = {p.at.x + (to.x - p.at.x) * part, p.at.y + (to.y - p.at.y) * part, p.at.z + (to.z - p.at.z) * part};
                break;
            }
            left -= leg;
            p.at = to;
        }
        for (std::size_t i = p.next; i < pts.size() && !p.faces; ++i)
            p.faces = Heading(p.at, pts[i], p.facing);
        return p;
    }

    constexpr float kStopAheadYd = 0.25f;
    constexpr float kStopFarYd = 10.0f; // more is no late update, also for a fast rider
    constexpr float kStopFloorYd = 4.0f; // more up or down is another floor

    // A stop at the server's spot would put the bot ahead of where its players see it: they were told at `at`, running
    // towards facing, this long ago. Sets seen to where they have it.
    inline bool StopAhead(Point const& at, float facing, std::int32_t forMs, float speed, Point const& server, Point& seen)
    {
        float const yd = speed * static_cast<float>(std::max(forMs, 0)) / 1000.0f;
        float const c = std::cos(facing), s = std::sin(facing);
        seen = {at.x + c * yd, at.y + s * yd, server.z};
        float const x = server.x - seen.x, y = server.y - seen.y;
        return x * c + y * s > kStopAheadYd && std::hypot(x, y) < kStopFarYd;
    }

    constexpr float kLeadOffYd = 0.15f;

    // Where a client that gets the place pts[0] now draws the bot after yd of running: straight on and flat, the height is
    // the route's. False when the route has left that line by then, or is over.
    inline bool LeadSpot(std::vector<Point> const& pts, float yd, Place& p)
    {
        p = Along(pts, 0.0f);
        if (!p.faces)
            return false;
        Point const from = p.at;
        float left = yd;
        for (; p.next < pts.size(); ++p.next)
        {
            Point const& to = pts[p.next];
            float const leg = std::hypot(to.x - p.at.x, to.y - p.at.y);
            if (left < leg)
            {
                float const part = left / leg;
                p.at = {p.at.x + (to.x - p.at.x) * part, p.at.y + (to.y - p.at.y) * part, p.at.z + (to.z - p.at.z) * part};
                float const x = from.x + std::cos(p.facing) * yd, y = from.y + std::sin(p.facing) * yd;
                bool const straight = std::hypot(p.at.x - x, p.at.y - y) <= kLeadOffYd;
                p.at.x = x;
                p.at.y = y;
                return straight;
            }
            left -= leg;
            p.at = to;
        }
        return false;
    }

    // How long the client may run on by itself after it got the place p: until the next bend, half a yard up or down, or the
    // heartbeat, whichever is first.
    inline std::uint32_t NextPlaceMs(std::vector<Point> const& pts, Place const& p, float speed, std::uint32_t heartbeatMs)
    {
        if (!(speed > 0.1f))
            return heartbeatMs;
        float const limit = speed * static_cast<float>(heartbeatMs) / 1000.0f;
        float yd = 0.0f;
        Point from = p.at;
        for (std::size_t i = p.next; i < pts.size() && yd < limit; ++i)
        {
            Point const& to = pts[i];
            float facing = 0.0f;
            if (Heading(from, to, facing) && Between(facing, p.facing) > kBendRad)
                break;
            float const leg = Length(from, to), rise = to.z - from.z;
            float const off = from.z - p.at.z;
            if (std::fabs(off + rise) > kSlopeYd)
            {
                float const room = (rise > 0.0f ? kSlopeYd : -kSlopeYd) - off;
                yd += leg * std::min(std::max(room / rise, 0.0f), 1.0f);
                break;
            }
            yd += leg;
            from = to;
        }
        return std::max(static_cast<std::uint32_t>(std::ceil(std::min(yd, limit) * 1000.0f / speed)), kMinPlaceMs);
    }

    // ---- per-bot state ----------------------------------------------------

    struct State
    {
        std::uint32_t style = 0;  // of this burst: picked at its first jump and again at each landing
        bool takeOff = false;     // the jump being made goes on from the run: no stop, no start forward
        // of the jump being made: 0 = it takes off at once. Else it was at leadFrom at leadFromMs and takes off leadMs later
        std::uint32_t leadMs = 0;
        std::uint32_t leadFromMs = 0;
        Point leadFrom{0.0f, 0.0f, 0.0f};
        bool leadTold = false;    // the landing this moment was that place
        bool announced = false;   // players got a jump with a lead, and it has not landed yet
        bool runsOn = false;      // the last landing kept "forward" on
        bool clientRuns = false;  // the last thing players were told lets the bot run on by itself
        Point toldAt{0.0f, 0.0f, 0.0f}; // that: from here, this way, since then
        float toldFacing = 0.0f;
        float toldSpeed = 0.0f;   // it may have dismounted since
        std::uint32_t toldMs = 0;
        // the bot's last path, sent or not
        std::uint32_t pathId = 0;
        std::uint32_t pathMs = 0; // when it was launched, by the clock (the server moves a new path on by a whole update)
        std::uint32_t pathEndMs = 0; // of a hidden one: when it is over, by the clock
        bool pathHidden = false;
        bool landed = false;
        std::uint32_t landMs = 0;
        std::uint32_t nextPlaceMs = 0;
        // a path held back after a landing: the route from there
        bool hold = false;
        std::uint32_t mapId = 0;
        std::vector<Point> route; // the landing spot first
        std::uint32_t holdLandAtMs = 0; // for the resume gap in TRAVELJUMP
    };

    // ---- what to do now ----------------------------------------------------

    enum class Do
    {
        Nothing,
        Resume,    // the held path goes out, from where the client has the bot
        ShowPath,  // the hidden path goes out
        SendPlace,
        SendStop
    };

    struct Facts
    {
        bool airborne = false;   // the landing comes first
        bool sendable = true;    // in the world and not being teleported
        bool holdGood = true;    // the bot still stands where it landed, and can move
        bool hiddenRun = false;  // the server moves it on a path players did not get
        bool atEnd = false;      // and that path is over by the clock
        bool arriving = false;   // the server has the bot at the end of the hidden path already, the clock not yet
        bool keepHidden = false; // style 2, everything it needs is on, and the burst goes on
    };

    // waitMs: how soon to ask again at the latest; 0 = no need to.
    inline Do Next(State const& s, Facts const& f, std::uint32_t nowMs, std::uint32_t holdMs, std::uint32_t& waitMs)
    {
        waitMs = 0;
        if (f.airborne)
            return Do::Nothing;
        if (!f.sendable)
        {
            if (s.clientRuns)
                waitMs = TravelJumpPolicy::kTurnPollMs;
            return Do::Nothing;
        }
        std::uint32_t const holdEnd = s.landed ? s.landMs + holdMs : nowMs;
        if (s.hold && f.holdGood)
        {
            if (Reached(nowMs, holdEnd))
                return Do::Resume;
            waitMs = Until(nowMs, holdEnd);
            if (!s.clientRuns)
                return Do::Nothing;
            if (Reached(nowMs, s.nextPlaceMs)) // a bend this soon after the landing
                return Do::SendPlace;
            waitMs = std::min(waitMs, Until(nowMs, s.nextPlaceMs));
            return Do::Nothing;
        }
        if (f.hiddenRun)
        {
            if (f.atEnd)
            {
                waitMs = TravelJumpPolicy::kTurnPollMs;
                return s.clientRuns ? Do::SendStop : Do::Nothing;
            }
            if (!f.keepHidden || !s.clientRuns)
            {
                if (Reached(nowMs, holdEnd))
                    return Do::ShowPath;
                waitMs = Until(nowMs, holdEnd);
                return Do::Nothing;
            }
            if (Reached(nowMs, s.nextPlaceMs))
                return Do::SendPlace;
            waitMs = Until(nowMs, s.nextPlaceMs);
            return Do::Nothing;
        }
        if (s.clientRuns && f.arriving) // on their screens it still runs there
        {
            waitMs = std::max(Until(nowMs, s.pathEndMs), 1u);
            return Do::Nothing;
        }
        return s.clientRuns ? Do::SendStop : Do::Nothing;
    }

    // ---- minute counters ----------------------------------------------------

    constexpr int kNames = 8;

    struct Stats
    {
        std::atomic<std::uint32_t> takeOffs{0};  // jumps out of the run
        std::atomic<std::uint32_t> announced{0}; // of those, sent with a lead
        std::atomic<std::uint32_t> placedAgain{0}; // of those, with the place sent a second time
        std::atomic<std::uint32_t> cancelled{0}; // and never landed: a teleport or a reset came first
        std::atomic<std::uint32_t> landings{0};  // landings of a burst
        std::atomic<std::uint32_t> runOn{0};     // that kept "forward" on
        std::atomic<std::uint32_t> held{0};      // paths held back
        std::atomic<std::uint32_t> heldAway{0};  // and never sent: the next jump came first, or the bot could not go on
        std::atomic<std::uint32_t> hidden{0};    // paths players did not get, counted where the core asks
        std::atomic<std::uint32_t> hiddenStops{0};
        std::atomic<std::uint32_t> spare{0};     // the straight path that comes with a kept route, never sent
        std::atomic<std::uint32_t> shown{0};     // hidden paths sent after all
        std::atomic<std::uint32_t> places{0};
        std::atomic<std::uint32_t> stops{0};
        std::atomic<std::uint32_t> movedBack{0}; // of those, where players had the bot and not further on
        std::atomic<std::uint32_t> soon{0};      // paths and stops sent within the hold time of a landing
        // by the name of what sent them: string literals of the core and the module
        std::atomic<char const*> name[kNames];
        std::atomic<std::uint32_t> named[kNames];

        Stats()
        {
            for (int i = 0; i < kNames; ++i)
            {
                name[i].store(nullptr, std::memory_order_relaxed);
                named[i].store(0, std::memory_order_relaxed);
            }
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

    // A name keeps its slot for good; one without a slot is in the total only ("other").
    inline void Soon(Stats& s, char const* origin)
    {
        Count(s.soon);
        if (!origin)
            return;
        for (int i = 0; i < kNames; ++i)
        {
            char const* have = s.name[i].load(std::memory_order_relaxed);
            if (!have && s.name[i].compare_exchange_strong(have, origin, std::memory_order_relaxed))
                have = origin;
            if (have == origin)
            {
                Count(s.named[i]);
                return;
            }
        }
    }

    // The minute line; takes (clears) every counter.
    inline std::string TakeLine(Stats& s, std::uint32_t style)
    {
        auto const take = [](std::atomic<std::uint32_t>& c) { return c.exchange(0, std::memory_order_relaxed); };
        char buf[512];
        std::uint32_t const takeOffs = take(s.takeOffs), announced = take(s.announced), placedAgain = take(s.placedAgain), cancelled = take(s.cancelled), landings = take(s.landings), runOn = take(s.runOn), held = take(s.held),
            heldAway = take(s.heldAway), hidden = take(s.hidden), hiddenStops = take(s.hiddenStops), spare = take(s.spare), shown = take(s.shown),
            places = take(s.places), stops = take(s.stops), movedBack = take(s.movedBack), soon = take(s.soon);
        std::snprintf(buf, sizeof(buf),
            "JUMPRUN style %u | take-offs %u (announced %u, placed again %u, cancelled %u), landings %u (run on %u) | paths held %u (never sent %u), hidden %u (stops %u, spare %u), "
            "shown again %u | places %u, stops %u (moved back %u) | paths soon after a landing %u",
            style, takeOffs, announced, placedAgain, cancelled, landings, runOn, held, heldAway, hidden, hiddenStops, spare, shown, places, stops, movedBack, soon);
        std::string line = buf;
        std::uint32_t rest = soon;
        std::string by;
        for (int i = 0; i < kNames; ++i)
        {
            std::uint32_t const n = take(s.named[i]);
            char const* name = s.name[i].load(std::memory_order_relaxed);
            if (!n || !name)
                continue;
            std::snprintf(buf, sizeof(buf), "%s%.80s %u", by.empty() ? "" : ", ", name, n);
            by += buf;
            rest -= std::min(rest, n);
        }
        if (rest)
            by += (by.empty() ? "other " : ", other ") + std::to_string(rest);
        return by.empty() ? line : line + " (" + by + ")";
    }
}
