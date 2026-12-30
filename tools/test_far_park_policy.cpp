// Flashlight (runtime/FarParkPolicy.h): the capital fit rule, paper spots, hidden spots and the wake plan. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_far_park_policy.cpp
#include "runtime/FarParkPolicy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

static int g_fail = 0;
#define CHECKF(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace D = TortoiseBots::Director;
    namespace F = TortoiseBots::FarPark;

    // A capital takes its own side at any level, never the enemy, never closed; elsewhere the zone rule decides.
    CHECKF(F::NearFit(true, true, false, false, D::DonorCapital) == D::DonorOk);
    CHECKF(F::NearFit(true, true, false, true, D::DonorCapital) == D::DonorEnemy);
    CHECKF(F::NearFit(true, true, true, false, D::DonorCapital) == D::DonorClosed);
    CHECKF(F::NearFit(true, false, false, false, D::DonorLevel) == D::DonorLevel);
    CHECKF(F::NearFit(false, false, false, false, D::DonorUnknown) == D::DonorUnknown);
    // The landing zone: the level may miss only on the way into a capital.
    CHECKF(F::SpotZoneOk(true, false, false, true, false));
    CHECKF(!F::SpotZoneOk(true, false, false, false, false));
    CHECKF(F::SpotZoneOk(true, false, false, false, true));
    CHECKF(!F::SpotZoneOk(true, false, true, true, true) && !F::SpotZoneOk(true, true, false, true, true) &&
        !F::SpotZoneOk(false, false, false, true, true));

    CHECKF(F::PaperKindOf("Aerie Peak spirithealer") == F::PaperKind::Graveyard);
    CHECKF(F::PaperKindOf("Goldshire innkeeper") == F::PaperKind::Inn);
    CHECKF(F::PaperKindOf("Stormwind flightMaster") == F::PaperKind::FlightMaster);
    CHECKF(F::PaperKindOf("Goldshire") == F::PaperKind::None);
    CHECKF(F::PaperSpotOk(F::PaperKind::Inn, true, true) && !F::PaperSpotOk(F::PaperKind::Inn, true, false));
    CHECKF(F::PaperSpotOk(F::PaperKind::Graveyard, true, false) && !F::PaperSpotOk(F::PaperKind::Graveyard, false, true));
    CHECKF(!F::PaperSpotOk(F::PaperKind::None, true, true));

    // An event's helpers land in a ring around the meeting point, and never in sight of a player.
    {
        std::vector<F::Node> road(5);
        for (size_t i = 0; i < road.size(); ++i)
        {
            road[i].map = 0;
            road[i].x = 60.0f + 80.0f * static_cast<float>(i); // 60, 140, 220, 300, 380 yd
            road[i].zone = 12;
            road[i].usable = true;
        }
        std::vector<F::Spot> all(road.size());
        for (uint32_t i = 0; i < all.size(); ++i)
            all[i].node = i;
        std::vector<F::Spot> const ring = F::SpotsInRing(all, road, 0.0f, 0.0f, 100.0f, 300.0f);
        CHECKF(ring.size() == 3 && ring.front().node == 1 && ring.back().node == 3);
        CHECKF(F::SpotsInRing(all, road, 0.0f, 0.0f, 400.0f, 500.0f).empty());
        std::vector<uint32_t> const meet = F::Goals(road, 0, 0.0f, 0.0f, 300.0f);
        CHECKF(!meet.empty());
        for (float const playerX : { 0.0f, 140.0f, 300.0f })
            for (F::Spot const& spot : F::SpotsInRing(F::HiddenSpots(road, meet, {{0, playerX, 0.0f}}, 0, 0, 0, 120.0f),
                road, 0.0f, 0.0f, 100.0f, 300.0f))
                CHECKF(std::abs(road[spot.node].x - playerX) >= 120.0f);
    }

    // A road east from the player (0,0) on map 0: nodes at 100, 350, 550, 700 yd; a portal at 400; another map's node.
    std::vector<F::Node> nodes(7);
    auto put = [&nodes](size_t i, uint32_t map, float x, float y, bool usable)
    { nodes[i].map = map; nodes[i].x = x; nodes[i].y = y; nodes[i].zone = 12; nodes[i].usable = usable; };
    put(0, 0, 100, 0, true);
    put(1, 0, 350, 0, true);
    put(2, 0, 550, 0, true);
    put(3, 0, 700, 0, true);
    put(4, 0, 0, 400, false); // portal
    put(5, 0, 0, 500, true);  // only reached through the portal
    put(6, 1, 50, 0, true);   // the other continent
    nodes[0].from = {{1, 260.0f}, {4, 10.0f}, {6, 10.0f}};
    nodes[1].from = {{2, 210.0f}, {0, 260.0f}};
    nodes[2].from = {{3, 160.0f}};
    nodes[4].from = {{5, 100.0f}};

    std::vector<uint32_t> goals = F::Goals(nodes, 0, 0, 0, 200.0f);
    CHECKF(goals.size() == 1 && goals[0] == 0);
    CHECKF(F::Goals(nodes, 0, 0, 0, 50.0f).empty()); // none in the ring: no fallback to a farther node
    CHECKF(F::Goals(nodes, 0, 5000, 0, 200.0f).empty());

    std::vector<F::Viewer> viewers = {{0, 0, 0}};
    std::vector<F::Spot> spots = F::HiddenSpots(nodes, goals, viewers, 0, 0, 0, 300.0f);
    // 350 and 550 yd; the goal is in view, 700 is too far off, the portal's far side is no walk.
    CHECKF(spots.size() == 2 && spots[0].node == 1 && spots[1].node == 2);
    CHECKF(spots[0].goal == 0 && spots[0].routeYd == 260.0f && spots[1].routeYd == 470.0f && spots[0].viewerYd == 350.0f);
    // A second player down the road: neither spot is hidden from both.
    viewers.push_back({0, 450, 0});
    CHECKF(F::HiddenSpots(nodes, goals, viewers, 0, 0, 0, 300.0f).empty());
    // ... on the other continent they see nothing.
    viewers.back().map = 1;
    CHECKF(F::HiddenSpots(nodes, goals, viewers, 0, 0, 0, 300.0f).size() == 2);
    CHECKF(F::HiddenSpots(nodes, {}, viewers, 0, 0, 0, 300.0f).empty());
    // A walk longer than the cap is no spot.
    nodes[1].from[0].yd = 900.0f;
    CHECKF(F::HiddenSpots(nodes, goals, viewers, 0, 0, 0, 300.0f).size() == 1);
    nodes[1].from[0].yd = 210.0f;

    CHECKF(F::NearestViewerYd({}, 0, 0, 0) == F::kNoViewerYd);
    CHECKF(F::NearestViewerYd({{0, 30, 40}, {1, 0, 0}}, 0, 0, 0) == 50.0f);

    // A walk is let go once its goal is more than 400 yd from the player; never with the switch off.
    CHECKF(!F::PlayerMoved(true, {0, 399, 0}, {0, 0, 0}, 200.0f) && !F::PlayerMoved(true, {0, 400, 0}, {0, 0, 0}, 200.0f));
    CHECKF(F::PlayerMoved(true, {0, 401, 0}, {0, 0, 0}, 200.0f));
    CHECKF(!F::PlayerMoved(false, {0, 401, 0}, {0, 0, 0}, 200.0f) && !F::PlayerMoved(false, {0, 10, 0}, {1, 0, 0}, 200.0f));
    CHECKF(F::PlayerMoved(true, {0, 10, 0}, {1, 0, 0}, 200.0f));
    // A wide ring takes goals farther out, a narrow one changes nothing.
    CHECKF(!F::PlayerMoved(true, {0, 900, 0}, {0, 0, 0}, 500.0f) && F::PlayerMoved(true, {0, 401, 0}, {0, 0, 0}, 50.0f));

    // A walk that did not get there counts against the bot and the spot only while the player stayed.
    CHECKF(F::WalkCountsAsFailed(true, true, false, false));
    CHECKF(!F::WalkCountsAsFailed(true, false, false, false) && !F::WalkCountsAsFailed(true, false, true, false)); // left
    CHECKF(!F::WalkCountsAsFailed(true, true, true, false));     // on another map
    CHECKF(!F::WalkCountsAsFailed(true, true, false, true));     // moved on, or the anchor hopped
    CHECKF(!F::WalkCountsAsFailed(false, true, false, false));   // not sent to a player

    // The pick takes only spots whose zone fits, and spreads over them.
    nodes[1].zone = 40;
    F::Spot const* pick = F::PickSpot(spots, nodes, [](F::Node const& n) { return n.zone == 12; }, 7);
    CHECKF(pick && pick->node == 2);
    auto any = [](F::Node const&) { return true; };
    CHECKF(F::PickSpot(spots, nodes, any, 0)->node == 1 && F::PickSpot(spots, nodes, any, 1)->node == 2);
    CHECKF(!F::PickSpot(spots, nodes, [](F::Node const&) { return false; }, 0));

    // Height: a node on the mountain above is neither goal nor landing spot; at 0 all is as without it.
    CHECKF(F::HeightOk(560, 500, 60) && !F::HeightOk(561, 500, 60) && F::HeightOk(440, 500, 60) && !F::HeightOk(439, 500, 60));
    CHECKF(F::HeightOk(9999, 0, 0));
    nodes[2].z = 300;
    CHECKF(F::HiddenSpots(nodes, goals, {{0, 0, 0}}, 0, 0, 0, 300.0f, 10, 60).size() == 1);
    CHECKF(F::HiddenSpots(nodes, goals, {{0, 0, 0}}, 0, 0, 0, 300.0f, 10, 0).size() == 2);
    CHECKF(F::Goals(nodes, 0, 0, 0, 200.0f, 60, 60).size() == 1 && F::Goals(nodes, 0, 0, 0, 200.0f, 61, 60).empty() &&
        F::Goals(nodes, 0, 0, 0, 200.0f, 61, 0).size() == 1);

    // Danger: from the setting on above the bot; the middle level of 3 mobs or more, of the ones hostile to its side.
    CHECKF(F::MobLevel({}) == 0 && F::MobLevel({9, 9}) == 0 && F::MobLevel({60, 2, 9}) == 9 && F::MobLevel({8, 5, 6, 7}) == 7);
    CHECKF(!F::Dangerous(8, 5, 4) && F::Dangerous(9, 5, 4) && !F::Dangerous(0, 1, 4) && !F::Dangerous(60, 1, 0));
    nodes[1].mobLevelA = 9;
    CHECKF(F::PickSpot(spots, nodes, any, 0, {5, false, 4})->node == 2); // too strong for it
    CHECKF(F::PickSpot(spots, nodes, any, 0, {6, false, 4})->node == 1); // not for a level more
    CHECKF(F::PickSpot(spots, nodes, any, 0, {5, true, 4})->node == 1);  // they leave the Horde alone
    CHECKF(F::PickSpot(spots, nodes, any, 0, {5, false, 0})->node == 1); // off
    nodes[2].mobLevelA = 9;
    CHECKF(!F::PickSpot(spots, nodes, any, 0, {5, false, 4}));
    // The ring: 3 mobs 80 yd out are not seen at 60 (0 = as before), but at 100.
    CHECKF(F::DangerRingYd(0) == 60.0f && F::DangerRingYd(-5) == 60.0f && F::DangerRingYd(100) == 100.0f);
    {
        auto const level = [&nodes](float ringYd)
        {
            std::vector<uint32_t> levels;
            for (float const at : {80.0f, 85.0f, 100.0f, 101.0f})
                if (F::InDangerRing(nodes[1], nodes[1].x + at, nodes[1].y, ringYd))
                    levels.push_back(18);
            return F::MobLevel(levels);
        };
        CHECKF(level(F::DangerRingYd(0)) == 0 && level(F::DangerRingYd(100)) == 18);
        CHECKF(!F::Dangerous(level(60.0f), 5, 4) && F::Dangerous(level(100.0f), 5, 4));
    }

    // LivingNearEliteLevels. Sandsorrow Watch: 8 elites of 43 and 2 normal mobs of 42.
    {
        std::vector<F::CampMob> camp(8, F::CampMob{43, true});
        camp.insert(camp.end(), 2, F::CampMob{42, false});
        CHECKF(F::CampLevel(camp, 0) == 43 && F::CampLevel(camp, 12) == 55);
        for (uint32_t const bot : {40u, 45u, 50u, 51u})
            CHECKF(F::Dangerous(F::CampLevel(camp, 12), bot, 4));
        CHECKF(!F::Dangerous(F::CampLevel(camp, 12), 52, 4) && !F::Dangerous(F::CampLevel(camp, 12), 60, 4));
        CHECKF(!F::Dangerous(F::CampLevel(camp, 0), 40, 4) && !F::Dangerous(F::CampLevel(camp, 12), 40, 0));
        // One elite among 4 normal mobs changes nothing, nor do two mobs become a camp.
        std::vector<F::CampMob> const one{{15, false}, {15, true}, {14, false}, {15, false}, {16, false}};
        CHECKF(F::CampLevel(one, 0) == 15 && F::CampLevel(one, 12) == 15);
        CHECKF(F::CampLevel({{43, true}, {43, true}}, 12) == 0 && F::CampLevel({}, 12) == 0);
        // Off: the same as MobLevel, whoever is an elite.
        for (uint32_t n = 0; n < 40; ++n)
        {
            std::vector<F::CampMob> mobs;
            std::vector<uint32_t> levels;
            for (uint32_t i = 0; i < n; ++i)
            {
                levels.push_back(1 + (i * 37 + n * 11) % 60);
                mobs.push_back({levels.back(), i % 3 == 0});
            }
            CHECKF(F::CampLevel(mobs, 0) == F::MobLevel(levels));
        }
    }

    // LivingNearEliteReach. Mok'rash, elite 50, stands alone on the spot: +12 levels and 4 above it, bots up to 58 are too weak.
    {
        F::EliteBy boss{50, 0, 20, true, true};
        F::Node at;
        at.z = 10;
        auto const who = [](uint32_t level, bool horde = false) { return F::Lander{level, horde, 4, true, 12, 1.0f}; };
        CHECKF(F::EliteMayReach(at, 0, 0, 10, 0, 1.0f, boss) && boss.gapYd == 0);
        at.elites = {boss};
        CHECKF(F::TooDangerous(at, who(39)) && F::TooDangerous(at, who(58)) && !F::TooDangerous(at, who(59)));
        CHECKF(F::TooDangerous(at, who(39, true)));
        // Off, or without LivingNearDangerLevels: lands. The log still sees him with the switch off.
        F::Lander off = who(39);
        off.eliteReach = false;
        CHECKF(!F::TooDangerous(at, off) && F::EliteReaches(at, off));
        F::Lander none = who(39);
        none.dangerLevels = 0;
        CHECKF(!F::TooDangerous(at, none) && !F::EliteReaches(at, none));
        CHECKF(!F::TooDangerous(at, {}));
        // He leaves his own side alone.
        at.elites[0].alliance = false;
        CHECKF(!F::TooDangerous(at, who(39)) && F::TooDangerous(at, who(39, true)));
        at.elites[0].alliance = true;

        // The core's reach: 20 yd at his level, a yard more or less a level, never under 5, at most 25 levels, times the rate.
        CHECKF(F::AggroYd(20, 50, 50, 1) == 20 && F::AggroYd(20, 50, 40, 1) == 30 && F::AggroYd(20, 50, 58, 1) == 12);
        CHECKF(F::AggroYd(20, 50, 25, 1) == 45 && F::AggroYd(20, 50, 1, 1) == 45 && F::AggroYd(20, 30, 60, 1) == 5);
        CHECKF(F::AggroYd(3, 30, 60, 1) == 3 && F::AggroYd(20, 50, 40, 2) == 60);
        CHECKF(F::AggroYd(20, 50, 40, 0) == 0 && F::AggroYd(0.5f, 50, 40, 1) == 0);
        // 30 yd off a bot of 40 is just inside, one of 41 just outside; 10 yd of wandering bring him 10 yd nearer.
        CHECKF(F::EliteMayReach(at, 30, 0, 10, 0, 1, boss) && boss.gapYd == 30);
        at.elites = {boss};
        CHECKF(F::TooDangerous(at, who(40)) && !F::TooDangerous(at, who(41)));
        CHECKF(F::EliteMayReach(at, 40, 0, 10, 10, 1, boss) && boss.gapYd == 30);
        CHECKF(F::EliteMayReach(at, 5, 0, 10, 10, 1, boss) && boss.gapYd == 0);
        // Listed from the widest reach there is, and at most 20 yd above or below.
        CHECKF(F::EliteMayReach(at, 45, 0, 10, 0, 1, boss) && !F::EliteMayReach(at, 46, 0, 10, 0, 1, boss));
        CHECKF(F::EliteMayReach(at, 0, 0, 30, 0, 1, boss) && !F::EliteMayReach(at, 0, 0, 31, 0, 1, boss) &&
            !F::EliteMayReach(at, 0, 0, -11, 0, 1, boss));
        CHECKF(!F::EliteMayReach(at, 1, 0, 10, 0, 0, boss) && !F::EliteMayReach(at, 0, 0, 10, 10, 0, boss));
        CHECKF(F::EliteMayReach(at, 0, 0, 10, 0, 1, boss));
        at.elites = {boss};
        F::Lander still = who(39);
        still.aggroRate = 0;
        CHECKF(F::TooDangerous(at, who(39)) && !F::TooDangerous(at, still)); // rate 0: nobody attacks first
        // A world boss is 3 levels above whoever it looks at: 23 yd for a bot of 40 and for one of 10.
        F::EliteBy world{63, 0, 20, true, true, 3};
        CHECKF(F::ReachYd(world, 40, 1) == 23 && F::ReachYd(world, 10, 1) == 23 && F::ReachYd(boss, 40, 1) == 30);
        CHECKF(F::EliteMayReach(at, 23, 0, 10, 0, 1, world) && !F::EliteMayReach(at, 24, 0, 10, 0, 1, world));

        // The pick asks too, and the count is of the spots only this rule refuses.
        nodes[1].mobLevelA = nodes[2].mobLevelA = 0;
        nodes[1].elites = {{50, 0, 20, true, true}};
        CHECKF(F::PickSpot(spots, nodes, any, 0, who(39))->node == 2 && F::PickSpot(spots, nodes, any, 0, who(59))->node == 1);
        for (uint32_t roll = 0; roll < 8; ++roll) // off: the same picks with the same dice
            CHECKF(F::PickSpot(spots, nodes, any, roll, off) == F::PickSpot(spots, nodes, any, roll, {39, false, 4}));
        CHECKF(F::EliteRefused(spots, nodes, any, who(39)) == 1 && F::EliteRefused(spots, nodes, any, who(59)) == 0 &&
            F::EliteRefused(spots, nodes, any, off) == 0);
        CHECKF(F::EliteRefused(spots, nodes, [](F::Node const&) { return false; }, who(39)) == 0);
        nodes[1].mobLevelA = 60; // refused before
        CHECKF(F::EliteRefused(spots, nodes, any, who(39)) == 0);
        nodes[1].mobLevelA = 0;
        nodes[1].elites.clear();
    }

    // The record of a spot: 2 failures of 10 leave it open, the third closes it for an hour; on trial after that one more
    // closes it again. What the caller does not note (the player left, the bot went offline) changes nothing.
    {
        using R = F::SpotRecord;
        nodes[1].mobLevelA = nodes[2].mobLevelA = 0;
        R rec;
        CHECKF(F::PickSpot(spots, nodes, any, 0, {}, &rec)->node == 1 && F::PickSpot(spots, nodes, any, 1, {}, &rec)->node == 2);
        for (int i = 0; i < 8; ++i)
            CHECKF(!rec.Note(1, R::End::Arrived, 50, 1000));
        CHECKF(!rec.Note(1, R::End::Lost, 0, 1000) && !rec.Note(1, R::End::Died, 0, 1000));
        CHECKF(rec.StateOf(1) == R::State::Open && rec.Failures(1) == 2);
        CHECKF(rec.Text(1) == "died=1 lost=1 expired=0 of=10 walkSec=50");
        CHECKF(F::PickSpot(spots, nodes, any, 0, {}, &rec)->node == 1);
        CHECKF(rec.Note(1, R::End::Expired, 0, 2000) && rec.StateOf(1) == R::State::Closed && rec.Failures(1) == 3);
        for (uint32_t roll = 0; roll < 4; ++roll)
            CHECKF(F::PickSpot(spots, nodes, any, roll, {}, &rec)->node == 2);
        CHECKF(F::PickSpot(spots, nodes, any, 0, {})->node == 1); // the record off: as before
        CHECKF(rec.Reopen(2000 + R::kCloseMs - 1).empty());
        CHECKF(rec.Reopen(2000 + R::kCloseMs) == std::vector<uint32_t>{1} && rec.StateOf(1) == R::State::Open);
        CHECKF(!rec.Note(1, R::End::Arrived, 50, 9000000));
        CHECKF(rec.Note(1, R::End::Lost, 0, 9000000) && rec.StateOf(1) == R::State::Closed);

        // All closed: the one that failed least, never nothing. But the danger rule still refuses, and so does the zone.
        for (int i = 0; i < 5; ++i)
            rec.Note(2, R::End::Lost, 0, 9000000);
        CHECKF(rec.Failures(2) == 5 && F::PickSpot(spots, nodes, any, 1, {}, &rec)->node == 1);
        nodes[1].mobLevelA = 9;
        CHECKF(F::PickSpot(spots, nodes, any, 1, {5, false, 4}, &rec)->node == 2);
        nodes[2].mobLevelA = 9;
        CHECKF(!F::PickSpot(spots, nodes, any, 1, {5, false, 4}, &rec));
        CHECKF(!F::PickSpot(spots, nodes, [](F::Node const&) { return false; }, 1, {}, &rec));
        nodes[1].mobLevelA = nodes[2].mobLevelA = 0;

        // Old failures drop out of the last 10.
        rec.Clear();
        rec.Note(1, R::End::Lost, 0, 0);
        rec.Note(1, R::End::Lost, 0, 0);
        for (int i = 0; i < 9; ++i)
            rec.Note(1, R::End::Arrived, 50, 0);
        CHECKF(rec.Failures(1) == 1 && !rec.Note(1, R::End::Lost, 0, 0) && rec.StateOf(1) == R::State::Open);

        // Slow: at least 5 walks with a middle one over 120 s; taken only when no other spot fits, before a closed one.
        rec.Clear();
        for (int i = 0; i < 4; ++i)
            rec.Note(1, R::End::Arrived, 200, 0);
        CHECKF(rec.StateOf(1) == R::State::Open);
        rec.Note(1, R::End::Arrived, 121, 0);
        CHECKF(rec.StateOf(1) == R::State::Slow && F::StateName(rec.StateOf(1)) == std::string("slow"));
        for (uint32_t roll = 0; roll < 4; ++roll)
            CHECKF(F::PickSpot(spots, nodes, any, roll, {}, &rec)->node == 2);
        for (int i = 0; i < 3; ++i)
            rec.Note(2, R::End::Lost, 0, 0);
        CHECKF(rec.StateOf(2) == R::State::Closed && F::PickSpot(spots, nodes, any, 1, {}, &rec)->node == 1);
        rec.Clear();
        for (int i = 0; i < 5; ++i)
            rec.Note(1, R::End::Arrived, 120, 0);
        CHECKF(rec.StateOf(1) == R::State::Open);
    }
    nodes[1].mobLevelA = nodes[2].mobLevelA = 0;
    nodes[2].z = 0;

    auto player = [](uint32_t guid, uint32_t zone, uint32_t shortBy)
    { D::NearPlayer p; p.guid = guid; p.zone = zone; p.shortBy = shortBy; return p; };
    // The anchor yields only while a real player is short.
    std::vector<D::NearPlayer> players = {player(7, 12, 2), player(0, 40, 5)};
    F::AnchorYields(players);
    CHECKF(players[0].shortBy == 2 && players[1].shortBy == 0);
    players = {player(7, 12, 0), player(0, 40, 5)};
    F::AnchorYields(players);
    CHECKF(players[1].shortBy == 5);
    // So do the other listed anchors; among anchors alone nobody yields.
    uint32_t const second = TortoiseBots::TestAnchor::DirectorId(1);
    players = {player(0, 40, 5), player(second, 12, 3), player(7, 12, 2)};
    F::AnchorYields(players);
    CHECKF(players[0].shortBy == 0 && players[1].shortBy == 0 && players[2].shortBy == 2);
    players = {player(0, 40, 5), player(second, 12, 3), player(7, 12, 0)};
    F::AnchorYields(players);
    CHECKF(players[0].shortBy == 5 && players[1].shortBy == 3);

    // Horde never fits; the longest parked go first; the plan stops at the shortage, and at the budget.
    auto fits = [](D::NearPlayer const&, uint32_t level, bool horde) { return !horde && level < 20; };
    std::vector<F::Donor> donors = {{1, 10, false, 100}, {2, 10, true, 900}, {3, 10, false, 500}, {4, 60, false, 800},
        {5, 11, false, 300}};
    auto spotYes = [](size_t, F::Donor const&) { return 1; };
    players = {player(7, 12, 2)};
    F::WakePlan plan = F::PlanWakes(players, donors, fits, spotYes, 9);
    CHECKF(plan.moves.size() == 2 && plan.moves[0].guid == 3 && plan.moves[1].guid == 5);
    CHECKF(F::PlanWakes(players, donors, fits, spotYes, 1).moves.size() == 1);
    CHECKF(F::PlanWakes({player(7, 12, 0)}, donors, fits, spotYes, 9).moves.empty());
    // One bot serves one player.
    plan = F::PlanWakes({player(7, 12, 1), player(8, 12, 5)}, donors, fits, spotYes, 9);
    CHECKF(plan.moves.size() == 3 && plan.moves[0].playerIndex == 1);
    plan = F::PlanWakes(players, donors, fits, [](size_t, F::Donor const&) { return -1; }, 9);
    CHECKF(plan.moves.empty() && plan.noGoal == 1 && !plan.noSpot);
    plan = F::PlanWakes(players, donors, fits, [](size_t, F::Donor const& d) { return d.guid == 3 ? 0 : 1; }, 9);
    CHECKF(plan.moves.size() == 2 && plan.moves[0].guid == 5 && plan.noSpot == 1);

    // A place takes no more than its room, players at one place share it, and what it leaves goes to the next place.
    {
        std::vector<F::Donor> ten;
        for (uint32_t guid = 1; guid <= 20; ++guid)
            ten.push_back({guid, 10, false, 100});
        std::vector<D::NearPlayer> const at = {player(7, 12, 50), player(8, 12, 40), player(9, 12, 3)};
        auto const countOf = [&](F::WakeRoom const& room)
        {
            std::vector<uint32_t> got(3);
            for (F::WakeMove const& move : F::PlanWakes(at, ten, fits, spotYes, 10, room).moves)
                ++got[move.playerIndex];
            return got;
        };
        CHECKF((countOf({}) == std::vector<uint32_t>{10, 0, 0}));
        CHECKF((countOf({{0, 1, 2}, {{0, 6}, {1, 1}, {2, 6}}}) == std::vector<uint32_t>{6, 1, 3}));
        CHECKF((countOf({{0, 0, 2}, {{0, 6}, {2, 6}}}) == std::vector<uint32_t>{6, 0, 3}));
    }

    // LivingNearCityMin 0: the wake plan is move for move the one LivingNearMin/Max alone gives, in a capital too.
    // Set, only the capital's share grows.
    {
        std::vector<F::Donor> many;
        for (uint32_t guid = 1; guid <= 200; ++guid)
            many.push_back({guid, 10 + guid % 12, guid % 5 == 0, guid * 7 % 100});
        auto const isCapital = [](uint32_t zone) { return zone == 1519; };
        D::NearBand const village{12, 15};
        auto const planWith = [&](std::function<D::NearBand(uint32_t zone)> const& bandOf, uint32_t inCity, uint32_t budget)
        {
            std::vector<D::NearPlayer> at = {player(7, 1519, D::NearShort(inCity, 0, bandOf(1519))),
                player(8, 12, D::NearShort(9, 0, bandOf(12)))};
            std::vector<std::pair<uint32_t, size_t>> moves;
            F::WakePlan const wakes = F::PlanWakes(at, many, fits, spotYes, budget);
            for (F::WakeMove const& move : wakes.moves)
                moves.push_back({move.guid, move.playerIndex});
            return moves;
        };
        auto const before = [&](uint32_t) { return village; };
        D::CityCrowd const off = D::ReadCityCrowd(0, 110, "1519", isCapital);
        auto const withOff = [&](uint32_t zone) { return D::BandFor(zone, isCapital(zone), village, off); };
        for (uint32_t inCity : {0u, 5u, 10u, 11u, 12u, 15u, 40u})
            for (uint32_t budget : {0u, 1u, 10u, 200u})
                CHECKF(planWith(withOff, inCity, budget) == planWith(before, inCity, budget));
        CHECKF(planWith(before, 5, 200).size() == 7 + 3);
        D::CityCrowd const on = D::ReadCityCrowd(100, 110, "1519", isCapital);
        auto const withOn = [&](uint32_t zone) { return D::BandFor(zone, isCapital(zone), village, on); };
        auto const moves = planWith(withOn, 5, 200);
        CHECKF(std::count_if(moves.begin(), moves.end(), [](auto const& m) { return m.second == 0; }) == 95);
        CHECKF(std::count_if(moves.begin(), moves.end(), [](auto const& m) { return m.second == 1; }) == 3);
    }

    // Claims: oldest first; one that cannot land takes no wake and waits, and the rest go on meanwhile.
    {
        using R = F::ClaimQueue::Result;
        F::ClaimQueue claims;
        std::vector<uint32_t> tried;
        auto wake = [&tried](uint32_t guid) { tried.push_back(guid); return guid == 1 ? R::Missed : guid == 9 ? R::Gone : R::Woke; };
        uint32_t now = 0xFFFFFFF0u; // the clock wraps during the wait
        for (uint32_t guid : {1u, 2u, 2u, 3u})
            claims.Add(guid, now);
        CHECKF(claims.Run(now, 1, wake) == 1 && tried == std::vector<uint32_t>({1, 2}));
        tried.clear();
        claims.Add(1, now + 50); // the sweep asks again every tick
        CHECKF(claims.Run(now + 50, 1, wake) == 1 && tried == std::vector<uint32_t>({3}));
        tried.clear();
        claims.Add(1, now + F::kClaimRetryMs - 1);
        CHECKF(claims.Run(now + F::kClaimRetryMs - 1, 1, wake) == 0 && tried.empty());
        claims.Add(1, now + F::kClaimRetryMs);
        claims.Add(9, now + F::kClaimRetryMs);
        claims.Add(4, now + F::kClaimRetryMs);
        CHECKF(claims.Run(now + F::kClaimRetryMs, 1, wake) == 1 && tried == std::vector<uint32_t>({1, 9, 4})); // gone: no try
        // Only misses: the tries stop at the cap, and none counts as a wake.
        tried.clear();
        F::ClaimQueue stuck;
        for (uint32_t guid = 1; guid <= 5; ++guid)
            stuck.Add(guid, 0);
        CHECKF(stuck.Run(0, 1, [&tried](uint32_t guid) { tried.push_back(guid); return R::Missed; }) == 0 &&
            tried.size() == F::kClaimTriesPerTick);
        // LivingFarWakesPerTick: two may land in one tick, one with the default.
        for (uint32_t const most : {F::kWakesPerTick, 2u, F::kMaxWakesPerTick})
        {
            F::ClaimQueue several;
            for (uint32_t guid = 1; guid <= 5; ++guid)
                several.Add(guid, 0);
            CHECKF(several.Run(0, most, [](uint32_t) { return R::Woke; }) == std::min(most, F::kClaimTriesPerTick));
        }
        CHECKF(F::kWakesPerTick == 1 && F::kMaxWakesPerTick >= F::kWakesPerTick);
        // Landed some other way: a new claim need not wait.
        stuck.Forget(1);
        stuck.Add(1, 1);
        tried.clear();
        CHECKF(stuck.Run(1, 9, [&tried](uint32_t guid) { tried.push_back(guid); return R::Woke; }) == F::kClaimTriesPerTick &&
            tried == std::vector<uint32_t>({3, 4}));
    }

    // Why a bot stays awake: the first match, near before all; the conditions last.
    {
        using A = F::Awake;
        std::vector<std::string> const none, routine = {"should travel named::rpg"};
        F::AwakeFacts facts;
        CHECKF(F::AwakeReason(facts, none) == A::Other);
        CHECKF(F::AwakeReason(facts, routine) == A::Stale);
        facts.targetActive = true;
        CHECKF(F::AwakeReason(facts, none) == A::Other && F::AwakeReason(facts, routine) == A::Routine);
        for (char const* order : {"has guild travel order", "has guild order delivery", "should travel named::order focus",
            "should travel named::guild meeting"})
        {
            CHECKF(F::AwakeReason(facts, {"should travel named::rpg", order}) == A::Order);
            CHECKF(F::AwakeReason(F::AwakeFacts(), {order}) == A::Order); // active or not
        }
        CHECKF(!F::IsOrderCondition("should travel named::order") && !F::IsOrderCondition("") &&
            !F::IsOrderCondition("not has guild travel order"));
        // Set from the last to the first, each one hides those after it.
        std::pair<bool F::AwakeFacts::*, A> const flags[] = {{&F::AwakeFacts::forced, A::Forced},
            {&F::AwakeFacts::preparing, A::Preparing}, {&F::AwakeFacts::busy, A::Busy}, {&F::AwakeFacts::hold, A::Hold},
            {&F::AwakeFacts::lease, A::Lease}, {&F::AwakeFacts::owned, A::Owned}, {&F::AwakeFacts::bg, A::Bg},
            {&F::AwakeFacts::group, A::Group}, {&F::AwakeFacts::combat, A::Combat}, {&F::AwakeFacts::dead, A::Dead},
            {&F::AwakeFacts::enRoute, A::EnRoute}};
        for (auto const& flag : flags)
        {
            facts.*flag.first = true;
            CHECKF(F::AwakeReason(facts, {"has guild travel order"}) == flag.second);
        }
        for (F::Always kind : {F::Always::Guild, F::Always::Friend, F::Always::Order})
        {
            facts.always = kind;
            CHECKF(F::AwakeReason(facts, none) == A::Always);
        }
        facts.viewerNear = true;
        CHECKF(F::AwakeReason(facts, none) == A::Near);
    }
    // The always-awake class: empty unless something names the bot.
    CHECKF(F::AlwaysAwake({}) == F::Always::None && F::AlwaysAwake({false, false, true}) == F::Always::Order);
    CHECKF(F::AlwaysAwake({false, true, true}) == F::Always::Friend && F::AlwaysAwake({true, true, true}) == F::Always::Guild);
    {
        // Guild bots (LivingFarGuildAwake): only with the switch, never without a guild, and guild beats order.
        std::unordered_set<uint32_t> const guilds = {0, 7};
        CHECKF(F::GuildAwake(true, 7, guilds) && !F::GuildAwake(true, 8, guilds) && !F::GuildAwake(true, 7, {}));
        CHECKF(!F::GuildAwake(true, 0, guilds) && !F::GuildAwake(false, 7, guilds));
        for (bool const order : {false, true})
        {
            F::AlwaysFacts facts;
            facts.order = order;
            facts.guild = F::GuildAwake(false, 7, guilds);
            CHECKF(F::AlwaysAwake(facts) == (order ? F::Always::Order : F::Always::None)); // 0: as before
            facts.guild = F::GuildAwake(true, 7, guilds);
            CHECKF(F::AlwaysAwake(facts) == F::Always::Guild);
        }
    }

    // What the travel target may say about a park, for both values of LivingFarRepark.
    {
        using O = TortoiseBots::Overrides::Owner;
        auto lets = [](bool repark, bool conditions, bool forced, std::optional<O> owner)
        { F::TargetFacts t; t.conditions = conditions; t.forced = forced; t.owner = owner;
            return F::TargetLetsPark(repark, t); };
        std::optional<O> const nobody;
        // 0: a condition always keeps the bot, a forced target only without a record.
        CHECKF(lets(false, false, false, nobody));
        CHECKF(!lets(false, true, false, nobody) && !lets(false, false, true, nobody));
        for (O owner : {O::Unstuck, O::Routine})
            CHECKF(lets(false, false, true, owner) && !lets(false, true, true, owner));
        for (O owner : {O::Director, O::Go, O::WalkTest, O::Cmd, O::Downtime})
            CHECKF(!lets(false, false, false, owner) && !lets(false, true, true, owner));
        // 1: quest, grind, a leftover order, a meeting (all conditions) and a forced target nobody owns all park.
        CHECKF(lets(true, false, false, nobody) && lets(true, true, false, nobody) &&
            lets(true, false, true, nobody) && lets(true, true, true, nobody));
        for (O owner : {O::Go, O::Unstuck, O::Routine})
            CHECKF(lets(true, true, true, owner) && lets(true, false, false, owner));
        for (O owner : {O::Director, O::WalkTest, O::Cmd, O::Downtime})
            CHECKF(!lets(true, false, false, owner) && !lets(true, true, true, owner));
    }
    // A bounce: parked within 5 minutes of the wake, also when the clock wraps between them.
    CHECKF(F::Bounced(1000, 1000) && F::Bounced(1000, 1000 + F::kBounceMs - 1) && !F::Bounced(1000, 1000 + F::kBounceMs));
    CHECKF(F::Bounced(0xFFFFFFF0u, 100) && !F::Bounced(0xFFFFFFF0u, F::kBounceMs));

    // The line shows the last whole pass; one cut off by the switch is never shown.
    F::PassTally tally;
    tally.running.Parked();
    tally.running.Stays(F::Awake::Near);
    CHECKF(tally.last.scanned == 0);
    tally.Close();
    CHECKF(tally.last.scanned == 2 && tally.last.parks == 1 && tally.running.scanned == 0);
    tally.running.Stays(F::Awake::Stale);
    tally.Stop();
    CHECKF(tally.last.scanned == 0 && tally.running.scanned == 0);
    tally.running.Stays(F::Awake::Stale); // on again, from the middle of the pool
    tally.Close();
    CHECKF(tally.last.scanned == 0);
    tally.running.Parked();
    for (F::Awake reason : {F::Awake::Near, F::Awake::Near, F::Awake::Routine, F::Awake::Other})
        tally.running.Stays(reason);
    tally.running.Stays(F::Awake::Always, F::Always::Order);
    tally.Close();
    uint32_t sum = tally.last.parks;
    for (uint32_t n : tally.last.awake)
        sum += n;
    CHECKF(tally.last.scanned == 6 && sum == 6);

    F::Counts counts;
    counts.parks = 3;
    counts.bounce = 1;
    // The viewer it was woken for has left, or not; none stood on its map; woken too long ago.
    {
        std::vector<F::Viewer> const then = {{0, 1000, 0}, {0, 50, 0}, {1, 0, 0}};
        std::optional<F::Viewer> const seen = F::NearestViewer(then, 0, 0, 0);
        CHECKF(seen && seen->x == 50.0f);
        CHECKF(!F::NearestViewer(then, 2, 0, 0));
        CHECKF(!F::BouncedMoved(0, 1000, seen, then));
        CHECKF(!F::BouncedMoved(0, 1000, seen, {{0, 450, 0}}));
        CHECKF(F::BouncedMoved(0, 1000, seen, {{0, 451, 0}, {1, 50, 0}}));
        CHECKF(!F::BouncedMoved(0, F::kBounceMs, seen, {}));
        CHECKF(!F::BouncedMoved(0, 1000, std::nullopt, {}));
    }
    counts.Woke(1500);
    counts.Woke(500);
    counts.Sight({4, 1, 0, 3}, 2500);
    counts.Sight({1, 0, 2, 0}, 900);
    counts.eliteRefused = 7;
    counts.closedTaken = 5;
    counts.closedEarly = 2;
    counts.eliteDropped = 6;
    counts.nearMiss = 8;
    std::string const line = F::Line(180, 320, 95, counts, tally.last, {7, 1, 2, 3}, 4);
    std::printf("%s\n", line.c_str());
    CHECKF(line == "flash lit=180 parked=320 parks=3 wakes=2 wakeMs=2.0 wakeMaxMs=1.5 heldMaxSec=95 noSpot=0 noGoal=0 "
        "donors=0 noPaper=0 refused=0 orphans=0 dropped=0 bounce=1 bounceMoved=0 scanned=6 passParks=1 awake=near:2,always:1,enRoute:0,dead:0,combat:0,"
        "group:0,bg:0,owned:0,lease:0,hold:0,busy:0,preparing:0,forced:0,order:0,routine:1,stale:0,other:1 "
        "always=guild:0,friend:0,order:1 woken=7 "
        "wokenHeld=director:1,go:2,enRoute:3 stay=4 nearRefused=seen:5,taxi:1,stacked:2,cap:3 sightMaxMs=2.5 "
        "eliteRefused=7 closedTaken=5 closedEarly=2 eliteDropped=6 nearMiss=8");
    // Nothing is cut off, however big the numbers.
    F::Counts big;
    big.parks = big.wakes = big.noSpot = big.noGoal = big.donors = big.noPaper = big.refused = big.orphans = big.dropped =
        big.bounce = big.bounceMoved = big.eliteRefused = big.closedTaken = big.closedEarly = big.eliteDropped = big.nearMiss = ~0u;
    big.wakeUs = big.wakeMaxUs = big.sightMaxUs = ~0ull;
    big.sight = {~0u, ~0u, ~0u, ~0u};
    std::string const full = F::Line(~0u, ~0u, ~0u, big, tally.last, {~0u, ~0u, ~0u, ~0u}, ~0u);
    CHECKF(full.find(" dropped=4294967295 bounce=4294967295 bounceMoved=4294967295 scanned=6 ") != std::string::npos &&
        full.find(",enRoute:4294967295 stay=4294967295", full.find("wokenHeld=")) != std::string::npos &&
        full.find(" nearRefused=seen:4294967295,taxi:4294967295,stacked:4294967295,cap:4294967295 sightMaxMs=18446744073709552.0 "
            "eliteRefused=4294967295 closedTaken=4294967295 closedEarly=4294967295 eliteDropped=4294967295 nearMiss=4294967295") !=
            std::string::npos);

    // LivingNearSightYd. A player at (0,0) on the ground; spots at 100 and 200 yd (nearer than 300) and at 400.
    {
        using P = F::Point;
        std::vector<F::Node> town(3);
        for (size_t i = 0; i < 3; ++i)
            town[i].x = i == 2 ? 400.0f : 100.0f * (i + 1), town[i].zone = 12, town[i].usable = true;
        town[0].from = {{1, 100.0f}};
        town[1].from = {{2, 200.0f}};
        std::vector<F::Viewer> const one = {{0, 0, 0}};
        auto const near60 = [&](std::vector<F::Viewer> const& v)
        { return F::HiddenSpots(town, {0}, v, 0, 0, 0, 60.0f); };
        auto const walled = [](P const&, P const&) { return false; };
        auto const unclipped = [](P const&, P const& to) { return to; };
        auto const unused = [](uint32_t) { return false; };
        auto const land = [&](std::vector<F::Spot> const& s, F::SightCheck* sight, uint32_t roll)
        { return F::PickSpot(s, town, any, roll, {}, nullptr, sight); };

        // Off: the spots of today, and nothing nearer.
        std::vector<F::Spot> const today = F::HiddenSpots(town, {0}, one, 0, 0, 0, 300.0f);
        CHECKF(today.size() == 1 && land(today, nullptr, 0)->node == 2);
        CHECKF(F::SightText(nullptr, nullptr, town, 77) == " inside=0 viewYd=- rays=0 sightUs=0 at=- viewers=-");

        // On, a wall in every line: the nearest spot; 17 lines find the 18 eyes, 18 x 3 check it, for each spot looked at.
        std::vector<F::Spot> const all = near60(one);
        CHECKF(all.size() == 3);
        {
            F::SightCheck sight(one, 300.0f, walled, unclipped, unused);
            F::Spot const* const spot = land(all, &sight, 0);
            CHECKF(spot && spot->node == 0 && sight.Lines() == 17 + 2 * 54 && sight.Refused().seen == 0);
            CHECKF(F::SightText(&sight, spot, town, 88) ==
                " inside=1 viewYd=100 rays=125 sightUs=88 at=100.00,0.00,0.00 viewers=0.00,0.00,0.00");
            CHECKF(F::SightText(&sight, &all[2], town, 88) == " inside=0 viewYd=- rays=125 sightUs=88 at=- viewers=-");
        }
        // Nothing in the way (hills and missing tiles read the same): only the far spot, which needs no check.
        {
            F::SightCheck sight(one, 300.0f, [](P const&, P const&) { return true; }, unclipped, unused);
            CHECKF(land(all, &sight, 5)->node == 2);
            CHECKF(sight.Refused().seen == 2 && sight.Lines() == 17 + 2); // stops at the first clear line
            std::vector<F::Spot> const inside(all.begin(), all.begin() + 2);
            CHECKF(!land(inside, &sight, 0)); // no far spot either: none
        }
        // One clear line of the 54 is enough: only the head, only from the raised camera behind the player.
        {
            F::SightCheck sight(one, 300.0f, [](P const& eye, P const& to)
                { return to.x == 100.0f && to.z == 2.0f && eye.x < -14.0f && eye.z == 8.0f; }, unclipped, unused);
            CHECKF(land(all, &sight, 0)->node == 1 && sight.Refused().seen == 1);
        }
        // Two players, and only the one farther from the spot sees it.
        {
            std::vector<F::Viewer> const two = {{0, 0, 0}, {0, 100, 250}};
            F::SightCheck sight(two, 300.0f, [](P const& eye, P const& to) { return eye.y > 200.0f && to.x == 100.0f; },
                unclipped, unused);
            CHECKF(!sight.Unseen(0, town[0]) && sight.Refused().seen == 1);
            CHECKF(sight.Points(town[0]) == " at=100.00,0.00,0.00 viewers=0.00,0.00,0.00;100.00,250.00,0.00");
        }
        // A player one floor up counts as near, and looks from up there.
        {
            std::vector<F::Viewer> const up = {{0, 0, 0, 30.0f}};
            F::SightCheck sight(up, 300.0f, [](P const& eye, P const&) { return eye.z >= 32.0f; }, unclipped, unused);
            CHECKF(sight.Needed(all[0]) && !sight.Unseen(0, town[0]));
        }
        // On another map, or 300 yd or more off, nobody looks.
        {
            F::SightCheck sight({{1, 0, 0}, {0, 100, 300}}, 300.0f, [](P const&, P const&) { return true; }, unclipped, unused);
            CHECKF(sight.Unseen(0, town[0]) && sight.Lines() == 0);
        }
        // A room 5 yd wide: the camera stays in it, so what can be seen from 15 yd out does not count.
        {
            auto const seenFromOut = [](P const& eye, P const&) { return std::fabs(eye.x) > 5.0f || std::fabs(eye.y) > 5.0f; };
            F::SightCheck room(one, 300.0f, seenFromOut, [](P const& from, P const& to)
                { return P{from.x + (to.x - from.x) * 0.3f, from.y + (to.y - from.y) * 0.3f, to.z}; }, unused);
            F::SightCheck open(one, 300.0f, seenFromOut, unclipped, unused);
            CHECKF(room.Unseen(0, town[0]) && !open.Unseen(0, town[0]));
        }
        // On a taxi or a boat within 300 yd of the spot: only today's spots.
        {
            F::SightCheck sight({{0, 0, 0, 0, true}}, 300.0f, walled, unclipped, unused);
            CHECKF(land(all, &sight, 0)->node == 2 && sight.Refused().taxi == 2 && sight.Lines() == 0);
        }
        // Used less than a minute ago, or someone stands there: the next one.
        {
            F::SightCheck sight(one, 300.0f, walled, unclipped, [](uint32_t node) { return node == 0; });
            CHECKF(land(all, &sight, 0)->node == 1 && sight.Refused().stacked == 1);
        }
        // Out of lines: what was found before, and the far spots.
        {
            std::vector<F::Viewer> crowd;
            for (int i = 0; i < 4; ++i)
                crowd.push_back({0, 0, static_cast<float>(i)});
            F::SightCheck sight(crowd, 300.0f, walled, unclipped, unused); // 4 x 71 = 284 for the first, 216 for the next
            CHECKF(land(all, &sight, 0)->node == 0 && sight.Refused().cap == 1 && sight.Lines() == F::SightCheck::kMaxSightLines);
            CHECKF(land(all, &sight, 0)->node == 2); // nothing left at all
        }
        // The other rules come first and cost no lines.
        {
            F::SightCheck sight(one, 300.0f, walled, unclipped, unused);
            F::Lander const horde{5, true, 4};
            CHECKF(F::PickSpot(all, town, [](F::Node const&) { return false; }, 0, horde, nullptr, &sight) == nullptr);
            CHECKF(sight.Lines() == 0);
        }
    }
    // LivingNearGuardYd: the player at 0,0. Goal 0 is closed to the Horde, goal 1 is clear. Spot 2 leads to goal 0 only, spot 4
    // to goal 1 through node 3, spot 6 to goal 1 through node 5, which is closed to the Horde.
    {
        std::vector<F::Node> town(7);
        auto at = [&town](size_t i, float x, float y) { town[i].x = x; town[i].y = y; town[i].zone = 10; town[i].usable = true; };
        at(0, 100, 0);
        at(1, 0, 100);
        at(2, 400, 0);
        at(3, 0, 250);
        at(4, 0, 450);
        at(5, -200, 150);
        at(6, -400, 150);
        town[0].from = {{2, 300.0f}};
        town[1].from = {{3, 150.0f}, {5, 210.0f}};
        town[3].from = {{4, 200.0f}};
        town[5].from = {{6, 200.0f}};
        std::vector<F::Viewer> const eyes = {{0, 0, 0}};
        auto view = [&](F::Side side) { return F::ViewFor(town, eyes, 0, 0, 0, 0, 200.0f, 300.0f, 0, side); };
        auto nodesOf = [](std::vector<F::Spot> const& list)
        {
            std::vector<uint32_t> out;
            for (F::Spot const& s : list)
                out.push_back(s.node);
            std::sort(out.begin(), out.end());
            return out;
        };
        using Ids = std::vector<uint32_t>;
        // No marks (the setting at 0): every side sees what nobody's side sees, and that is Goals and HiddenSpots as they were.
        for (F::Side const side : {F::Side::Alliance, F::Side::Horde, F::Side::Any})
        {
            F::SideView const v = view(side);
            CHECKF(v.goals == F::Goals(town, 0, 0, 0, 200.0f) && !v.guarded);
            CHECKF(nodesOf(v.spots) == nodesOf(F::HiddenSpots(town, v.goals, eyes, 0, 0, 0, 300.0f)));
            CHECKF(nodesOf(v.spots) == Ids({2, 4, 6}));
        }
        town[0].closedH = town[5].closedH = true;
        // One goal closed, one clear: the clear one, from the spot whose way there is clear. The other side is not touched.
        F::SideView horde = view(F::Side::Horde);
        CHECKF(horde.goals == Ids({1}) && nodesOf(horde.spots) == Ids({4}) && horde.spots[0].goal == 1 && !horde.guarded);
        CHECKF(nodesOf(view(F::Side::Alliance).spots) == Ids({2, 4, 6}) && nodesOf(view(F::Side::Any).spots) == Ids({2, 4, 6}));
        // A closed goal handed in by mistake is no way in either.
        CHECKF(nodesOf(F::HiddenSpots(town, {0, 1}, eyes, 0, 0, 0, 300.0f, 0, 0, false, {}, F::Side::Horde)) == Ids({4}));
        // The landing spot itself closed: a goal, but no normal spot, and guards are the reason.
        town[4].closedH = true;
        horde = view(F::Side::Horde);
        CHECKF(horde.goals == Ids({1}) && horde.spots.empty() && horde.guarded);
        town[4].closedH = false;
        // Every goal closed: no goal, through guards. Without any node in reach it is not the guards.
        town[1].closedH = true;
        horde = view(F::Side::Horde);
        CHECKF(horde.goals.empty() && horde.spots.empty() && horde.guarded);
        CHECKF(F::ViewFor(town, eyes, 0, 5000, 0, 0, 200.0f, 300.0f, 0, F::Side::Horde).goals.empty() &&
            !F::ViewFor(town, eyes, 0, 5000, 0, 0, 200.0f, 300.0f, 0, F::Side::Horde).guarded);

        // The way between two clear nodes passes a post: that link is not used by the side, and still is by the other.
        town[1].closedH = town[5].closedH = town[0].closedH = false;
        town[1].from[0].closedH = true; // 3 -> 1
        CHECKF(nodesOf(view(F::Side::Horde).spots) == Ids({2, 6}) && nodesOf(view(F::Side::Alliance).spots) == Ids({2, 4, 6}));
        town[1].from[0].closedH = false;
        town[0].closedH = town[1].closedH = town[5].closedH = true;

        // The plan's trap: Horde bots parked longest must not end the search for the Alliance ones behind them.
        auto anyone = [](D::NearPlayer const&, uint32_t, bool) { return true; };
        auto spotFor = [&](size_t, F::Donor const& d)
        {
            F::SideView const v = view(F::SideOf(d.horde));
            return v.goals.empty() ? (v.guarded ? -2 : -1) : v.spots.empty() ? 0 : 1;
        };
        std::vector<F::Donor> const queue = {{1, 25, true, 900}, {2, 25, true, 800}, {3, 25, false, 200}, {4, 25, false, 100}};
        F::WakePlan const mixed = F::PlanWakes({player(7, 10, 2)}, queue, anyone, spotFor, 9);
        CHECKF(mixed.moves.size() == 2 && mixed.moves[0].guid == 3 && mixed.moves[1].guid == 4);
        CHECKF(!mixed.noGoal && !mixed.noSpot);
        // Only Horde left: nobody comes.
        CHECKF(F::PlanWakes({player(7, 10, 2)}, {queue[0], queue[1]}, anyone, spotFor, 9).moves.empty());
    }
    // LivingNearNeutralSplit: parked bots by side, the longest parked of that side first.
    {
        using Rule = D::SideWish::Rule;
        std::vector<F::Donor> queue; // 1-20 Horde, parked first; 21-40 Alliance
        for (uint32_t guid = 1; guid <= 40; ++guid)
            queue.push_back({guid, 40, guid <= 20, 1000 - guid});
        auto const anyone = [](D::NearPlayer const&, uint32_t, bool) { return true; };
        using Sides = std::vector<bool>; // tosses: true is Horde
        bool const A = false, H = true;
        auto const toss = [](D::NearPlayer& p, Sides const& sides)
        {
            p.wish.rule = Rule::Split;
            p.wish.tosses.clear();
            for (bool const side : sides)
                p.wish.tosses.push_back({static_cast<uint32_t>(p.wish.tosses.size()) + 1, side});
        };
        auto const picks = [&](Rule rule, bool horde, Sides const& tosses, uint32_t room, uint32_t budget,
            std::function<int(size_t, F::Donor const&)> const& spotFor)
        {
            std::vector<D::NearPlayer> one = {player(7, 12, room)};
            toss(one[0], tosses);
            one[0].wish.rule = rule;
            one[0].wish.horde = horde;
            std::vector<uint32_t> guids;
            for (F::WakeMove const& m : F::PlanWakes(one, queue, anyone, spotFor, budget).moves)
                guids.push_back(m.guid);
            return guids;
        };
        auto const noAlliance = [](size_t, F::Donor const& d) { return d.horde ? 1 : 0; };
        auto const noHorde = [](size_t, F::Donor const& d) { return d.horde ? -2 : 1; };
        using Guids = std::vector<uint32_t>;
        CHECKF(picks(Rule::None, false, {}, 4, 9, spotYes) == Guids({1, 2, 3, 4}));
        CHECKF(picks(Rule::Split, false, {A, H, H, A}, 4, 9, spotYes) == Guids({21, 1, 2, 22})); // exactly the sides tossed
        CHECKF(picks(Rule::Split, false, {A, A, A}, 3, 9, spotYes) == Guids({21, 22, 23}));
        CHECKF(picks(Rule::Split, false, {A, H, H}, 3, 1, spotYes) == Guids({21})); // budget spent: nobody extra
        CHECKF(picks(Rule::Split, false, {A, H, A}, 3, 9, noAlliance) == Guids({1, 2, 3}));
        CHECKF(picks(Rule::Own, true, {}, 2, 9, spotYes) == Guids({1, 2}));
        CHECKF(picks(Rule::Own, true, {}, 2, 9, noHorde).empty());
        CHECKF(picks(Rule::OwnFirst, true, {}, 2, 9, noHorde) == Guids({21, 22}));
        CHECKF(picks(Rule::OwnFirst, true, {}, 22, 99, spotYes).size() == 22);
        CHECKF(picks(Rule::Split, false, {A, H, A}, 3, 9, [](size_t, F::Donor const&) { return -1; }).empty());
        // Both planners over several passes, as BotManager runs them: walking Horde, parked Alliance.
        {
            std::vector<uint32_t> rolls = {0, 99}; // A, H
            size_t rolled = 0;
            D::SideTosses tosses;
            std::vector<F::Donor> parked(queue.begin() + 20, queue.end());
            std::vector<D::NearBot> walking = {{101, 0, 300, 0, 40, true}, {102, 0, 310, 0, 40, true}};
            std::string came; // w: walked, p: landed; then the bot's side
            uint32_t missing = 2;
            size_t asleep = 0; // the wake is planned, but not tried yet
            bool lands = true;
            auto const pass = [&](uint32_t wakeBudget)
            {
                std::vector<D::NearPlayer> one = {player(7, 12, missing)};
                one[0].map = 0;
                one[0].x = one[0].y = 0;
                one[0].wish.rule = Rule::Split;
                tosses.Fill(one, [&] { return rolls[rolled++]; });
                std::vector<std::array<uint32_t, 2>> left(1, {0, 0});
                for (D::NearMove const& move : D::PlanNear(one, walking, 200.0f, anyone, 9, 5000.0f, nullptr, {}, {}, {},
                    [&](size_t, bool horde) { return std::none_of(parked.begin(), parked.end(),
                        [horde](F::Donor const& d) { return d.horde == horde; }); }, &left))
                {
                    tosses.Came(7, move.toss, move.horde);
                    came += move.horde ? "wH " : "wA ";
                    --missing, --one[0].shortBy;
                    walking.erase(std::find_if(walking.begin(), walking.end(),
                        [&](D::NearBot const& b) { return b.guid == move.guid; }));
                }
                one[0].wish.tosses = tosses.Open(7);
                F::WakePlan const plan = F::PlanWakes(one, parked, anyone, spotYes, wakeBudget, {}, {},
                    [&](size_t pi, bool horde) { return left[pi][horde ? 1 : 0] != 0; });
                for (F::WakeMove const& move : plan.moves)
                {
                    if (asleep)
                        continue;
                    if (!lands)
                    {
                        tosses.Failed(7, move.toss);
                        continue;
                    }
                    tosses.Came(7, move.toss, move.horde);
                    came += move.horde ? "pH " : "pA ";
                    --missing;
                    parked.erase(std::find_if(parked.begin(), parked.end(),
                        [&](F::Donor const& d) { return d.guid == move.guid; }));
                }
                return plan.nobody.size();
            };
            pass(0);
            CHECKF(came.empty() && tosses.Open(7).size() == 2); // no wake budget: nobody walks in
            asleep = 1;
            pass(9);
            CHECKF(came.empty() && tosses.Open(7).size() == 2 && !tosses.Open(7)[0].horde); // still the Alliance first
            asleep = 0;
            CHECKF(pass(9) == 0 && came == "pA "); // the Horde toss waits for the walking bot, not for a second Alliance one
            CHECKF(pass(9) == 0 && came == "pA wH " && !missing && rolled == 2);
            CHECKF(tosses.Part() == " toss=7:1/1/0 tossLost=-");
            // A landing that fails: that toss is gone, the next one is for the walking bot.
            rolls = {0, 99, 99};
            rolled = 0;
            missing = 2;
            lands = false;
            came.clear();
            pass(9);
            CHECKF(came.empty() && tosses.Open(7).size() == 1 && tosses.Open(7)[0].horde);
            // The second Horde toss finds nobody of its side any more, walking or parked: the other one comes, and counts as such.
            lands = true;
            pass(9);
            CHECKF(came == "wH pA " && !missing && walking.empty() && tosses.Part() == " toss=7:1/3/1 tossLost=7:1/0");
        }
        // The first player's walks all fail and take the whole budget: the second one's Horde tosses don't wait for good for the
        // Horde bots that could walk to him but are never reached.
        {
            auto const passes = [&](uint32_t budget, bool failing, int count)
            {
                std::vector<D::NearPlayer> two = {player(7, 12, 12), player(8, 12, 2)};
                two[0].map = 0;
                two[1].map = 1;
                two[0].x = two[0].y = two[1].x = two[1].y = 0;
                toss(two[1], {H, H});
                std::vector<D::NearBot> walking;
                for (uint32_t i = 0; i < 12; ++i)
                    walking.push_back({200 + i, 0, 300.0f + i, 0, 40, false});
                walking.push_back({301, 1, 300, 0, 40, true});
                walking.push_back({302, 1, 310, 0, 40, true});
                std::string came;
                for (int i = 0; i < count && two[1].shortBy; ++i)
                {
                    std::vector<std::array<uint32_t, 2>> left(two.size(), {0, 0});
                    uint32_t walked = 0;
                    for (D::NearMove const& move : D::PlanNear(two, walking, 200.0f, anyone, budget, 5000.0f, nullptr, {}, {}, {},
                        [](size_t, bool) { return false; }, &left))
                    {
                        if (move.playerIndex == 0 && failing)
                        {
                            D::WalkFailed(left);
                            continue;
                        }
                        ++walked;
                        --two[move.playerIndex].shortBy;
                        came += move.playerIndex ? "w" : "";
                        walking.erase(std::find_if(walking.begin(), walking.end(),
                            [&](D::NearBot const& b) { return b.guid == move.guid; }));
                    }
                    if (walked >= budget)
                        continue;
                    std::vector<F::Donor> const parked = {{501, 40, false, 900}, {502, 40, false, 800}};
                    F::WakePlan const plan = F::PlanWakes(two, parked, anyone,
                        [](size_t pi, F::Donor const&) { return pi ? 1 : -1; }, budget - walked, {}, {},
                        [&](size_t pi, bool horde) { return left[pi][horde ? 1 : 0] != 0; });
                    for (F::WakeMove const& move : plan.moves)
                    {
                        --two[move.playerIndex].shortBy;
                        came += "p";
                    }
                }
                return came;
            };
            CHECKF(passes(10, true, 1) == "pp");
            CHECKF(passes(30, true, 1) == "ww"); // the budget reaches him: his own side walks in
            CHECKF(passes(10, false, 1).empty()); // walks that work: he waits a pass for his Horde bots, and they come
            CHECKF(passes(10, false, 5) == "ww");
        }
        // Parked bots of both sides fit, but none can land: from the second pass the walking Horde come.
        {
            F::NoLanding none;
            std::vector<D::NearPlayer> one = {player(7, 12, 2)};
            toss(one[0], {A, H, A, H, A});
            std::vector<D::NearBot> const walking = {{101, one[0].map, one[0].x + 300, one[0].y, 40, true},
                {102, one[0].map, one[0].x + 310, one[0].y, 40, true}};
            auto const pass = [&](std::function<int(size_t, F::Donor const&)> const& spotFor, uint32_t budget)
            {
                size_t const walks = D::PlanNear(one, walking, 200.0f, anyone, 9, 5000.0f, nullptr, {}, {}, {},
                    [&](size_t pi, bool) { return none.Holds(one[pi]); }).size();
                std::vector<D::NearPlayer> rest = one;
                rest[0].shortBy -= static_cast<uint32_t>(walks);
                none.Judge(rest, F::PlanWakes(rest, queue, anyone, spotFor, budget));
                return walks;
            };
            auto const spotNo = [](size_t, F::Donor const&) { return 0; };
            CHECKF(pass(spotNo, 0) == 0 && !none.Holds(one[0])); // no budget: nobody was asked
            CHECKF(pass(spotNo, 9) == 0 && none.Holds(one[0]));
            CHECKF(pass(spotNo, 9) == 2 && !none.Holds(one[0])); // full: the next shortage asks the parked ones first again
            CHECKF(pass(spotNo, 9) == 0 && none.Holds(one[0]));
            D::NearPlayer moved = one[0];
            moved.x += 150;
            CHECKF(!none.Holds(moved));
            one[0].shortBy = 5; // the two walking are too few
            CHECKF(pass(spotNo, 9) == 2 && none.Holds(one[0]));
            CHECKF(pass(spotYes, 9) == 2 && !none.Holds(one[0])); // a parked one can land again
            CHECKF(pass(spotYes, 9) == 0);
            none.Set(one[0]);
            none.Judge({}, {}); // logged out
            CHECKF(none.Size() == 0);
            one[0].wish.rule = Rule::None;
            CHECKF(F::PlanWakes(one, queue, anyone, spotNo, 9).nobody.empty());
        }
        // Who does not fit is told once per player, for the count.
        uint32_t unfit = 0;
        F::PlanWakes({player(7, 12, 99)}, queue, [](D::NearPlayer const&, uint32_t, bool horde) { return !horde; }, spotYes, 99, {},
            [&unfit](size_t, F::Donor const& d) { unfit += d.horde; });
        CHECKF(unfit == 20);
    }
    std::printf(g_fail ? "test_far_park_policy: FAILED %d\n" : "test_far_park_policy: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
