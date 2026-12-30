// Arrival spots (runtime/ArrivalSpots.h): settings, gaps, places, point rules and the even pick. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_arrival_spots.cpp
#include "runtime/ArrivalSpots.h"
#include "runtime/EmptyTown.h"

#include <cstdio>
#include <map>
#include <set>

static int g_fail = 0;
#define CHECKR(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

namespace S = TortoiseBots::ArrivalSpots;
namespace F = TortoiseBots::FarPark;

static F::Node MakeNode(float x, float y, S::Kind kind = S::Kind::None)
{
    F::Node n;
    n.x = x;
    n.y = y;
    n.zone = 1;
    n.usable = true;
    n.extra = static_cast<uint8_t>(kind);
    return n;
}

int main()
{
    // Settings: the kinds list, limits the wrong way round, the switch line.
    CHECKR(S::ReadKinds("") == S::kAllKinds && S::ReadKinds(" ,; ") == S::kAllKinds && S::ReadKinds("ALL") == S::kAllKinds);
    CHECKR(S::ReadKinds("Trainer, ring") == (S::KindBit(S::Kind::Trainer) | S::KindBit(S::Kind::Ring)));
    CHECKR(S::ReadKinds("trainer bakery") == S::KindBit(S::Kind::Trainer));
    CHECKR(S::ReadKinds("bakery") == 0 && S::ReadKinds("node") == 0);
    S::Conf const conf = S::ReadConf(1, "", 250, 400, 100, 12, 60, 150, 500, 3500);
    CHECKR(S::ConfText(conf) == "1 kinds=all extraYd=250 pickYd=400 serviceYd=100 ring=12@60-150 gapMs=500-3500");
    S::Conf const wrong = S::ReadConf(0, "bakery", 250, 400, 100, 0, 200, 150, 5000, 3500);
    CHECKR(!wrong.on && wrong.ringMinYd == 150.0f && wrong.gapMinMs == 3500);
    CHECKR(wrong.Allows(S::Kind::None) && !wrong.Allows(S::Kind::Ring));
    CHECKR(S::ConfText(wrong) ==
        "0 kinds=none (no known kind in the list) extraYd=250 pickYd=400 serviceYd=100 ring=0@150-150 gapMs=3500-3500");
    CHECKR(S::ConfText(S::ReadConf(1, "ring;mailbox", 250, 400, 100, 12, 60, 150, 0, 0)).find("kinds=mailbox,ring ") !=
        std::string::npos);
    for (size_t i = 1; i < S::kKindNames.size(); ++i)
        CHECKR(S::KindOf(S::kKindNames[i]) == static_cast<S::Kind>(i));

    // Gaps: both ends are reached, half as long under half the minimum, 0 is no gap.
    CHECKR(S::GapMs(conf, 0, false) == 500 && S::GapMs(conf, 3000, false) == 3500 && S::GapMs(conf, 3001, false) == 500);
    CHECKR(S::GapMs(conf, 3000, true) == 1750 && S::GapMs(wrong, 77, false) == 3500);
    CHECKR(S::GapMs(S::ReadConf(1, "", 250, 400, 100, 12, 60, 150, 0, 0), 77, false) == 0);

    // Wakes worth planning for 10 s: 2 s a landing on average, 1 s under half; no limit without a gap or at 0.
    {
        S::Conf const on = S::ReadConf(1, "", 250, 400, 100, 12, 60, 150, 500, 3500);
        CHECKR(S::LandingsIn(on, 10000, false) == 6 && S::LandingsIn(on, 10000, true) == 11);
        CHECKR(S::LandingsIn(S::ReadConf(1, "", 250, 400, 100, 12, 60, 150, 60000, 60000), 10000, false) == 1);
        CHECKR(S::LandingsIn(S::ReadConf(1, "", 250, 400, 100, 12, 60, 150, 0, 0), 10000, false) == UINT32_MAX);
        CHECKR(S::LandingsIn(S::ReadConf(0, "", 250, 400, 100, 12, 60, 150, 500, 3500), 10000, false) == UINT32_MAX);
    }

    // Places: the nearest within kPlaceYd on that map; the wait ends by itself, also over the clock's wrap.
    std::vector<S::Place> places(2);
    places[1].x = 150;
    CHECKR(S::PlaceAt(places, 0, 60, 0) == 0 && S::PlaceAt(places, 0, 90, 0) == 1);
    CHECKR(S::PlaceAt(places, 0, 300, 0) == 2 && S::PlaceAt(places, 1, 0, 0) == 2 && S::PlaceAt({}, 0, 0, 0) == 0);
    S::Place place;
    CHECKR(place.Ready(5));
    place.Wait(1000, 0);
    CHECKR(place.Ready(1000));
    place.Wait(1000, 500);
    CHECKR(!place.Ready(1499) && place.Ready(1500) && place.Ready(0));
    place.Wait(0xFFFFFF00u, 0x200);
    CHECKR(!place.Ready(0xFFFFFFFFu) && !place.Ready(0xFF) && place.Ready(0x100));

    // The ring ends with enough points or with no tries left. Each service and ring point is counted once.
    place.ringWanted = 1;
    place.ringTries = 2;
    place.tally.Note(S::Kind::Ring, S::Drop::Water);
    CHECKR(place.RingLeft());
    place.tally.Note(S::Kind::Trainer, S::Drop::None);
    CHECKR(place.RingLeft());
    place.tally.Note(S::Kind::Ring, S::Drop::None);
    CHECKR(!place.RingLeft() && place.tally.Kept() == 2);
    CHECKR(place.tally.Text() == "tried=3 kept=2 (trainer=1 quest=0 banker=0 auctioneer=0 innkeeper=0 mailbox=0 ring=1) "
        "mesh=0 moved=0 water=1 floor=0 wall=0 close=0 zone=0 noNode=0 path=0");
    S::Place spent;
    spent.ringWanted = 1;
    CHECKR(!spent.RingLeft());

    // 15 yd apart, floors apart; the way in is one of the three nearest travel nodes, never an extra point.
    std::vector<F::Node> nodes{MakeNode(0, 0), MakeNode(30, 0), MakeNode(60, 0), MakeNode(90, 0), MakeNode(45, 0, S::Kind::Ring),
        MakeNode(400, 0)};
    CHECKR(S::TooClose(nodes, 0, 5, 0, 0) && S::TooClose(nodes, 0, 45, 10, 0));
    CHECKR(!S::TooClose(nodes, 0, 5, 0, 40) && !S::TooClose(nodes, 0, 45, 16, 0) && !S::TooClose(nodes, 1, 0, 0, 0));
    CHECKR(S::LinkNodes(nodes, 0, 50, 0, 0) == std::vector<uint32_t>({2, 1, 3}));
    CHECKR(S::LinkNodes(nodes, 0, 700, 0, 0).empty() && S::LinkNodes(nodes, 1, 0, 0, 0).empty());

    // A player at 0,0 with one travel node to walk to and, behind it, four spots: a travel node, a mailbox, a ring point and a
    // trainer. Extra points are no goals, and nothing of them is seen with the switch off.
    std::vector<F::Node> town{MakeNode(10, 0), MakeNode(200, 0), MakeNode(0, 200, S::Kind::Mailbox),
        MakeNode(0, -200, S::Kind::Ring), MakeNode(-200, 0, S::Kind::Trainer), MakeNode(5, 0, S::Kind::Ring)};
    for (uint32_t i = 1; i < 5; ++i)
        town[0].from.emplace_back(i, 200.0f + i);
    std::vector<uint32_t> const goals = F::Goals(town, 0, 0, 0, 100);
    CHECKR(goals == std::vector<uint32_t>({0}));
    F::Viewer player{};
    std::vector<F::Viewer> const viewers{player};
    std::vector<F::Spot> const old = F::HiddenSpots(town, goals, viewers, 0, 0, 0, 100);
    CHECKR(old.size() == 1 && old[0].node == 1);
    std::vector<F::Spot> const all = F::HiddenSpots(town, goals, viewers, 0, 0, 0, 100, 0, 0, true);
    CHECKR(all.size() == 4);
    auto const anyPlace = [](F::Node const&) { return true; };
    for (uint32_t roll = 0; roll < 20; ++roll)
        if (F::Spot const* const s = F::PickSpot(all, town, anyPlace, roll); !s || s->node != 1)
            CHECKR(!"the rule without the switch took an extra point");

    // The even pick: the same chance for every spot that fits.
    std::set<uint32_t> taken;
    uint32_t seed = 1;
    S::Ask ask;
    ask.placeOk = anyPlace;
    ask.taken = [&taken](uint32_t node) { return taken.count(node) != 0; };
    ask.roll = [&seed](uint32_t n) { return (seed = seed * 1103515245u + 12345u) / 65536u % n; };
    S::Counts counts;
    std::map<uint32_t, uint32_t> hits;
    for (int i = 0; i < 4000; ++i)
        if (F::Spot const* const s = S::PickEven(all, town, conf, ask, counts))
            ++hits[s->node];
    CHECKR(hits.size() == 4);
    for (auto const& hit : hits)
        CHECKR(hit.second > 850 && hit.second < 1150);
    CHECKR(counts.extra + counts.node == 4000 && counts.node == hits[1] && !counts.fallback && !counts.used);

    // One pick with these settings; -1: none, today's rule is asked.
    auto const pick = [&](S::Conf const& c)
    {
        counts = S::Counts();
        F::Spot const* const s = S::PickEven(all, town, c, ask, counts);
        return s ? static_cast<int>(s->node) : -1;
    };
    // Used spots rest, travel nodes too.
    taken = {1, 2, 4};
    for (int i = 0; i < 20; ++i)
        CHECKR(pick(conf) == 3);
    taken = {1, 2, 3, 4};
    CHECKR(pick(conf) == -1 && counts.fallback == 1 && counts.used == 4);
    // A player near a trainer keeps that one free, no other kind.
    taken = {1, 2, 3};
    CHECKR(pick(conf) == 4);
    S::Conf wide = conf;
    wide.serviceYd = 250;
    CHECKR(pick(wide) == -1 && counts.service == 1 && counts.used == 3);
    taken = {1, 3};
    CHECKR(pick(wide) == 2);
    taken.clear();
    // Kinds, the distance, the zone and the mobs' level; travel nodes are no kind and stay.
    S::Conf only = conf;
    only.kinds = 0;
    CHECKR(pick(only) == 1 && counts.node == 1);
    S::Conf tight = conf;
    tight.pickYd = 199;
    CHECKR(pick(tight) == -1 && counts.fallback == 1);
    ask.placeOk = [](F::Node const&) { return false; };
    CHECKR(pick(conf) == -1);
    ask.placeOk = anyPlace;
    for (uint32_t i = 1; i < 4; ++i)
        town[i].mobLevelA = 40;
    ask.who = {10, false, 5};
    for (int i = 0; i < 20; ++i)
        CHECKR(pick(conf) == 4);
    ask.who.horde = true;
    std::set<int> seen;
    for (int i = 0; i < 200; ++i)
        seen.insert(pick(conf));
    CHECKR(seen.size() == 4);
    ask.who = {39, false, 4, true, 12};
    for (uint32_t i = 1; i < 4; ++i)
    {
        town[i].mobLevelA = 0;
        town[i].elites = {{50, 0, 20, true, false}};
    }
    for (int i = 0; i < 20; ++i)
        CHECKR(pick(conf) == 4); // LivingNearEliteReach
    ask.who.eliteReach = false;
    seen.clear();
    for (int i = 0; i < 200; ++i)
        seen.insert(pick(conf));
    CHECKR(seen.size() == 4);
    for (uint32_t i = 1; i < 4; ++i)
        town[i].elites.clear();
    ask.who = {};
    // The record: open before slow before closed, the closed one with the fewest failures first.
    using End = F::SpotRecord::End;
    F::SpotRecord record;
    ask.record = &record;
    for (uint32_t const node : {1u, 2u})
        for (int i = 0; i < 3 + (node == 1); ++i)
            record.Note(node, End::Lost, 0, 1);
    for (int i = 0; i < 5; ++i)
        record.Note(3, End::Arrived, 500, 1);
    CHECKR(record.StateOf(1) == F::SpotRecord::State::Closed && record.StateOf(3) == F::SpotRecord::State::Slow);
    for (int i = 0; i < 20; ++i)
        CHECKR(pick(conf) == 4);
    taken = {4};
    CHECKR(pick(conf) == 3);
    taken = {3, 4};
    CHECKR(pick(conf) == 2);
    taken = {2, 3, 4};
    CHECKR(pick(conf) == 1);
    taken.clear();
    ask.record = nullptr;
    // The sight check has the last word, and only for spots nearer than LivingHiddenYd (300 here, so all four).
    bool clear = true;
    F::SightCheck sight(viewers, 300, [&clear](F::Point const&, F::Point const&) { return clear; },
        [](F::Point const&, F::Point const& to) { return to; }, ask.taken);
    ask.sight = &sight;
    CHECKR(pick(conf) == -1 && counts.unseen == 4 && counts.fallback == 1);
    clear = false;
    CHECKR(pick(conf) > 0 && counts.unseen == 0);
    F::SightCheck distant(viewers, 150, [](F::Point const&, F::Point const&) { return true; },
        [](F::Point const&, F::Point const& to) { return to; }, ask.taken);
    ask.sight = &distant;
    CHECKR(pick(conf) > 0 && counts.unseen == 0);

    // LivingNearSpotRecord 2: node 1 and the extra point 2 are near, node 3 is farther out than LivingSpotPickYd.
    {
        std::vector<F::Node> const at{MakeNode(0, 0), MakeNode(200, 0), MakeNode(0, 200, S::Kind::Mailbox), MakeNode(600, 0)};
        std::vector<F::Spot> const list{{1, 0, 210, 300}, {2, 0, 220, 300}, {3, 0, 620, 600}};
        F::SpotRecord closed;
        auto const fail = [&closed](uint32_t node, int times)
        { for (int i = 0; i < times; ++i) closed.Note(node, End::Died, 0, 1); };
        std::set<uint32_t> used;
        S::Counts tally;
        S::Ask wake;
        wake.placeOk = anyPlace;
        wake.taken = [&used](uint32_t node) { return used.count(node) != 0; };
        wake.record = &closed;
        auto const land = [&](bool last, S::Conf const& c)
        {
            tally = S::Counts();
            wake.roll = [](uint32_t) { return 0u; };
            F::Spot const* const s = S::Pick(list, at, c, wake, last, tally);
            return s ? static_cast<int>(s->node) : -1;
        };
        S::Conf off = conf;
        off.on = false;
        CHECKR(conf.on && land(true, conf) != 3 && !tally.fallback); // all open: near first
        fail(1, 3);
        CHECKR(land(true, conf) == 2 && land(false, conf) == 2);
        fail(2, 4);
        CHECKR(land(false, conf) == 1 && !tally.fallback); // 1: the closed one near the player
        CHECKR(land(true, conf) == 3 && tally.fallback == 1 && !tally.node && !tally.extra);
        CHECKR(land(true, off) == 3 && land(false, off) == 3);
        CHECKR(F::OpenLeft(list, at, anyPlace, {}, closed, 300) && !F::OpenLeft(list, at, anyPlace, {}, closed, 601));
        {
            std::vector<F::Spot> const two{list[0], list[1]}; // the better one has just been landed at: the other
            used = {1};
            F::Spot const* const s = S::Pick(two, at, conf, wake, true, tally);
            CHECKR(s && s->node == 2);
            used.clear();
        }
        fail(3, 5);
        CHECKR(!F::OpenLeft(list, at, anyPlace, {}, closed, 300));
        CHECKR(land(true, conf) == 1 && tally.node == 1 && !tally.fallback && !tally.extra); // all closed: the fewest failures
        CHECKR(land(true, off) == 1 && land(false, off) == 1);
        fail(1, 3); // 6, 4 and 5 failures
        CHECKR(land(true, conf) == 2 && tally.extra == 1 && !tally.fallback); // an extra point too
        used = {2};
        CHECKR(land(true, conf) == 3 && tally.fallback == 1 && !tally.extra && !tally.node); // taken: 5 before 6
        used.clear();
        fail(2, 3); // 6, 7 and 5
        CHECKR(land(true, conf) == 3 && tally.fallback == 1 && !tally.extra && !tally.node); // the far one failed least
        wake.record = nullptr;
        CHECKR(land(true, conf) == land(false, conf));
        wake.record = &closed;

        // 0 and 1: the same spots with the same dice as PickEven and then PickSpot.
        F::SpotRecord some;
        for (int i = 0; i < 3; ++i)
            some.Note(1, End::Lost, 0, 1);
        for (F::SpotRecord const* const rec : {static_cast<F::SpotRecord const*>(nullptr), static_cast<F::SpotRecord const*>(&some),
            static_cast<F::SpotRecord const*>(&closed)})
            for (bool const extra : {true, false})
                for (uint32_t start = 1; start < 200; ++start)
                {
                    used = start % 3 ? std::set<uint32_t>{} : std::set<uint32_t>{1, 2};
                    uint32_t dice = start;
                    wake.record = rec;
                    wake.roll = [&dice](uint32_t n) { return (dice = dice * 1103515245u + 12345u) / 65536u % n; };
                    S::Counts a, b;
                    F::Spot const* was = extra ? S::PickEven(list, at, conf, wake, a) : nullptr;
                    if (!was)
                        was = F::PickSpot(list, at, anyPlace, wake.roll(1000001), {}, rec);
                    uint32_t const after = dice;
                    dice = start;
                    CHECKR(S::Pick(list, at, extra ? conf : off, wake, false, b) == was && dice == after);
                    CHECKR(S::CountsText(a, 0, 0, 0) == S::CountsText(b, 0, 0, 0));
                }
    }

    // An empty town (LivingEmptyTown): the wake finds what the planner answered, also when spots are closed.
    {
        namespace E = TortoiseBots::EmptyTown;
        std::vector<F::Node> townNodes{MakeNode(0, 0), MakeNode(100, 0), MakeNode(700, 0), MakeNode(110, 0, S::Kind::Ring),
            MakeNode(300, 0)};
        townNodes[0].from = {{1, 120.0f}, {2, 800.0f}, {3, 130.0f}};
        S::Counts tally;
        for (int const normal : {0, 1}) // 1: the town has a normal spot, node 4
        {
            if (normal)
                townNodes[0].from.push_back({4, 320.0f});
            for (uint32_t shut = 0; shut < 16; ++shut) // which of the nodes 1 to 4 are closed
            {
                F::SpotRecord closed;
                for (uint32_t node = 1; node <= 4; ++node)
                    for (uint32_t i = 0; (shut & (1u << (node - 1))) && i < F::SpotRecord::kCloseAt; ++i)
                        closed.Note(node, End::Died, 0, 1);
                E::Town const t = E::Look(townNodes, {0}, {F::Viewer{0, 0, 0}}, 0, 0, 0, 0, 200, 60, 60,
                    E::ReadConf(1, 80, 900, 1500, 45), 300 * 1000, true, &closed);
                E::Via const via = E::ViaFor(t, townNodes, anyPlace, {}, false, []() { return false; });
                S::Ask wake;
                wake.placeOk = anyPlace;
                wake.taken = [](uint32_t) { return false; };
                wake.roll = [](uint32_t) { return 0u; };
                wake.record = &closed;
                auto const from = [&](std::vector<F::Spot> const& list) // as WakeFarParkedNear does
                {
                    F::Spot const* const s = S::PickEven(list, townNodes, conf, wake, tally);
                    return s ? s : F::PickSpot(list, townNodes, anyPlace, 0, {}, &closed);
                };
                F::Spot const* const spot = via == E::Via::Normal ? from(t.normal) : via == E::Via::Wide ? from(t.wide) :
                    via == E::Via::Nearer ? from(t.nearer) : nullptr;
                CHECKR(via == (normal ? E::Via::Normal : !(shut & 2) ? E::Via::Wide : (shut & 5) != 5 ? E::Via::Nearer :
                    E::Via::None));
                CHECKR((spot != nullptr) == (via != E::Via::None));
                CHECKR(!spot || normal || closed.StateOf(spot->node) != F::SpotRecord::State::Closed);
            }
        }
    }

    // The minute line.
    S::Counts line;
    CHECKR(!line.Any());
    line.waits = 3;
    CHECKR(line.Any());
    CHECKR(S::CountsText(line, 41, 2, 1) ==
        "points=41 places=2 checking=1 extra=0 node=0 fallback=0 used=0 service=0 sight=0 gaps=3");

    std::printf(g_fail ? "%d FAILED\n" : "arrival spots: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
