// Director phase 1 (runtime/PopulationDirector.h): adjacency, demand, the plan and the budget. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_population_director.cpp
#include "runtime/PopulationDirector.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <random>

static int g_fail = 0;
#define CHECKD(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace D = TortoiseBots::Director;
    // Stranglethorn 33 - Duskwood 10 - Elwynn 12 - Westfall 40; 33 - Booty Bay link to 10 again (dup ignored).
    D::Adjacency adj;
    D::AddLink(adj, 33, 10);
    D::AddLink(adj, 10, 33);
    D::AddLink(adj, 10, 12);
    D::AddLink(adj, 12, 40);
    D::AddLink(adj, 40, 10);
    D::AddLink(adj, 5, 5);  // self: ignored
    D::AddLink(adj, 0, 12); // unknown zone: ignored
    CHECKD(D::PairCount(adj) == 4);
    CHECKD(adj[33].size() == 1 && adj[10].size() == 3);

    D::Targets t{4, 2};
    auto demand = D::Demand({33}, adj, t);
    CHECKD(demand.size() == 2 && demand[33] == 4 && demand[10] == 2);
    // Two players: the max per zone (10 is a player zone and a neighbour of 33).
    auto demand2 = D::Demand({33, 10}, adj, t);
    CHECKD(demand2[10] == 4 && demand2[33] == 4 && demand2[12] == 2 && demand2[40] == 2);
    CHECKD(D::Demand({}, adj, t).empty());

    // Plan: player in 33 (have 1, want 4); neighbour 10 (have 1, want 2) draws from 12 and 40.
    std::vector<D::FreeBot> free = {
        {101, 10, 38, false}, {102, 10, 20, false}, {103, 10, 40, true},
        {201, 12, 24, false}, {202, 12, 6, false}, {301, 40, 23, true}, {302, 40, 24, true},
    };
    auto fits = [](uint32_t zone, uint32_t level, bool) -> bool
    {
        int const zl = zone == 33 ? 39 : zone == 10 ? 24 : zone == 12 ? 6 : 14;
        return int(level) >= zl - 5 && int(level) <= zl + 5;
    };
    std::map<uint32_t, uint32_t> have = {{33, 1}, {10, 3}, {12, 2}, {40, 2}};
    std::set<uint32_t> players = {33};
    auto moves = D::Plan(demand, players, have, free, adj, fits, 10);
    for (auto const& m : moves)
        std::printf("move %u %u->%u\n", m.guid, m.from, m.to);
    // 33 takes the two fitting bots from 10 (101, 103; 102 is level 20); 10 then has 1 < 2 and takes one fitting bot
    // from 12 or 40 (fullest first, ties by id: 12 -> 201).
    CHECKD(moves.size() == 3);
    CHECKD(moves.size() == 3 && moves[0].guid == 101 && moves[0].to == 33 && moves[1].guid == 103 && moves[1].to == 33);
    CHECKD(moves.size() == 3 && moves[2].guid == 201 && moves[2].from == 12 && moves[2].to == 10);
    // The budget caps the plan.
    CHECKD(D::Plan(demand, players, have, free, adj, fits, 1).size() == 1);
    CHECKD(D::Plan(demand, players, have, free, adj, fits, 0).empty());
    // A full player zone takes nothing; a neighbour never takes from the player zone.
    std::map<uint32_t, uint32_t> full = {{33, 9}, {10, 0}};
    std::vector<D::FreeBot> inZ = {{1, 33, 24, false}};
    CHECKD(D::Plan(demand, players, full, inZ, adj, fits, 10).empty());
    // A neighbour at its share does not donate to another neighbour (only to the player zone).
    D::Adjacency adj2;
    D::AddLink(adj2, 1, 2);
    D::AddLink(adj2, 1, 3);
    D::AddLink(adj2, 2, 3);
    auto demand3 = D::Demand({1}, adj2, t); // 1:4, 2:2, 3:2
    std::map<uint32_t, uint32_t> have3 = {{1, 4}, {2, 2}, {3, 0}};
    std::vector<D::FreeBot> free3 = {{7, 2, 10, false}, {8, 2, 10, false}};
    auto any = [](uint32_t, uint32_t, bool) { return true; };
    CHECKD(D::Plan(demand3, {1}, have3, free3, adj2, any, 10).empty());
    have3[2] = 3; // one over its share: gives one
    auto m3 = D::Plan(demand3, {1}, have3, free3, adj2, any, 10);
    CHECKD(m3.size() == 1 && m3[0].from == 2 && m3[0].to == 3);

    // Budget: 1 per second, 10 s -> 10, capped.
    double credit = 0;
    CHECKD(D::TakeBudget(credit, 1.0, 10000, 20.0) == 10);
    CHECKD(D::TakeBudget(credit, 0.25, 2000, 20.0) == 0 && credit > 0.49 && credit < 0.51);
    CHECKD(D::TakeBudget(credit, 0.25, 2000, 20.0) == 1);
    CHECKD(D::TakeBudget(credit, 1.0, 600000, 20.0) == 20);

    std::string const line = D::Line(demand, {{33, 3}}, 3, 1, 0, 2);
    std::printf("%s\n", line.c_str());
    CHECKD(line == "director demand=10:2/0,33:4/3 steered=3 arrived=1 expired=0 enRoute=2 left=0 stayed=0");
    CHECKD(D::Line({}, {}, 0, 0, 0, 0, 2, 5) == "director demand=- steered=0 arrived=0 expired=0 enRoute=0 left=2 stayed=5");
    // N1 near density: demand = min - near - enRoute, none at or above max.
    D::NearBand const band; // 10-15
    CHECKD(D::NearShort(0, 0, band) == 10);
    CHECKD(D::NearShort(4, 3, band) == 3);
    CHECKD(D::NearShort(10, 0, band) == 0);
    CHECKD(D::NearShort(9, 1, band) == 0);
    CHECKD(D::NearShort(16, 0, band) == 0);   // over max: nothing pulled (and nothing pushed)
    CHECKD(D::NearShort(15, 0, band) == 0);
    CHECKD(D::NearShort(2, 0, D::NearBand{12, 12}) == 10);
    CHECKD(D::NearShort(0, 0, D::NearBand{20, 15}) == 15); // a min above max never pulls past max

    // LivingNearMin/Max as asked: today's defaults outside 0-200, a max below the min is the min.
    auto const reads = [](long askMin, long askMax, uint32_t min, uint32_t max)
    {
        D::NearBand const got = D::ReadNearBand(askMin, askMax);
        return got.min == min && got.max == max;
    };
    CHECKD(reads(10, 15, band.min, band.max) && reads(12, 15, 12, 15) && reads(0, 0, 0, 0) && reads(200, 200, 200, 200));
    CHECKD(reads(-1, 15, 10, 15) && reads(201, 201, 10, 15) && reads(12, 201, 12, 15) && reads(12, -1, 12, 15));
    CHECKD(reads(30, 15, 30, 30) && reads(30, 201, 30, 30) && reads(201, 5, 10, 10));
    // LivingMovesPerSecond as asked: above 0 and up to 50, else 1.
    CHECKD(D::ReadMovesPerSec(1.0) == 1.0 && D::ReadMovesPerSec(0.25) == 0.25 && D::ReadMovesPerSec(50.0) == 50.0);
    CHECKD(D::ReadMovesPerSec(0.0) == 1.0 && D::ReadMovesPerSec(-1.0) == 1.0 && D::ReadMovesPerSec(50.5) == 1.0);

    // A capital's own band (LivingNearCityMin/Max/Zones). Stormwind 1519 and Ironforge 1537 are capitals, Elwynn 12 is not.
    auto const isCapital = [](uint32_t zone) { return zone == 1519 || zone == 1537; };
    D::NearBand const village{12, 15};
    auto const bandIs = [&](uint32_t zone, D::CityCrowd const& city, uint32_t min, uint32_t max)
    {
        D::NearBand const got = D::BandFor(zone, isCapital(zone), village, city);
        return got.min == min && got.max == max;
    };
    // Min 0 is off, whatever the other two say; so is a build with no setting at all.
    for (D::CityCrowd const& off : {D::CityCrowd(), D::ReadCityCrowd(0, 0, "", isCapital),
             D::ReadCityCrowd(0, 110, "1519", isCapital)})
        CHECKD(bandIs(1519, off, 12, 15) && bandIs(1537, off, 12, 15) && bandIs(12, off, 12, 15) && bandIs(0, off, 12, 15));
    // No list: every capital, never a village.
    D::CityCrowd const every = D::ReadCityCrowd(100, 110, "", isCapital);
    CHECKD(bandIs(1519, every, 100, 110) && bandIs(1537, every, 100, 110) && bandIs(12, every, 12, 15));
    CHECKD(D::NearShort(15, 0, D::BandFor(1519, true, village, every)) == 85);
    CHECKD(D::NearShort(15, 0, D::BandFor(12, false, village, every)) == 0);
    CHECKD(D::NearShort(11, 0, D::BandFor(12, false, village, every)) == 1);
    // A listed city changes, one that is not listed does not.
    D::CityCrowd const one = D::ReadCityCrowd(100, 110, "1519", isCapital);
    CHECKD(bandIs(1519, one, 100, 110) && bandIs(1537, one, 12, 15) && bandIs(12, one, 12, 15));
    D::CityCrowd const two = D::ReadCityCrowd(100, 110, " \"1537, 1519,\" ", isCapital);
    CHECKD(bandIs(1519, two, 100, 110) && bandIs(1537, two, 100, 110) && two.leftOut.empty());
    // A max below the min is raised to it.
    CHECKD(bandIs(1519, D::ReadCityCrowd(100, 0, "", isCapital), 100, 100));
    CHECKD(bandIs(1519, D::ReadCityCrowd(100, 99, "", isCapital), 100, 100));
    // Entries that are no capital are left out and named; a list of only those never means every capital.
    D::CityCrowd const bad = D::ReadCityCrowd(100, 110, "12,Stormwind,99999999999,-1519", isCapital);
    CHECKD(bandIs(1519, bad, 12, 15) && bandIs(12, bad, 12, 15) && bad.leftOut == "12,Stormwind,99999999999,-1519");
    // The run-switch line's text.
    CHECKD(D::CityCrowdText(D::ReadCityCrowd(0, 110, "1519", isCapital), village) ==
        "0 (off: a player in a capital gets 12-15 bots like anywhere else)");
    CHECKD(D::CityCrowdText(every, village) == "100-110 in every capital (bots near a player there; 12-15 elsewhere)");
    CHECKD(D::CityCrowdText(two, village) == "100-110 in zone 1519,1537 (bots near a player there; 12-15 elsewhere)");
    CHECKD(D::CityCrowdText(D::ReadCityCrowd(100, 110, "12", isCapital), village) ==
        "100-110 in no capital (bots near a player there; 12-15 elsewhere; not a capital's zone id, left out: 12)");

    // PlanNear: nearest first, by guid on ties; skips bots within the radius, on other maps, or that do not fit.
    auto fitsAll = [](D::NearPlayer const&, uint32_t level, bool) -> bool { return level != 99; };
    std::vector<D::NearPlayer> np = {{7, 0, 0, 0, 33, 2}};
    std::vector<D::NearBot> nb = {
        {101, 0, 900, 0, 40, false},   // 900 yd
        {102, 0, 300, 0, 40, false},   // 300 yd: nearest outside
        {103, 0, 150, 0, 40, false},   // within 200: already near
        {104, 1, 250, 0, 40, false},   // other map
        {105, 0, 0, 400, 40, false},   // 400 yd
        {106, 0, 260, 0, 99, false},   // does not fit
        {107, 0, 0, 300, 40, false}};  // 300 yd, ties 102 by distance: guid order
    std::vector<D::NearMove> nm = D::PlanNear(np, nb, 200.0f, fitsAll, 10);
    CHECKD(nm.size() == 2 && nm[0].guid == 102 && nm[1].guid == 107 && nm[0].player == 7 && nm[0].playerIndex == 0);
    CHECKD(nm.size() == 2 && nm[0].fromYd > 299.0f && nm[0].fromYd < 301.0f);
    np[0].shortBy = 10;
    nm = D::PlanNear(np, nb, 200.0f, fitsAll, 10);
    CHECKD(nm.size() == 4 && nm[2].guid == 105 && nm[3].guid == 101);
    CHECKD(D::PlanNear(np, nb, 200.0f, fitsAll, 1).size() == 1);
    CHECKD(D::PlanNear(np, nb, 200.0f, fitsAll, 0).empty());
    np[0].shortBy = 0;
    CHECKD(D::PlanNear(np, nb, 200.0f, fitsAll, 10).empty()); // at min (or max): nothing
    // Two players: the bigger shortfall goes first; a bot moves once.
    std::vector<D::NearPlayer> np2 = {{1, 0, 0, 0, 33, 1}, {2, 0, 1000, 0, 33, 3}};
    std::vector<D::NearBot> nb2 = {{201, 0, 500, 0, 40, false}, {202, 0, 520, 0, 40, false}};
    nm = D::PlanNear(np2, nb2, 200.0f, fitsAll, 10);
    CHECKD(nm.size() == 2 && nm[0].player == 2 && nm[0].guid == 202 && nm[1].player == 2 && nm[1].guid == 201);
    // Two players 300 yd apart: a bot inside A's band is never taken for B.
    std::vector<D::NearPlayer> np3 = {{1, 0, 0, 0, 33, 0}, {2, 0, 300, 0, 33, 5}};
    std::vector<D::NearBot> nb3 = {{301, 0, 50, 0, 40, false}, {302, 0, 900, 0, 40, false}};
    nm = D::PlanNear(np3, nb3, 200.0f, fitsAll, 10);
    CHECKD(nm.size() == 1 && nm[0].guid == 302 && nm[0].player == 2);
    // The pull cap (LivingNearPullMaxYd): a bot past it is never a near donor.
    np[0].shortBy = 10;
    nm = D::PlanNear(np, nb, 200.0f, fitsAll, 10, 500.0f);
    CHECKD(nm.size() == 3 && nm[0].guid == 102 && nm[1].guid == 107 && nm[2].guid == 105); // 101 at 900 yd is out
    CHECKD(D::PlanNear(np, nb, 200.0f, fitsAll, 10, 250.0f).empty());
    // The donor tally (log only): the same moves with and without it, and every free bot on the map counted once.
    {
        std::vector<D::NearPlayer> const tp = {{1, 0, 0, 0, 33, 2}, {2, 0, 3000, 0, 33, 1}, {3, 0, 9000, 0, 12, 0}};
        std::vector<D::NearBot> const tb = {
            {1, 0, 50, 0, 40, false},    // in player 1's radius
            {2, 0, 300, 0, 40, false},   // ok for 1
            {3, 0, 400, 0, 40, false},   // ok for 1
            {4, 0, 500, 0, 40, false},   // 1 has enough; too far for 2
            {5, 0, 600, 0, 5, false},    // level
            {6, 0, 2700, 0, 40, false},  // too far for 1; ok for 2
            {7, 1, 300, 0, 40, false},   // another map: the caller's count, not PlanNear's
        };
        auto fitsTen = [](D::NearPlayer const&, uint32_t level, bool) { return level >= 10; };
        auto why = [](D::NearPlayer const&, uint32_t, bool) { return D::DonorEnemy; };
        std::vector<D::DonorTally> tally(tp.size());
        std::vector<D::NearMove> const plain = D::PlanNear(tp, tb, 200.0f, fitsTen, 10, 1500.0f);
        std::vector<D::NearMove> const counted = D::PlanNear(tp, tb, 200.0f, fitsTen, 10, 1500.0f, &tally, why);
        CHECKD(plain.size() == 3 && counted.size() == plain.size());
        for (size_t i = 0; i < plain.size() && i < counted.size(); ++i)
            CHECKD(plain[i].guid == counted[i].guid && plain[i].player == counted[i].player);
        CHECKD(tally[0].Checked() == 6 && tally[1].Checked() == 6 && tally[2].Checked() == 0);
        CHECKD(tally[0].counts[D::DonorBand] == 1 && tally[0].counts[D::DonorOk] == 2 &&
            tally[0].counts[D::DonorEnough] == 1 && tally[0].counts[D::DonorEnemy] == 1 && tally[0].counts[D::DonorFar] == 1);
        CHECKD(tally[1].counts[D::DonorTaken] == 2 && tally[1].counts[D::DonorOk] == 1 && tally[1].counts[D::DonorFar] == 1);
        // Budget 1: one move either way; the rest that fit count as budget, and player 2 is still counted.
        std::vector<D::DonorTally> tight(tp.size());
        CHECKD(D::PlanNear(tp, tb, 200.0f, fitsTen, 1, 1500.0f).size() == 1);
        CHECKD(D::PlanNear(tp, tb, 200.0f, fitsTen, 1, 1500.0f, &tight, why).size() == 1);
        CHECKD(tight[0].counts[D::DonorOk] == 1 && tight[0].counts[D::DonorBudget] == 2);
        CHECKD(tight[1].Checked() == 6 && tight[1].counts[D::DonorOk] == 0 && tight[1].counts[D::DonorBudget] == 1);
        // A picked bot that was not steered moves its count; the total stays.
        tight[0].Recount(D::DonorOk, D::DonorNoGoal);
        tight[0].Recount(D::DonorOk, D::DonorNoGoal); // nothing left to move
        CHECKD(tight[0].Checked() == 6 && tight[0].counts[D::DonorNoGoal] == 1);
        D::DonorTally sum;
        sum.Merge(tally[0]);
        sum.Merge(tally[1]);
        CHECKD(sum.Checked() == 12 && sum.counts[D::DonorOk] == 3);
        D::DonorTally one;
        one.passes = 2;
        one.noBudget = 1;
        one.Add(D::DonorCapital);
        CHECKD(D::DonorLine(8832, 1519, one) == "director donors player=8832 zone=1519 anchor=0 passes=2 noBudget=1 "
            "checked=1 offworld=0 parked=0 enroute=0 state=0 map=0 lease=0 routine=0 target=0 taken=0 band=0 capital=1 closed=0 "
            "enemy=0 level=0 unknown=0 guards=0 far=0 side=0 enough=0 budget=0 noGoal=0 steerNull=0 ok=0");
        // LivingNearGuardYd on: the bots of each side that guards kept away, at the end of the line.
        one.Refuse(true, D::RefusalOf(D::DonorGuards));
        one.Refuse(true, D::RefusedGuards);
        one.Refuse(false, D::RefusalOf(D::DonorLevel));
        one.Refuse(false, D::RefusalOf(D::DonorFar)); // says nothing of a side: not counted
        one.bySide = true;
        D::DonorTally both;
        both.Merge(one);
        both.Merge(one);
        std::string const guardLine = D::DonorLine(8832, 1519, both);
        std::string const guardTail = " ok=0 refusedA=level:2,home:0,danger:0,closed:0,guards:0,spot:0 "
            "refusedH=level:0,home:0,danger:0,closed:0,guards:4,spot:0";
        CHECKD(guardLine.size() > guardTail.size() && guardLine.substr(guardLine.size() - guardTail.size()) == guardTail);
        both.bySide = false;
        CHECKD(D::DonorLine(8832, 1519, both).find("refused") == std::string::npos);
        CHECKD(D::DonorLine(0, 33, {}).find("player=0 zone=33 anchor=1 ") != std::string::npos);
        CHECKD(D::DonorLine(TortoiseBots::TestAnchor::DirectorId(1), 33, {}).find("player=4294967294 zone=33 anchor=1 ") !=
            std::string::npos);
    }
    np[0].shortBy = 0;

    // NearNodes: up to 3 within the radius, nearest first; none in reach: the single nearest.
    std::vector<std::pair<float, float>> const nodes = {{500, 0}, {50, 0}, {0, 120}, {10, 10}, {190, 0}, {300, 0}};
    std::vector<size_t> pick = D::NearNodes(nodes, 0, 0, 200.0f);
    CHECKD(pick.size() == 3 && pick[0] == 3 && pick[1] == 1 && pick[2] == 2);
    pick = D::NearNodes(nodes, 1000, 0, 200.0f);
    CHECKD(pick.size() == 1 && pick[0] == 0);
    CHECKD(D::NearNodes(nodes, 1000, 0, 200.0f, false).empty()); // no fallback (flashlight)
    CHECKD(D::NearNodes({}, 0, 0, 200.0f).empty());

    // LivingNearGuardYd, walking bots. Nothing closed: NearNodes' own pick, with and without the fallback.
    {
        std::vector<std::pair<float, float>> const town = {{50, 0}, {0, 150}, {900, 0}};
        std::vector<bool> const none(3, false);
        for (float const x : {0.0f, 5000.0f})
            for (bool const fallback : {false, true})
                CHECKD(D::NearOpenNodes(town, none, x, 0, 200.0f, fallback) == D::NearNodes(town, x, 0, 200.0f, fallback));
        CHECKD(D::NearOpenNodes(town, {true, false, false}, 0, 0, 200.0f, true) == std::vector<size_t>({1}));
        // All in reach closed: nobody walks to the far one instead.
        CHECKD(D::NearOpenNodes(town, {true, true, false}, 0, 0, 200.0f, true).empty());
        CHECKD(D::NearOpenNodes(town, {true, true, true}, 5000, 0, 200.0f, true).empty());

        // A side without a goal is left out; the farther bot of the other side comes, and the count says why.
        std::vector<D::NearPlayer> const at = {{1, 0, 0, 0, 33, 1}};
        std::vector<D::NearBot> const walkers = {{1, 0, 300, 0, 40, true}, {2, 0, 400, 0, 40, false}};
        std::vector<D::DonorTally> why(1);
        std::vector<D::NearMove> const open = D::PlanNear(at, walkers, 200.0f, fitsAll, 10);
        CHECKD(open.size() == 1 && open[0].guid == 1 && open[0].horde);
        std::vector<D::NearMove> const kept = D::PlanNear(at, walkers, 200.0f, fitsAll, 10, 5000.0f, &why, {},
            [](size_t, bool horde) { return !horde; });
        CHECKD(kept.size() == 1 && kept[0].guid == 2 && !kept[0].horde);
        CHECKD(why[0].counts[D::DonorGuards] == 1 && why[0].counts[D::DonorOk] == 1 && why[0].Checked() == 2);
        CHECKD(why[0].refused[1][D::RefusedGuards] == 1 && why[0].refused[0][D::RefusedGuards] == 0);

        // Guards on the nearer bot's own way: the next one comes, and nobody behind him is asked.
        std::vector<uint32_t> askedWay;
        std::vector<D::NearMove> const round = D::PlanNear(at, {{1, 0, 300, 0, 40, true}, {2, 0, 400, 0, 40, true},
            {3, 0, 500, 0, 40, true}}, 200.0f, fitsAll, 10, 5000.0f, nullptr, {}, {},
            [&askedWay](size_t, D::NearBot const& b) { askedWay.push_back(b.guid); return b.guid != 1; });
        CHECKD(round.size() == 1 && round[0].guid == 2 && askedWay == std::vector<uint32_t>({1, 2}));
    }
    // A way as points: both ends, the long parts filled in, the short ones measured on.
    {
        using Way = std::vector<std::pair<float, float>>;
        CHECKD(D::WaySamples({}, 10).empty() && D::WaySamples({{5, 5}}, 10) == Way({{5, 5}}));
        CHECKD(D::WaySamples({{0, 0}, {25, 0}}, 10) == Way({{0, 0}, {10, 0}, {20, 0}, {25, 0}}));
        CHECKD(D::WaySamples({{0, 0}, {6, 0}, {6, 8}}, 10) == Way({{0, 0}, {6, 4}, {6, 8}}));
        CHECKD(D::WaySamples({{0, 0}, {0, 0}, {3, 0}}, 10) == Way({{0, 0}, {3, 0}}));
    }
    // LivingNearNeutralSplit, walking bots.
    {
        using Rule = D::SideWish::Rule;
        using Sides = std::vector<bool>; // tosses: true is Horde
        auto const wish = [](Rule rule, Sides const& tosses = {}, bool horde = false)
        {
            D::SideWish w;
            w.rule = rule;
            w.horde = horde;
            for (bool const side : tosses)
                w.tosses.push_back({static_cast<uint32_t>(w.tosses.size()) + 1, side});
            return w;
        };
        bool const A = false, H = true;

        std::vector<D::NearBot> const mixed = {{1, 0, 300, 0, 40, true}, {2, 0, 310, 0, 40, true}, {3, 0, 320, 0, 40, true},
            {4, 0, 400, 0, 40, false}, {5, 0, 410, 0, 40, false}, {6, 0, 420, 0, 40, false}};
        auto const picks = [&](D::SideWish const& w, std::vector<D::NearBot> const& bots, uint32_t room, bool other = true)
        {
            std::vector<D::NearPlayer> one = {{1, 0, 0, 0, 33, room}};
            one[0].wish = w;
            std::vector<uint32_t> guids;
            for (D::NearMove const& m : D::PlanNear(one, bots, 200.0f, fitsAll, 10, 5000.0f, nullptr, {}, {}, {},
                [other](size_t, bool) { return other; }))
                guids.push_back(m.guid);
            return guids;
        };
        using Guids = std::vector<uint32_t>;
        CHECKD(picks({}, mixed, 4) == Guids({1, 2, 3, 4})); // no wish: the nearest, as without the split
        CHECKD(picks(wish(Rule::Split, {A, H, H, A}), mixed, 4) == Guids({4, 1, 2, 5})); // exactly the sides tossed
        CHECKD(picks(wish(Rule::Split, {A, A, A, H}), mixed, 3) == Guids({4, 5, 6}));
        CHECKD(picks(wish(Rule::Split), mixed, 3).empty()); // no toss, no bot
        std::vector<D::NearBot> const hordeOnly(mixed.begin(), mixed.begin() + 3);
        CHECKD(picks(wish(Rule::Split, {A, H}), hordeOnly, 2, false).empty()); // the parked Alliance bots come first
        CHECKD(picks(wish(Rule::Split, {H, A, H}), hordeOnly, 3, false) == Guids({1}));
        CHECKD(picks(wish(Rule::Split, {A, H}), hordeOnly, 2) == Guids({1, 2})); // there are none
        CHECKD(picks(wish(Rule::Own), hordeOnly, 2).empty());
        CHECKD(picks(wish(Rule::OwnFirst), mixed, 5) == Guids({4, 5, 6, 1, 2}));
        CHECKD(picks(wish(Rule::Own, {}, true), mixed, 5) == Guids({1, 2, 3}));

        std::vector<D::NearPlayer> one = {{1, 0, 0, 0, 33, 2}};
        one[0].wish = wish(Rule::Own);
        std::vector<D::DonorTally> tally(1);
        std::vector<std::array<uint32_t, 2>> left(1, {0, 0});
        D::PlanNear(one, hordeOnly, 200.0f, fitsAll, 10, 5000.0f, &tally, {}, {}, {}, {}, &left);
        CHECKD(tally[0].counts[D::DonorSide] == 3 && tally[0].Checked() == 3);
        CHECKD(left[0][0] == 0 && left[0][1] == 3);
        // Each pick names its toss, and who was not asked is left.
        one[0].wish = wish(Rule::Split, {H, A});
        left[0] = {0, 0};
        std::vector<D::NearMove> const sent = D::PlanNear(one, mixed, 200.0f, fitsAll, 10, 5000.0f, nullptr, {}, {}, {}, {}, &left);
        CHECKD(sent.size() == 2 && sent[0].toss == 1 && sent[0].horde && sent[1].toss == 2 && !sent[1].horde);
        CHECKD(left[0][0] == 2 && left[0][1] == 2);
    }
    // The tosses themselves.
    {
        using Rule = D::SideWish::Rule;
        std::vector<uint32_t> rolls;
        size_t rolled = 0;
        auto const fixed = [&] { return rolls[rolled++]; };
        auto const at = [](uint32_t guid, float x, uint32_t shortBy, uint32_t pct = 50, Rule rule = Rule::Split)
        {
            D::NearPlayer p{guid, 0, x, 0, 33, shortBy};
            p.wish.rule = rule;
            p.wish.alliancePct = pct;
            return p;
        };
        auto const sides = [](std::vector<D::SideToss> const& tosses)
        {
            std::string text;
            for (D::SideToss const& toss : tosses)
                text += toss.horde ? 'H' : 'A';
            return text;
        };
        D::SideTosses tosses;
        std::vector<D::NearPlayer> players = {at(7, 0, 4), at(8, 0, 2, 50, Rule::Own)};
        rolls = {49, 50, 99, 0};
        tosses.Fill(players, fixed);
        CHECKD(sides(players[0].wish.tosses) == "AHHA" && players[1].wish.tosses.empty() && rolled == 4);
        CHECKD(tosses.Part() == " toss=- tossLost=-");
        // Kept from pass to pass; only what is missing is tossed anew.
        players = {at(7, 0, 4)};
        tosses.Fill(players, fixed);
        CHECKD(sides(players[0].wish.tosses) == "AHHA" && rolled == 4);
        std::vector<D::SideToss> const first = tosses.Open(7);
        tosses.Came(7, first[1].id, true);   // out of turn: the others stay
        tosses.Came(7, first[0].id, true);   // a Horde bot for an Alliance toss
        tosses.Came(7, first[0].id, false);  // used up already
        tosses.Came(7, 0, false);            // a bot without a toss
        tosses.Came(9, first[2].id, true);   // another player's
        CHECKD(sides(tosses.Open(7)) == "HA" && tosses.Part() == " toss=7:1/1/1 tossLost=-");
        // A failed landing: that toss is gone, the others stay.
        tosses.Failed(7, first[2].id);
        CHECKD(sides(tosses.Open(7)) == "A" && tosses.Part() == " toss=7:1/1/1 tossLost=7:0/1");
        tosses.NextLine();
        CHECKD(tosses.Part() == " toss=- tossLost=-");
        rolls = {80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80};
        rolled = 0;
        auto const after = [&](std::vector<D::NearPlayer> now)
        {
            tosses.Fill(now, fixed);
            return now.empty() ? std::string() : sides(now[0].wish.tosses);
        };
        CHECKD(after({at(7, 90, 2)}) == "AH");  // within 100 yd: the list goes on
        CHECKD(after({at(7, 0, 0)}) == "AH");   // nobody is missing now
        CHECKD(after({at(7, 110, 2)}) == "HH"); // moved on
        CHECKD(after({at(7, 110, 1, 81)}) == "A"); // other odds
        CHECKD(after({at(7, 110, 1, 50)}) == "H");
        tosses.Fill(players = {at(7, 110, 1, 50, Rule::None)}, fixed);
        CHECKD(players[0].wish.tosses.empty() && tosses.Open(7).empty()); // the split does not hold there
        CHECKD(after({at(7, 110, 1)}) == "H" && after({}).empty() && tosses.Open(7).empty()); // gone
        // Two players: one coming does not touch the other's list, though both stand at one place.
        players = {at(7, 0, 1), at(8, 0, 1)};
        tosses.Fill(players, fixed);
        tosses.Came(7, players[0].wish.tosses[0].id, true);
        CHECKD(tosses.Open(7).empty() && tosses.Open(8).size() == 1);
        // The odds.
        struct Odds
        {
            uint32_t pct, low, high;
        };
        for (Odds const& odds : {Odds{50, 4800, 5200}, Odds{30, 2800, 3200}, Odds{100, 10000, 10000}})
        {
            std::mt19937 random(12345);
            D::SideTosses many;
            std::vector<D::NearPlayer> crowd = {at(7, 0, 10000, odds.pct)};
            many.Fill(crowd, [&random] { return static_cast<uint32_t>(random() % 100); });
            std::string const all = sides(crowd[0].wish.tosses);
            size_t const alliance = static_cast<size_t>(std::count(all.begin(), all.end(), 'A'));
            CHECKD(all.size() == 10000 && alliance >= odds.low && alliance <= odds.high);
        }
    }

    std::string const nearLine = D::NearPart({{7, 12, band}, {0, 3, band}}, 4, 0);
    std::printf("%s\n", nearLine.c_str());
    CHECKD(nearLine == " near=7:12/10-15,0:3/10-15 steerNear=4 relocated=0 nearA=7:12,0:3 nearH=7:0,0:0");
    CHECKD(D::NearPart({}, 0, 0) == " near=- steerNear=0 relocated=0 nearA=- nearH=-");
    CHECKD(D::NearPart({{7, 12, band, 5}}, 0, 0) == " near=7:12/10-15 steerNear=0 relocated=0 nearA=7:7 nearH=7:5");
    // Each player's own band.
    CHECKD(D::NearPart({{7, 98, {100, 110}}, {0, 13, village}}, 0, 0) == " near=7:98/100-110,0:13/12-15 steerNear=0 relocated=0 "
        "nearA=7:98,0:13 nearH=7:0,0:0");
    std::printf(g_fail ? "test_population_director: FAILED %d\n" : "test_population_director: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
