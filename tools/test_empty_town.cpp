// Towns without a normal landing spot (runtime/EmptyTown.h): the unchanged normal list, the order of the ways in, the walk
// that must fit the trip, the pauses and the settings. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_empty_town.cpp
#include "runtime/EmptyTown.h"

#include <cstdio>

static int g_fail = 0;
#define CHECKR(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

namespace E = TortoiseBots::EmptyTown;
namespace F = TortoiseBots::FarPark;
namespace D = TortoiseBots::Director;

namespace {

constexpr uint32_t kTripMs = 300 * 1000; // LivingNearTripSec 300: 2100 yd on foot
constexpr float kHidden = 200, kSight = 60, kHeight = 60;

F::Node MakeNode(float x, float y, float z = 0, uint8_t extra = 0)
{
    F::Node n;
    n.x = x;
    n.y = y;
    n.z = z;
    n.zone = 1;
    n.usable = true;
    n.extra = extra;
    return n;
}

// Node 0 is the goal, where the player stands. Every other node has a walk to it of the length given.
struct Place
{
    std::vector<F::Node> nodes{MakeNode(0, 0)};
    void Add(F::Node const& n, float routeYd)
    {
        nodes.push_back(n);
        nodes[0].from.push_back({static_cast<uint32_t>(nodes.size() - 1), routeYd});
    }
    E::Town Look(E::Conf const& conf, float sightYd = kSight, uint32_t tripMs = kTripMs, bool extras = false,
        F::SpotRecord const* record = nullptr) const
    {
        return E::Look(nodes, {0}, {F::Viewer{0, 0, 0}}, 0, 0, 0, 0, kHidden, sightYd, kHeight, conf, tripMs, extras,
            record);
    }
};

bool Same(std::vector<F::Spot> const& a, std::vector<F::Spot> const& b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](F::Spot const& s, F::Spot const& t)
        { return s.node == t.node && s.goal == t.goal && s.routeYd == t.routeYd && s.viewerYd == t.viewerYd; });
}

bool ZoneOne(F::Node const& n) { return n.zone == 1; }

E::Via Ask(E::Town const& town, Place const& place, bool paused = false, bool air = false, int* airAsked = nullptr,
    F::Lander const& who = {})
{
    return E::ViaFor(town, place.nodes, ZoneOne, who, paused, [&]()
    {
        if (airAsked)
            ++*airAsked;
        return air;
    });
}

} // namespace

int main()
{
    E::Conf const conf = E::ReadConf(1, 80, 900, 1500, 45);

    // Settings.
    CHECKR(E::ConfText(conf) == "1 heightYd=80 yd=900 routeYd=1500 retrySec=45");
    CHECKR(E::ConfText(E::Conf()) == "0 heightYd=80 yd=900 routeYd=1500 retrySec=45");
    CHECKR(E::ConfText(E::ReadConf(0, -5, 10, 10, -1)) == "0 heightYd=0 yd=600 routeYd=1000 retrySec=0");
    CHECKR(E::ConfText(E::ReadConf(1, 9999, 9999, 9999, 9999)) == "1 heightYd=5000 yd=3000 routeYd=5000 retrySec=3600");
    CHECKR(E::HeightYd(60, conf) == 80 && E::HeightYd(120, conf) == 120);
    CHECKR(E::HeightYd(0, conf) == 0 && E::HeightYd(60, E::ReadConf(1, 0, 900, 1500, 45)) == 0);

    // The limits that became a parameter: the default is what was fixed before (600 yd out, a walk of 1000, a search of 900).
    {
        Place p;
        p.Add(MakeNode(600, 0), 1000);  // the last yard of both
        p.Add(MakeNode(601, 0), 700);   // too far out
        p.Add(MakeNode(300, 0), 1001);  // the walk is too long
        p.Add(MakeNode(200, 0), 250);
        p.Add(MakeNode(199, 0), 210);   // in view
        p.Add(MakeNode(0, 300, 61), 320); // too high
        std::vector<F::Viewer> const viewers{{0, 0, 0}};
        std::vector<F::Spot> const today = F::HiddenSpots(p.nodes, {0}, viewers, 0, 0, 0, kHidden, 0, kHeight);
        CHECKR(today.size() == 2 && today[0].node == 4 && today[1].node == 1);
        CHECKR(Same(today, F::HiddenSpots(p.nodes, {0}, viewers, 0, 0, 0, kHidden, 0, kHeight, false, {600, 1000, 900})));

        // A town with a normal spot is not touched: the same list, no other list, no gryphon asked.
        E::Town const town = p.Look(conf);
        int airAsked = 0;
        CHECKR(!town.empty && Same(today, town.normal) && town.wide.empty() && town.nearer.empty());
        CHECKR(Ask(town, p, false, true, &airAsked) == E::Via::Normal && airAsked == 0);
    }

    // Nothing there at all, and no goal: not a town for this.
    {
        Place const p;
        E::Town const town = p.Look(conf);
        CHECKR(town.empty && town.normal.empty() && town.wide.empty() && town.nearer.empty());
        CHECKR(Ask(town, p) == E::Via::None);
        CHECKR(!E::Look(p.nodes, {}, {}, 0, 0, 0, 0, kHidden, kSight, kHeight, conf, kTripMs, false,
            nullptr).empty);
    }

    // The Crossroads: a point 463 yd away and 62.5 yd up. 60 yd of height refuse it, 80 do not.
    {
        Place p;
        p.Add(MakeNode(463, 0, 62.5f), 613);
        E::Town const town = p.Look(conf);
        int airAsked = 0;
        CHECKR(town.empty && town.normal.empty() && town.wide.size() == 1 && town.wide[0].node == 1);
        CHECKR(Ask(town, p, false, true, &airAsked) == E::Via::Wide && airAsked == 0);
        CHECKR(p.Look(E::ReadConf(1, 62, 900, 1500, 45)).wide.empty());
        // Without a sight check the wide spots stay and there are no nearer ones.
        CHECKR(p.Look(conf, 0).wide.size() == 1 && p.Look(conf, 0).nearer.empty());
        // The zone is the wake's rule too.
        p.nodes[1].zone = 2;
        CHECKR(Ask(p.Look(conf), p) == E::Via::None);
    }

    // Farther out than usual, and a walk that has to fit the trip.
    {
        Place p;
        p.Add(MakeNode(850, 0), 1400);
        CHECKR(p.Look(conf).wide.size() == 1);
        CHECKR(p.Look(conf, kSight, 200 * 1000).wide.size() == 1); // 1400 yd
        CHECKR(p.Look(conf, kSight, 199 * 1000).wide.empty());
        CHECKR(p.Look(conf, kSight, 0).wide.size() == 1); // no trip limit: the near stay's 20 min
        CHECKR(p.Look(E::ReadConf(1, 80, 800, 1500, 45)).wide.empty());
        CHECKR(p.Look(E::ReadConf(1, 80, 900, 1300, 45)).wide.empty());
        F::SpotLimits const l = E::Limits(conf, 60 * 1000);
        CHECKR(l.spotYd == 900 && l.routeYd == 420 && l.searchYd == 1200);
    }

    // A nearer spot is only ever a "maybe": never in the wide list, not with the sight check off, not during a pause.
    {
        Place p;
        p.Add(MakeNode(100, 0), 120);
        p.Add(MakeNode(59, 0), 70); // under LivingNearSightYd
        E::Town const town = p.Look(conf);
        CHECKR(town.empty && town.wide.empty() && town.nearer.size() == 1 && town.nearer[0].node == 1);
        CHECKR(Ask(town, p) == E::Via::Nearer);
        CHECKR(Ask(town, p, true) == E::Via::None && Ask(town, p, true, true) == E::Via::Air);
        CHECKR(p.Look(conf, 0).nearer.empty() && p.Look(conf, kHidden).nearer.empty());
        // A spot between mobs far above the bot is none.
        p.nodes[1].mobLevelA = 60;
        F::Lander low;
        low.level = 10;
        low.dangerLevels = 5;
        CHECKR(Ask(town, p, false, false, nullptr, low) == E::Via::None);
        CHECKR(!E::TryNearer(town, p.nodes, ZoneOne, low, false)); // so its wake starts no pause
        low.horde = true;
        CHECKR(Ask(town, p, false, false, nullptr, low) == E::Via::Nearer);
        CHECKR(E::TryNearer(town, p.nodes, ZoneOne, low, false) && !E::TryNearer(town, p.nodes, ZoneOne, low, true));
        CHECKR(!E::TryNearer(town, p.nodes, [](F::Node const&) { return false; }, low, false));
        low.eliteReach = true; // LivingNearEliteReach: one elite is enough
        p.nodes[1].elites = {{20, 0, 20, false, true}};
        CHECKR(Ask(town, p, false, false, nullptr, low) == E::Via::None && !E::TryNearer(town, p.nodes, ZoneOne, low, false));
    }

    // Both: the wide one first.
    {
        Place p;
        p.Add(MakeNode(100, 0), 120);
        p.Add(MakeNode(700, 0), 800);
        CHECKR(Ask(p.Look(conf), p) == E::Via::Wide);
    }

    // A closed spot is none in an empty town: farther, nearer, gryphon, none, each when the one before it is closed.
    {
        Place p;
        p.Add(MakeNode(100, 0), 120);
        p.Add(MakeNode(700, 0), 800);
        F::SpotRecord record;
        auto const close = [&record](uint32_t node)
        {
            for (uint32_t i = 0; i < F::SpotRecord::kCloseAt; ++i)
                record.Note(node, F::SpotRecord::End::Died, 0, 1000);
        };
        auto const look = [&](bool extras = false) { return p.Look(conf, kSight, kTripMs, extras, &record); };
        CHECKR(Same(look().wide, p.Look(conf).wide) && Same(look().nearer, p.Look(conf).nearer)); // no record of them yet
        close(2);
        CHECKR(Ask(look(), p) == E::Via::Nearer && Ask(p.Look(conf), p) == E::Via::Wide); // without a record as before
        CHECKR(look().wide.empty() && look().nearer.size() == 1 && look().nearer[0].node == 1);
        CHECKR(Ask(look(), p, true, true) == E::Via::Air); // the nearer ones pause
        close(1);
        E::Town const shut = look();
        CHECKR(shut.empty && shut.wide.empty() && shut.nearer.empty());
        CHECKR(Ask(shut, p, false, true) == E::Via::Air && Ask(shut, p) == E::Via::None);
        CHECKR(!E::TryNearer(shut, p.nodes, ZoneOne, {}, false) && !E::TryWideExtra(shut, p.nodes, ZoneOne, {}, false));
        record.Reopen(1000 + F::SpotRecord::kCloseMs);
        CHECKR(Ask(look(), p) == E::Via::Wide);
        // An extra point is closed like any other.
        p.Add(MakeNode(710, 0, 0, 1), 810);
        close(2);
        CHECKR(Ask(look(true), p) == E::Via::Wide);
        close(3);
        CHECKR(Ask(look(true), p) == E::Via::Nearer);
        // A town with a normal spot keeps it when it is closed, as its last resort.
        p.Add(MakeNode(300, 0), 320);
        close(4);
        E::Town const normal = look();
        CHECKR(!normal.empty && normal.normal.size() == 1 && Ask(normal, p) == E::Via::Normal);
        F::Spot const* const last = F::PickSpot(normal.normal, p.nodes, ZoneOne, 0, {}, &record);
        CHECKR(last && last->node == 4);
    }

    // LivingNearEliteReach closes the only normal spot: planned all the same, not in the pause of a wake that found no other
    // way in, and again after it. Any other reason: never.
    {
        std::vector<F::Node> nodes{MakeNode(0, 0), MakeNode(400, 0), MakeNode(500, 0), MakeNode(410, 0, 0, 1)};
        nodes[1].elites = {{50, 0, 20, true, false}};
        std::vector<F::Spot> const spots{{1, 0, 420, 400}, {3, 0, 430, 410}};
        F::Lander who{39, false, 4, true, 12};
        E::Pauses pauses;
        auto const planned = [&](uint32_t nowMs)
        {
            return F::OnlyEliteShuts(spots, nodes, ZoneOne, who, 300) && !pauses.Paused(7, who.horde, 0, 0, 0, nowMs, 45000);
        };
        CHECKR(!F::PickSpot(spots, nodes, ZoneOne, 0, who) && planned(1000));
        pauses.Fail(7, false, 0, 0, 0, 1000);
        CHECKR(!planned(1000) && !planned(45999) && planned(46000));
        CHECKR(F::OnlyEliteShuts(spots, nodes, ZoneOne, who, 400) && !F::OnlyEliteShuts(spots, nodes, ZoneOne, who, 401));
        CHECKR(!F::OnlyEliteShuts(spots, nodes, [](F::Node const&) { return false; }, who, 300));
        who.level = 59; // strong enough: a normal spot
        CHECKR(!planned(46000) && F::PickSpot(spots, nodes, ZoneOne, 0, who));
        who.level = 39;
        who.horde = true; // he leaves the Horde alone
        CHECKR(!planned(46000));
        who.horde = false;
        who.eliteReach = false;
        CHECKR(!planned(46000));
        who.eliteReach = true;
        nodes[1].mobLevelA = 60; // the danger rule of before closes it too
        CHECKR(!planned(46000));
        nodes[1].mobLevelA = 0;
        std::vector<F::Spot> more = spots;
        more.push_back({2, 0, 520, 500}); // one he does not reach
        CHECKR(!F::OnlyEliteShuts(more, nodes, ZoneOne, who, 300));
    }

    // The points of LivingSpotExtra count for the nearer spots, and only with that switch on.
    {
        Place p;
        p.Add(MakeNode(100, 0, 0, 1), 120);
        CHECKR(p.Look(conf).nearer.empty());
        E::Town const town = p.Look(conf, kSight, kTripMs, true);
        CHECKR(town.empty && town.wide.empty() && town.nearer.size() == 1 && Ask(town, p) == E::Via::Nearer);
    }

    // An extra point that is wide counts too, but only while nothing is paused: a wake that cannot take it would come back.
    {
        Place p;
        p.Add(MakeNode(700, 0, 0, 1), 800);
        E::Town const town = p.Look(conf, 0, kTripMs, true); // no sight check: no nearer list that holds it as well
        CHECKR(town.empty && town.wide.size() == 1 && town.nearer.empty());
        CHECKR(Ask(town, p) == E::Via::Wide && Ask(town, p, true) == E::Via::None);
        CHECKR(E::TryWideExtra(town, p.nodes, ZoneOne, {}, false) && !E::TryWideExtra(town, p.nodes, ZoneOne, {}, true));
        CHECKR(p.Look(conf, 0).wide.empty());
        p.Add(MakeNode(710, 0), 810); // a travel node there does not pause
        CHECKR(Ask(p.Look(conf, 0, kTripMs, true), p, true) == E::Via::Wide);
    }

    // The wake asks its own search first. It says "normal" exactly when Look does.
    {
        struct { float x, z; uint8_t extra; bool normal; } const cases[] = {
            {300, 0, 0, true}, {200, 0, 0, true}, {300, 0, 1, false}, {199, 0, 0, false}, {300, 61, 0, false}, {700, 0, 0, false}};
        for (auto const& c : cases)
            for (float const sightYd : {0.0f, kSight})
                for (bool const extras : {false, true})
                {
                    Place p;
                    p.Add(MakeNode(100, 0), 120); // in view, but the wake's search holds it
                    p.Add(MakeNode(c.x, 0, c.z, c.extra), 350);
                    std::vector<F::Spot> const spots = F::HiddenSpots(p.nodes, {0}, {F::Viewer{0, 0, 0}}, 0, 0, 0,
                        sightYd > 0 ? sightYd : kHidden, 0, kHeight, extras);
                    CHECKR(E::HasNormal(spots, p.nodes, kHidden) == c.normal);
                    CHECKR(p.Look(conf, sightYd, kTripMs, extras).empty == !c.normal);
                }
    }

    // One answer per side and level, however many bots are parked, and one gryphon a pass.
    {
        E::Answers answers;
        int asked = 0;
        auto const none = [&]() { ++asked; return E::Via::None; };
        for (int bot = 0; bot < 500; ++bot)
            CHECKR(answers.For(false, 10 + bot % 5, none) == E::Via::None);
        CHECKR(asked == 5);
        CHECKR(answers.For(true, 10, [&]() { ++asked; return E::Via::Wide; }) == E::Via::Wide && asked == 6);
        CHECKR(answers.For(true, 10, none) == E::Via::Wide && asked == 6);
        auto const air = [&]() { ++asked; return E::Via::Air; };
        CHECKR(answers.For(false, 20, air) == E::Via::Air && answers.For(false, 20, air) == E::Via::None);
        CHECKR(answers.For(false, 21, air) == E::Via::None && answers.For(true, 20, air) == E::Via::None && asked == 9);
        CHECKR(answers.For(true, 10, none) == E::Via::Wide);
    }

    // Air only: asked once, after everything else.
    {
        Place const p;
        int airAsked = 0;
        CHECKR(Ask(p.Look(conf), p, false, true, &airAsked) == E::Via::Air && airAsked == 1);
        CHECKR(Ask(p.Look(conf), p, false, false, &airAsked) == E::Via::None && airAsked == 2);
    }

    // The planner's count: 0 is a "no spot", -2 is one that was counted already. Neither ends the search for this player.
    {
        D::NearPlayer player;
        player.shortBy = 1;
        std::vector<F::Donor> donors(3);
        for (uint32_t i = 0; i < 3; ++i)
            donors[i].guid = i + 1;
        auto const fits = [](TortoiseBots::Director::NearPlayer const&, uint32_t, bool) { return true; };
        F::WakePlan const plan = F::PlanWakes({player}, donors, fits,
            [](size_t, F::Donor const& d) { return d.guid == 1 ? 0 : d.guid == 2 ? -2 : 1; }, 5);
        CHECKR(plan.noSpot == 1 && plan.noGoal == 0 && plan.moves.size() == 1 && plan.moves[0].guid == 3);
    }

    // LivingNearGuardYd: the wide and the nearer list leave out what is closed to the side; without marks the side changes nothing.
    {
        Place p;
        p.Add(MakeNode(100, 0), 120);
        auto const look = [&](F::Side side)
        {
            return E::Look(p.nodes, {0}, {F::Viewer{0, 0, 0}}, 0, 0, 0, 0, kHidden, kSight, kHeight, conf, kTripMs, false, nullptr,
                side);
        };
        E::Via const open = Ask(p.Look(conf), p);
        CHECKR(open == E::Via::Nearer && Ask(look(F::Side::Horde), p) == open && Ask(look(F::Side::Alliance), p) == open);
        p.nodes[1].closedH = true;
        CHECKR(Ask(look(F::Side::Horde), p) == E::Via::None && Ask(look(F::Side::Alliance), p) == open);
    }

    // A pause ends on time although wakes keep failing (a gryphon was planned and did not fly): what the wake does each 10 s.
    {
        Place p;
        p.Add(MakeNode(100, 0), 120);
        E::Town const town = p.Look(conf);
        E::Pauses pauses;
        int looked = 0;
        for (uint32_t ms = 1000; ms <= 91000; ms += 10000)
            if (E::TryNearer(town, p.nodes, ZoneOne, {}, pauses.Paused(7, false, 0, 0, 0, ms, 45000)))
            {
                ++looked;
                pauses.Fail(7, false, 0, 0, 0, ms);
            }
        CHECKR(looked == 2); // at 1 s and 51 s
        // A town with a normal spot never asks.
        p.Add(MakeNode(300, 0), 320);
        CHECKR(!E::TryNearer(p.Look(conf), p.nodes, ZoneOne, {}, false));
    }

    // Pauses: per player and side, until the time is up or the player has moved.
    {
        E::Pauses pauses;
        CHECKR(!pauses.Paused(7, false, 1, 0, 0, 1000, 45000));
        pauses.Fail(7, false, 1, 0, 0, 1000);
        CHECKR(pauses.Paused(7, false, 1, 0, 0, 45999, 45000) && !pauses.Paused(7, false, 1, 0, 0, 46000, 45000));
        CHECKR(!pauses.Paused(7, true, 1, 0, 0, 2000, 45000) && !pauses.Paused(8, false, 1, 0, 0, 2000, 45000));
        CHECKR(pauses.Paused(7, false, 1, 100, 0, 2000, 45000) && !pauses.Paused(7, false, 1, 101, 0, 2000, 45000));
        CHECKR(!pauses.Paused(7, false, 0, 0, 0, 2000, 45000) && !pauses.Paused(7, false, 1, 0, 0, 2000, 0));
        pauses.Fail(8, true, 1, 0, 0, 2000 + E::Pauses::kForgetMs); // drops the old one
        CHECKR(pauses.Size() == 1);
        // The clock wraps after 49 days.
        pauses.Fail(9, false, 1, 0, 0, 0xFFFFFF00u);
        CHECKR(pauses.Paused(9, false, 1, 0, 0, 0x100u, 45000));
    }

    std::printf(g_fail ? "test_empty_town: FAILED %d\n" : "test_empty_town: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
