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
    constexpr float kStandYd = 5.0f;          // a bot this near a saved point may have come from it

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
        kPart,     // it led part of the way, saved points are walked blind after that
        kBlind,    // saved points from the first step
        kRoad,     // a road of the road planner, and the map up to it
        kOffRoad,  // that road, and after it the planner's walk to the goal: fresh from the map, not saved
        kWater,    // the bot swims: the map is not asked
        kHazard,   // the way was bent around a hazard: the map is not asked
        kOnePoint, // a single point ahead, a move of its own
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
        std::size_t roadAt = static_cast<std::size_t>(-1); // the first saved point that is a road point, past the end = none
    };

    // Is point i of the walk a road point? kept(k): saved point k is one.
    template <class Kept>
    inline bool OnRoad(Course const& course, std::size_t i, Kept const& kept)
    {
        if (i == 0 && !course.mapPoints) // always the bot's own place, whatever was stored there
            return course.onRoad;
        std::ptrdiff_t const k = static_cast<std::ptrdiff_t>(i) - course.shift;
        return k >= 0 && kept(static_cast<std::size_t>(k));
    }

    // Is the step from point i to i + 1 walked without the map?
    template <class Kept>
    inline bool BlindStep(Course const& course, std::size_t i, Kept const& kept)
    {
        if (i + 1 < course.mapPoints)
            return false;
        std::size_t const to = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(i) - course.shift + 1);
        if (course.onRoad && to <= course.roadAt)
            return false; // yards beside the road's first point: this step still joins the road
        return !(OnRoad(course, i, kept) && kept(to));
    }

    struct Look
    {
        Kind kind = kLed;
        std::size_t first = 0, last = 0;           // the blind stretch: from point `first` to point `last`
        float climb = 0.0f;                        // the highest rise in one piece, steep all the way and blind
        std::size_t climbFrom = 0, climbTo = 0;
    };

    template <class P, class Q>
    inline bool Steep(P const& a, Q const& b) // up, over 50 degrees
    {
        return b.z > a.z && b.z - a.z > kSteep * std::hypot(b.x - a.x, b.y - a.y);
    }

    // points: anything with x, y, z by index; the first is the bot's place. What comes after a road is not looked at: the road
    // planner's own walk to the goal.
    template <class At, class Kept>
    inline Look LookAt(Course const& course, std::size_t count, At const& at, Kept const& kept)
    {
        Look look;
        bool blind = false, road = false;
        // The map led to a point behind the road's first one: what comes after is behind it too.
        bool const past = course.mapPoints && static_cast<std::ptrdiff_t>(course.mapPoints) - 1 - course.shift >= 0 &&
            static_cast<std::size_t>(static_cast<std::ptrdiff_t>(course.mapPoints) - 1 - course.shift) >= course.roadAt;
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
            if (road || past || OnRoad(course, i, kept))
            {
                if (!blind)
                    look.kind = kOffRoad;
                break;
            }
            if (!blind)
                look.first = i;
            blind = true;
            look.last = i + 1;
            auto const& a = at(i);
            auto const& b = at(i + 1);
            if (!Steep(a, b))
            {
                rise = 0.0f;
                continue;
            }
            if (rise <= 0.0f)
                riseFrom = i;
            rise += b.z - a.z;
            if (rise > look.climb)
            {
                look.climb = rise;
                look.climbFrom = riseFrom;
                look.climbTo = i + 1;
            }
        }
        if (blind)
            look.kind = course.mapPoints ? kPart : kBlind;
        else if (look.kind != kOffRoad)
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
        float savedRise = 0.0f;    // how far the saved points themselves rise there: about 0 = the bot only stood below them
        bool standFirst = false;   // points begins with the bot's place: the climb is its first step
        std::vector<Point> points; // saved points of the stretch, at most kMaxPoints (and the bot's place), with the climb inside
        std::size_t climbFrom = 0, climbTo = 0; // in points
        bool hasGoal = false;      // the bot was on a trip; the walk itself can still be for something else
        std::uint32_t goalMap = 0;
        Point goal;
        std::string goalKind;      // "vendor", "questgiver", ...; may be empty
        std::int32_t goalEntry = 0; // creature, below 0 an object, explore: area, fishing: zone; 0 = none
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
        // Forgets the place kept without naming it.
        void Drop()
        {
            std::lock_guard<std::mutex> const hold(m_lock);
            m_place = Place();
            m_cm.store(0, std::memory_order_relaxed);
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

    inline bool Within(Point const& a, Point const& b, float yd)
    {
        float const dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
        return dx * dx + dy * dy + dz * dz <= yd * yd;
    }

    // Which steps of a walk's saved points (i to i + 1) lie on a saved link, in its direction: calls hit(i, the link's point there) for each.
    // TravelNodeRoute::buildPath leaves out a link's last point, so its last step ends where the next link begins, however far
    // off: onward(point) says whether a link that leaves this one's end begins there. standFirst: walk[0] is the bot's place,
    // which only has to be close to the point it came from.
    template <class At, class Onward, class Hit>
    inline void StepsOnLink(std::vector<Point> const& walk, bool standFirst, std::size_t linkCount, At const& at, Onward const& onward, Hit const& hit)
    {
        for (std::size_t i = 0; i + 1 < walk.size(); ++i)
            for (std::size_t k = 0; k + 1 < linkCount; ++k)
                if (Within(walk[i], at(k), standFirst && i == 0 ? kStandYd : kSamePointYd) &&
                    (Within(walk[i + 1], at(k + 1), kSamePointYd) || (k + 2 == linkCount && onward(walk[i + 1]))))
                {
                    hit(i, at(k));
                    break;
                }
    }

    // Is step i, found on a link at its point `from`, part of the climb? The link's own step has to be steep, not only the bot's
    // way from beside it, and a bot that stands inches under a point has not climbed to it.
    inline bool OnClimb(Place const& place, std::size_t i, Point const& from)
    {
        if (i < place.climbFrom || i >= place.climbTo || !Steep(from, place.points[i + 1]))
            return false;
        return i > 0 || !place.standFirst || place.points[1].z - place.points[0].z > kClimbYd;
    }

    // Which point of a link the walk begins it with, after `skip` points were left out (one each if its node is a portal or a
    // transport stop). Of a link in the middle of the route the last point is gone before that, and one always stays.
    inline bool BeginsAt(Point const& point, std::size_t linkCount, std::size_t skip, Point const* few)
    {
        for (std::size_t left = 1; left <= 2; ++left) // the last link of the route keeps its last point
            if (linkCount > left - 1 && Within(point, few[std::min(skip, linkCount > left ? linkCount - left : 0)], kSamePointYd))
                return true;
        return false;
    }

    inline std::string TakeGroup(Stats& stats)
    {
        static char const* const names[kKinds] = { "led by the map to the end", "part of the way, then blind", "blind from the start",
            "road", "off a road", "water", "around a hazard", "one point", "refused by the core" };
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
        char buf[384];
        std::snprintf(buf, sizeof(buf), ": map %u%s from %.1f %.1f %.1f to %.1f %.1f %.1f, %s, climb %.1f yd (saved points rise %.1f there) at %.1f %.1f %.1f, player %u, ",
            place.map, place.dungeon ? " (dungeon)" : "", place.stand.x, place.stand.y, place.stand.z, place.end.x, place.end.y, place.end.z,
            place.kind == kPart ? "blind after a part" : "blind from the start", place.climb, place.savedRise,
            place.climbAt.x, place.climbAt.y, place.climbAt.z, place.player ? 1u : 0u);
        std::string const line = "worst walk on saved points: " + place.bot + buf + links;
        if (!place.hasGoal)
            return line + ", goal none";
        std::snprintf(buf, sizeof(buf), ", goal %u %.1f %.1f %.1f", place.goalMap, place.goal.x, place.goal.y, place.goal.z);
        return line + buf + (place.goalKind.empty() ? "" : " " + place.goalKind) +
            (place.goalEntry ? " " + std::to_string(place.goalEntry) : "");
    }
}
}
