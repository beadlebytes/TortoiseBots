#pragma once

// How often bots walk saved points the live walking map did not lead them along ("blind"), and where that takes them up a
// slope no player can climb. Counting only: nothing here changes a walk. AiPlayerbot.BlindWalkLineSec.
//
// DispatchMovement asks the walking map for a way to the end of the leg and falls back to a nearer point, or to the saved
// points as they are (ReplayStoredLeg). Every walk it starts is counted once, by how far the map led it. A walk whose
// points came from an earlier path search and not from saved links counts the same way; its place line then has "links -".
// The counters are atomics; the worst place sits behind a small lock taken only by a walk that beats the one kept.
// Pure header (std only), tested in tools/test_blind_walk_policy.cpp.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace ai
{
namespace BlindWalk
{
    constexpr float kSteep = 1.19175f;        // height per yard on the flat of a 50 degree slope, the walking map's limit
    constexpr float kClimbYd = 1.2f;          // a steep rise over this counts
    constexpr std::uint32_t kPlaceMs = 60000; // at most one place line in this time
    constexpr std::size_t kMaxPoints = 64;    // saved points kept of the worst walk
    constexpr float kSamePointYd = 0.1f;      // a point of a walk is this saved point
    constexpr float kJointYd = 5.0f;          // a walk leaves out a link's last point: the next link's first is this near it

    // Seconds between two count lines, 0 = nothing is counted.
    inline std::atomic<std::uint32_t>& LineSec()
    {
        static std::atomic<std::uint32_t> sec{0}; // T4: locked (atomic)
        return sec;
    }
    inline std::uint32_t ClampLineSec(std::uint32_t sec)
    {
        return sec ? std::min<std::uint32_t>(std::max<std::uint32_t>(sec, 30), 3600) : 0;
    }

    // The first three are the question; the others are left out of it and only make the sum complete.
    enum Kind : std::uint32_t
    {
        kLed = 0,  // the walking map led to the end of the leg
        kPart,     // it led part of the way (or a road did), saved points are walked blind after that
        kBlind,    // saved points from the first step
        kRoad,     // a road of the road planner, and the map up to it
        kWater,    // the bot swims: the map is not asked
        kHazard,   // the way was bent around a hazard: the map is not asked
        kOnePoint, // a single point ahead, a move of its own
        kBoat,     // on a transport
        kRefused,  // the core refused the points and walks its own way to the end
        kKinds
    };

    struct Pair // all, and those with a player close by
    {
        std::atomic<std::uint32_t> all{0}, seen{0};
        void Add(bool player)
        {
            all.fetch_add(1, std::memory_order_relaxed);
            if (player)
                seen.fetch_add(1, std::memory_order_relaxed);
        }
    };

    struct Stats
    {
        Pair sent;                          // raised at the launch, apart from the kinds: their sum must equal it
        std::array<Pair, kKinds> kinds;
        Pair climbs;                        // of part and blind: a blind rise over kClimbYd steeper than kSteep
        std::atomic<std::uint32_t> highestCm{0};
    };

    enum Where : std::uint32_t { kWorld = 0, kDungeon, kWheres };
    inline Stats& Counters(Where where)
    {
        static Stats stats[kWheres]; // T4: locked (atomics)
        return stats[where];
    }

    inline void Raise(std::atomic<std::uint32_t>& slot, std::uint32_t value)
    {
        std::uint32_t old = slot.load(std::memory_order_relaxed);
        while (value > old && !slot.compare_exchange_weak(old, value, std::memory_order_relaxed)) {}
    }

    // How a walk's final points came about. Point i of it is saved point i - shift, except the ones the map gave.
    struct Course
    {
        bool asked = false;           // the walking map was asked, or the bot stood on the road
        bool onRoad = false;          // the bot stood on the road: walked as stored
        std::size_t mapPoints = 0;    // so many first points are the map's answer
        std::ptrdiff_t shift = 0;
    };

    // Is the step from point i to i + 1 walked without the map? kept(k): saved point k is a road point.
    template <class Kept>
    inline bool BlindStep(Course const& course, std::size_t i, Kept const& kept)
    {
        if (i + 1 < course.mapPoints)
            return false;
        std::ptrdiff_t const from = static_cast<std::ptrdiff_t>(i) - course.shift;
        // The first point is always the bot's own place, whatever was stored there.
        bool const fromKept = i == 0 && !course.mapPoints ? course.onRoad : from >= 0 && kept(static_cast<std::size_t>(from));
        return !(fromKept && kept(static_cast<std::size_t>(from + 1)));
    }

    struct Look
    {
        Kind kind = kLed;
        std::size_t first = 0, last = 0;           // the blind stretch: from point `first` to point `last`
        float climb = 0.0f;                        // the highest rise in one piece, steep all the way and blind
        std::size_t climbFrom = 0, climbTo = 0;
    };

    // points: anything with x, y, z by index; the first is the bot's place.
    template <class At, class Kept>
    inline Look LookAt(Course const& course, std::size_t count, At const& at, Kept const& kept)
    {
        Look look;
        bool blind = false, road = false;
        float rise = 0.0f;
        std::size_t riseFrom = 0;
        for (std::size_t i = 0; i + 1 < count; ++i)
        {
            if (!BlindStep(course, i, kept))
            {
                road = road || i + 1 >= course.mapPoints;
                rise = 0.0f;
                continue;
            }
            if (!blind)
                look.first = i;
            blind = true;
            look.last = i + 1;
            auto const& a = at(i);
            auto const& b = at(i + 1);
            float const up = b.z - a.z;
            if (up <= 0.0f || up <= kSteep * std::hypot(b.x - a.x, b.y - a.y))
            {
                rise = 0.0f;
                continue;
            }
            if (rise <= 0.0f)
                riseFrom = i;
            rise += up;
            if (rise > look.climb)
            {
                look.climb = rise;
                look.climbFrom = riseFrom;
                look.climbTo = i + 1;
            }
        }
        if (blind)
            look.kind = course.mapPoints || look.first > 0 ? kPart : kBlind;
        else
            look.kind = road ? kRoad : kLed;
        return look;
    }

    struct Point { float x = 0.0f, y = 0.0f, z = 0.0f; };

    // The worst walk since the last place line.
    struct Place
    {
        std::string bot;
        std::uint32_t map = 0;
        Kind kind = kBlind;
        bool player = false, dungeon = false;
        Point stand, end, climbAt; // the bot, the end of the blind stretch, the foot of the climb
        float climb = 0.0f;
        std::vector<Point> points; // saved points of the stretch, at most kMaxPoints, with the climb inside
        std::size_t climbFrom = 0, climbTo = 0; // in points
    };

    // Which part of a stretch of `count` saved points to keep: all, or kMaxPoints of it from the climb on.
    inline std::pair<std::size_t, std::size_t> Window(std::size_t count, std::size_t climbFrom, std::size_t climbTo)
    {
        std::size_t const from = climbTo < kMaxPoints ? 0 : climbFrom;
        return { from, std::min(count, from + kMaxPoints) };
    }

    inline std::uint64_t PlaceKey(std::uint32_t map, Point const& at)
    {
        auto const cell = [](float v) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(v / 10.0f)) & 0xFFFF); };
        return ((std::uint64_t(map & 0xFFFF) + 1) << 48) | (cell(at.x) << 32) | (cell(at.y) << 16) | cell(at.z);
    }

    // The worst walk of the minute. Places of the last lines are passed over, so one busy place does not fill the log.
    class Worst
    {
    public:
        // Cheap: most walks have no climb and stop at the first test.
        bool Wants(float climb, std::uint32_t map, Point const& climbAt) const
        {
            if (climb <= kClimbYd || Cm(climb) <= m_cm.load(std::memory_order_relaxed))
                return false;
            std::uint64_t const key = PlaceKey(map, climbAt);
            for (auto const& named : m_named)
                if (named.load(std::memory_order_relaxed) == key)
                    return false;
            return true;
        }
        void Offer(Place&& place)
        {
            std::lock_guard<std::mutex> const hold(m_lock);
            if (Cm(place.climb) <= m_cm.load(std::memory_order_relaxed))
                return;
            m_cm.store(Cm(place.climb), std::memory_order_relaxed);
            m_place = std::move(place);
        }
        // World thread. False: no climb since the last call.
        bool Take(Place& out)
        {
            std::lock_guard<std::mutex> const hold(m_lock);
            if (!m_cm.load(std::memory_order_relaxed))
                return false;
            out = std::move(m_place);
            m_place = Place();
            m_named[m_next].store(PlaceKey(out.map, out.climbAt), std::memory_order_relaxed);
            m_next = (m_next + 1) % m_named.size();
            m_cm.store(0, std::memory_order_relaxed);
            return true;
        }
        static std::uint32_t Cm(float yd) { return static_cast<std::uint32_t>(yd * 100.0f); }

    private:
        std::atomic<std::uint32_t> m_cm{0};
        std::array<std::atomic<std::uint64_t>, 16> m_named{};
        std::size_t m_next = 0; // under m_lock
        std::mutex m_lock;
        Place m_place; // under m_lock
    };
    inline Worst& WorstWalk()
    {
        static Worst worst; // T4: locked (its own lock and atomics)
        return worst;
    }

    inline void Count(Stats& stats, Look const& look, bool player)
    {
        stats.kinds[look.kind].Add(player);
        if (look.kind != kPart && look.kind != kBlind)
            return;
        if (look.climb > kClimbYd)
        {
            stats.climbs.Add(player);
            Raise(stats.highestCm, Worst::Cm(look.climb));
        }
    }

    // Which steps of a walk's saved points (i to i + 1) lie on a saved link, in its direction: calls hit(i) for each.
    template <class At, class Hit>
    inline void StepsOnLink(std::vector<Point> const& walk, std::size_t linkCount, At const& at, Hit const& hit)
    {
        auto const within = [](Point const& a, Point const& b, float yd)
        {
            float const dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
            return dx * dx + dy * dy + dz * dz <= yd * yd;
        };
        for (std::size_t i = 0; i + 1 < walk.size(); ++i)
            for (std::size_t k = 0; k + 1 < linkCount; ++k)
                if (within(walk[i], at(k), kSamePointYd) &&
                    within(walk[i + 1], at(k + 1), k + 2 == linkCount ? kJointYd : kSamePointYd))
                {
                    hit(i);
                    break;
                }
    }

    inline std::string TakeGroup(Stats& stats)
    {
        static char const* const names[kKinds] = { "led by the map to the end", "part of the way, then blind", "blind from the start",
            "road", "water", "around a hazard", "one point", "on a boat", "refused by the core" };
        char buf[96];
        auto const take = [&buf](char const* name, Pair& pair)
        {
            std::uint32_t const all = pair.all.exchange(0, std::memory_order_relaxed);
            std::snprintf(buf, sizeof(buf), "%s %u (%u)", name, all, pair.seen.exchange(0, std::memory_order_relaxed));
            return std::string(buf);
        };
        std::string line = take("sent", stats.sent) + ": ";
        for (std::size_t i = 0; i < kKinds; ++i)
            line += (i == 0 ? "" : i == kRoad ? "; left out: " : ", ") + take(names[i], stats.kinds[i]);
        line += "; blind and steep " + take("climbs", stats.climbs);
        std::snprintf(buf, sizeof(buf), ", highest %.1f yd", stats.highestCm.exchange(0, std::memory_order_relaxed) / 100.0);
        return line + buf;
    }

    inline std::string TakeLine(std::uint32_t seconds)
    {
        std::string const world = TakeGroup(Counters(kWorld));
        return "walks on saved points (" + std::to_string(seconds) + " s, in brackets with a player close by): " + world +
            " | dungeons: " + TakeGroup(Counters(kDungeon));
    }

    inline std::string PlaceLine(Place const& place, std::string const& links)
    {
        char buf[320];
        std::snprintf(buf, sizeof(buf), ": map %u%s from %.1f %.1f %.1f to %.1f %.1f %.1f, %s, climb %.1f yd at %.1f %.1f %.1f, player %u, ",
            place.map, place.dungeon ? " (dungeon)" : "", place.stand.x, place.stand.y, place.stand.z, place.end.x, place.end.y, place.end.z,
            place.kind == kPart ? "blind after a part" : "blind from the start", place.climb, place.climbAt.x, place.climbAt.y,
            place.climbAt.z, place.player ? 1u : 0u);
        return "worst walk on saved points: " + place.bot + buf + links;
    }
}
}
