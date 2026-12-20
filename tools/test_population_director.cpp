// Director phase 1 (runtime/PopulationDirector.h): adjacency, demand, the plan and the budget. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_population_director.cpp
#include "runtime/PopulationDirector.h"

#include <cstdio>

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

    // PlanNear: nearest first, by guid on ties; skips bots within the radius, on other maps, or that do not fit.
    auto fitsAll = [](uint32_t, uint32_t level, bool) -> bool { return level != 99; };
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
    // N1b: the pull cap drops bots farther than maxPullYd (101 at 900 yd); exactly at the cap stays; 0 = no cap.
    nm = D::PlanNear(np, nb, 200.0f, fitsAll, 10, 500.0f);
    CHECKD(nm.size() == 3 && nm[2].guid == 105);
    CHECKD(D::PlanNear(np, nb, 200.0f, fitsAll, 10, 400.0f).size() == 3);
    CHECKD(D::PlanNear(np, nb, 200.0f, fitsAll, 10, 0.0f).size() == 4);
    CHECKD(D::PlanNear(np, nb, 200.0f, fitsAll, 10, 250.0f).empty());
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

    // NearNodes: up to 3 within the radius, nearest first; none in reach: the single nearest.
    std::vector<std::pair<float, float>> const nodes = {{500, 0}, {50, 0}, {0, 120}, {10, 10}, {190, 0}, {300, 0}};
    std::vector<size_t> pick = D::NearNodes(nodes, 0, 0, 200.0f);
    CHECKD(pick.size() == 3 && pick[0] == 3 && pick[1] == 1 && pick[2] == 2);
    pick = D::NearNodes(nodes, 1000, 0, 200.0f);
    CHECKD(pick.size() == 1 && pick[0] == 0);
    CHECKD(D::NearNodes({}, 0, 0, 200.0f).empty());

    std::string const nearLine = D::NearPart({{7, 12}, {0, 3}}, band, 4, 0);
    std::printf("%s\n", nearLine.c_str());
    CHECKD(nearLine == " near=7:12/10-15,0:3/10-15 steerNear=4 relocated=0");
    CHECKD(D::NearPart({}, band, 0, 0) == " near=- steerNear=0 relocated=0");
    std::printf(g_fail ? "test_population_director: FAILED %d\n" : "test_population_director: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
