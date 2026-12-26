// More bots near a player in a listed town (runtime/TownCrowd.h): the list, the hold, the anchors and who is served first.
// Standalone: cl /std:c++17 /EHsc /I. tools\test_town_crowd.cpp
#include "runtime/FarParkPolicy.h"
#include "runtime/OpenTowns.h"
#include "runtime/TownCrowd.h"

#include <cstdio>
#include <fstream>
#include <sstream>

static int g_fail = 0;
#define CHECKT(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

namespace T = TortoiseBots::TownCrowd;
namespace F = TortoiseBots::FarPark;
namespace D = TortoiseBots::Director;

namespace {

D::NearBand const kVillage{12, 15};
char const* const kList = "Stormwind:1519:8:A; Goldshire:87:2:A; Booty Bay:35:3; Brill:159+2118+2119:2:H; Lakeshire:69:2.5:A; "
    "Sentinel Hill:108:1.5:A; Barrens:17:2; Ratchet:392:1";

bool Known(uint32_t id) { return id < 6000; }
T::List Read(std::string const& text) { return T::ReadList(text, Known); }
bool Is(D::NearBand band, uint32_t min, uint32_t max) { return band.min == min && band.max == max; }

// The band somewhere, with no hold.
D::NearBand At(T::List const& list, uint32_t area, uint32_t zone, bool flying = false)
{
    T::Hold none;
    return T::TownFor(list, {area, zone, 0, 0, 0, flying}, none, 0).Band(kVillage);
}

D::NearPlayer Short(uint32_t guid, uint32_t shortBy, uint32_t ofMin)
{
    D::NearPlayer p;
    p.guid = guid;
    p.shortBy = shortBy;
    p.ofMin = ofMin;
    return p;
}

} // namespace

int main()
{
    // The list.
    {
        T::List const list = Read(kList);
        CHECKT(list.on && list.towns.size() == 8 && list.leftOut.empty() && list.byId.size() == 10);
        CHECKT(Is(At(list, 35, 33), 36, 45) && Is(At(list, 122, 33), 12, 15)); // Booty Bay, the rest of its zone
        CHECKT(Is(At(list, 1519, 1519), 96, 120) && Is(At(list, 5148, 1519), 96, 120)); // every district
        CHECKT(Is(At(list, 392, 17), 12, 15) && Is(At(list, 380, 17), 24, 30)); // the area's entry beats its zone's
        for (uint32_t const area : {159u, 2118u, 2119u})
            CHECKT(Is(At(list, area, 85), 24, 30));
        CHECKT(Is(At(list, 69, 44), 30, 38) && Is(At(list, 108, 40), 18, 23)); // half a bot goes up
        CHECKT(Is(At(list, 1637, 1637), 12, 15)); // a capital that is not listed
        CHECKT(Is(At(list, 1519, 1519, true), 12, 15)); // on a flight path
        CHECKT(Is(At(list, 0, 0), 12, 15));
        CHECKT(list.Find(35)->side == T::HubSide::Neutral && list.Find(87)->side == T::HubSide::Alliance &&
            list.Find(2119)->side == T::HubSide::Horde);
        CHECKT(Is(T::Times(kVillage, 20), 200, 200) && Is(T::Times({100, 110}, 1.9), 190, 200) && Is(T::Times(kVillage, 0), 0, 0));
        CHECKT(Is(T::Times({200, 200}, 1), 200, 200) && Is(T::Times({1, 1}, 0.4), 0, 0) && Is(T::Times({1, 1}, 0.5), 1, 1));
    }
    // Empty: off. Anything written in it: on, also when nothing in it is usable.
    for (char const* const text : {"", "  ", "\"\"", " ; ;"})
        CHECKT(!Read(text).on && Read(text).towns.empty() && Read(text).leftOut.empty());
    CHECKT(Read("nonsense").on && Read("nonsense").towns.empty() && Read("nonsense").leftOut.size() == 1);
    // Bad entries are left out and named, the good ones count.
    {
        T::List const list = Read("\"A::2; B:3x:2; C:0:2; D:9999:2; E:40:-1; F:40:20.1; G:40:two; H:40:2:X; :40:2; I:40:2:A:1; "
            "J:40; K:40:; L:41+:2; M:87:2; N:87:3; O:35+87:4; P:35:1.25;\"");
        CHECKT(list.towns.size() == 2 && list.leftOut.size() == 15);
        CHECKT(list.Find(87)->name == "M" && list.Find(35)->name == "P" && list.Find(35)->multiplier == 1.25);
        CHECKT(!list.Find(40) && !list.Find(41)); // nothing of a bad entry counts
        CHECKT(list.leftOut[0] == "A::2 (bad id)" && list.leftOut[3] == "D:9999:2 (no area 9999)");
        CHECKT(list.leftOut[13] == "N:87:3 (id 87 is already in M)");
    }
    CHECKT(T::ReadMultiplier("0") == 0 && T::ReadMultiplier("20") == 20 && T::ReadMultiplier(".5") == 0.5 &&
        T::ReadMultiplier("2.") == 2 && T::ReadMultiplier(".") < 0 && T::ReadMultiplier("") < 0 &&
        T::ReadMultiplier("1.2.3") < 0 && T::ReadMultiplier("1,5") < 0 && T::ReadMultiplier("1e1") < 0);
    // The starting list in the sample conf: no entry is left out (the ids themselves are the server's to check).
    {
        std::ifstream conf("conf/tortoise_bots.conf.dist");
        std::stringstream all;
        all << conf.rdbuf();
        std::string const text = all.str(), key = "# AiPlayerbot.LivingNearTowns = \"Stormwind";
        size_t const at = text.find(key);
        CHECKT(at != std::string::npos);
        if (at != std::string::npos)
        {
            size_t const from = text.find('"', at);
            std::string const entries = text.substr(from, text.find('"', from + 1) + 1 - from);
            T::List const list = Read(entries);
            size_t const written = static_cast<size_t>(std::count(entries.begin(), entries.end(), ';')) + 1;
            CHECKT(written > 100 && list.towns.size() == written && list.leftOut.empty());
        }
    }

    // The hold: from where the player was last inside, not from the town's middle.
    {
        T::List const list = Read(kList);
        T::Hold hold;
        auto const go = [&](uint32_t area, uint32_t zone, uint32_t map, float x, bool flying = false, float yd = 200)
            { return T::TownFor(list, {area, zone, map, x, 0, flying}, hold, yd); };
        auto const inBay = [&]() { hold = T::Hold(); go(35, 33, 0, 0); go(35, 33, 0, 100); };
        inBay();
        T::Answer answer = go(122, 33, 0, 299);
        CHECKT(answer.held && Is(answer.Band(kVillage), 36, 45));
        CHECKT(go(122, 33, 0, 300).held); // walking about outside does not move the point
        CHECKT(!go(122, 33, 0, 301).town && !go(122, 33, 0, 299).town); // ended: only the town itself starts it again
        CHECKT(!go(35, 33, 0, 100).held && go(35, 33, 0, 100).town);
        // Another listed town takes over, also one at x1; then that one is held.
        inBay();
        CHECKT(Is(go(392, 17, 0, 150).Band(kVillage), 12, 15) && !go(392, 17, 0, 150).held);
        CHECKT(go(1, 1, 0, 160).held && go(1, 1, 0, 160).town->name == "Ratchet");
        // A flight path, another map, no hold set.
        inBay();
        CHECKT(!go(122, 33, 0, 150, true).town && !go(122, 33, 0, 150).town);
        inBay();
        CHECKT(!go(1, 1, 1, 150).town && !go(122, 33, 0, 150).town);
        inBay();
        CHECKT(!go(122, 33, 0, 101, false, 0).town);
        // A changed number counts during the hold, and so does a town that is gone.
        inBay();
        CHECKT(Is(T::TownFor(Read("Booty Bay:35:1"), {122, 33, 0, 150, 0, false}, hold, 200).Band(kVillage), 12, 15) && hold.id);
        CHECKT(!T::TownFor(Read("Stormwind:1519:8"), {122, 33, 0, 150, 0, false}, hold, 200).town && !hold.id);
    }

    // The anchors.
    {
        std::vector<std::string> const names = {"Stormwind", "BootyBay", "Razor_Hill"};
        CHECKT(!T::ReadAnchors("", names).Has("Stormwind"));
        T::Anchors const some = T::ReadAnchors("\"Stormwind, BootyBay,Nowhere\"", names);
        CHECKT(some.Has("Stormwind") && some.Has("BootyBay") && !some.Has("Razor_Hill") && some.unknown == "Nowhere");
        CHECKT(T::ReadAnchors("all", names).Has("Razor_Hill") && T::ReadAnchors("all", {}).Has(""));
        CHECKT(T::AnchorsText(some).find("BootyBay,Stormwind (") == 0 && T::AnchorsText(T::Anchors()).find("none (") == 0);
    }

    // Who is first: by the share missing with a list, by the number without.
    CHECKT(D::ServedFirst(Short(1, 12, 12), Short(2, 20, 120)) && !D::ServedFirst(Short(2, 20, 120), Short(1, 12, 12)));
    CHECKT(D::ServedFirst(Short(2, 20, 0), Short(1, 12, 0)) && !D::ServedFirst(Short(1, 12, 0), Short(2, 20, 0)));
    CHECKT(!D::ServedFirst(Short(1, 100, 120), Short(2, 30, 36)) && !D::ServedFirst(Short(2, 30, 36), Short(1, 100, 120)));
    // Short 100 of 120 and 30 of 36, 30 moves a pass: both are served within two passes, walking and parked.
    {
        auto const fits = [](D::NearPlayer const&, uint32_t, bool) { return true; };
        auto const spot = [](size_t, F::Donor const&) { return 1; };
        std::vector<F::Donor> donors(200);
        std::vector<D::NearBot> walkers(200);
        for (uint32_t i = 0; i < 200; ++i)
        {
            donors[i].guid = walkers[i].guid = i + 1;
            walkers[i].x = 1000.0f + i;
        }
        for (uint32_t const ofMin : {1u, 0u}) // 0: by the number, as without a list
        {
            std::vector<D::NearPlayer> woken = {Short(1, 100, ofMin * 120), Short(2, 30, ofMin * 36)}, steered = woken;
            uint32_t wakes[2] = {}, steers[2] = {};
            for (int pass = 0; pass < 2; ++pass)
            {
                for (F::WakeMove const& m : F::PlanWakes(woken, donors, fits, spot, 30).moves)
                    ++wakes[m.playerIndex], --woken[m.playerIndex].shortBy;
                for (D::NearMove const& m : D::PlanNear(steered, walkers, 200, fits, 30))
                    ++steers[m.playerIndex], --steered[m.playerIndex].shortBy;
            }
            CHECKT(wakes[0] == (ofMin ? 30u : 60u) && wakes[1] == (ofMin ? 30u : 0u));
            CHECKT(steers[0] == (ofMin ? 30u : 60u) && steers[1] == (ofMin ? 30u : 0u));
        }
    }

    // LivingNearNeutralSplit: whose bots come where.
    {
        using Rule = D::SideWish::Rule;
        T::List const list = Read(kList);
        auto const wish = [&list](uint32_t split, uint32_t area, uint32_t zone, bool ownLand, float outYd = 0)
        {
            T::Hold hold;
            if (outYd > 0)
                T::TownFor(list, {area, zone, 0, 0, 0, false}, hold, 200);
            return T::WishFor(split, list.on, T::TownFor(list, {outYd > 0 ? 1u : area, zone, 0, outYd, 0, false}, hold, 200), ownLand);
        };
        CHECKT(wish(50, 35, 33, false).rule == Rule::Split && wish(50, 35, 33, false).alliancePct == 50); // Booty Bay
        CHECKT(wish(50, 1, 33, false).rule == Rule::Split);     // contested land
        CHECKT(wish(50, 69, 44, false).rule == Rule::Own && !wish(50, 69, 44, false).horde);        // Lakeshire
        CHECKT(wish(50, 69, 44, false, 100).rule == Rule::OwnFirst && !wish(50, 69, 44, false, 100).horde);
        CHECKT(wish(50, 2119, 85, false).rule == Rule::Own && wish(50, 2119, 85, false).horde);     // Brill
        CHECKT(wish(50, 392, 17, true).rule == Rule::None && wish(50, 1519, 1519, true).rule == Rule::None); // Ratchet, a capital
        CHECKT(wish(0, 35, 33, false).rule == Rule::None);
        CHECKT(T::WishFor(50, false, {}, false).rule == Rule::None); // no list
        CHECKT(wish(100, 35, 33, false).alliancePct == 100);
    }

    // Ratchet (area 392) in the Barrens (zone 17), the Horde's home land: both sides come to a player in the town, and only there.
    {
        namespace O = TortoiseBots::OpenTowns;
        O::Store store;
        CHECKT(!store.Any() && !store.Of(392, 17));
        auto const list = [&store](std::string const& text, uint32_t split) { store.Set(T::OpenIds(Read(text), split)); };
        auto const at = [&store](uint32_t area, uint32_t zone)
        {
            D::NearPlayer p;
            p.zone = zone;
            p.openTown = store.Of(area, zone);
            return p;
        };
        // As DirectorNearFitCheck, DirectorOwnLand and FlashSpotZoneOk put it, for an Alliance bot. 17 and 14 are the Horde's.
        auto const home = [](uint32_t zone) { return zone == 17 || zone == 14; };
        auto const comes = [&](D::NearPlayer const& p) { return !F::HomeRefuses(home(p.zone), false, p.openTown != 0); };
        auto const wish = [&](D::NearPlayer const& p, char const* text)
        {
            T::Hold none;
            T::List const towns = Read(text);
            return T::WishFor(50, true, T::TownFor(towns, {p.openTown ? 392u : 380u, p.zone, 1}, none, 0), !comes(p)).rule;
        };
        auto const lands = [&](D::NearPlayer const& p, uint32_t zone, float yd)
        {
            return F::SpotZoneOk(true, false, F::HomeRefuses(home(zone), false, F::OpenSpot(p, zone, yd, 0, 300)), true, false);
        };
        list(kList, 50); // it has "Barrens:17:2" too: a whole zone opens nothing
        D::NearPlayer const ratchet = at(392, 17), crossroads = at(380, 17), wild = at(17, 17);
        CHECKT(ratchet.openTown == 392 && !crossroads.openTown && !wild.openTown);
        CHECKT(comes(ratchet) && !comes(crossroads) && !comes(wild));
        CHECKT(wish(ratchet, "Ratchet:392:1") == D::SideWish::Rule::Split && wish(crossroads, kList) == D::SideWish::Rule::None);
        CHECKT(lands(ratchet, 17, 20) && lands(ratchet, 17, 300) && !lands(ratchet, 17, 301) && !lands(ratchet, 14, 20));
        CHECKT(!lands(crossroads, 17, 20));
        CHECKT(lands(ratchet, 331, 900) && lands(crossroads, 331, 900)); // contested land, as before
        // Goals: the bot's own town and the goal's have to be the same one.
        CHECKT(store.Of(392, 17) == store.Of(392, 17) && store.Of(35, 33) == 35 && store.Of(35, 33) != store.Of(392, 17));
        CHECKT(!store.Of(415, 331)); // it stands in Ashenvale
        // Not listed, with a side, or without a split: as before.
        list("Booty Bay:35:3", 50);
        CHECKT(!comes(at(392, 17)) && !lands(at(392, 17), 17, 20));
        list("Ratchet:392:1:H", 50);
        CHECKT(!store.Any() && !comes(at(392, 17)));
        list(kList, 0);
        CHECKT(!store.Any() && !comes(at(392, 17)) && !lands(at(392, 17), 17, 20));
        list("Camps:392+500:1", 50);
        CHECKT(store.Of(500, 17) == 392); // one town, several areas
        // A capital stays closed, whatever is listed in it.
        CHECKT(F::HomeRefuses(true, true, true) && !F::HomeRefuses(true, false, true) && F::HomeRefuses(true, false, false) &&
            !F::HomeRefuses(false, true, false));

        // How they leave.
        using W = O::Way;
        O::Leaver const start{"Bot", false, 1, 0, 0, 1000, 0, 0, 1000};
        auto const look = [&start](O::Seen seen, uint32_t ms) { O::Leaver l = start; return O::Look(l, seen, ms); };
        CHECKT(look({true, false, true, false, false, 1, 100, 0}, 11000) == W::Here);
        CHECKT(look({true, false, true, true, false, 1, 100, 0}, 11000) == W::Flight);
        CHECKT(look({true, false, true, false, true, 1, 100, 0}, 11000) == W::Boat);
        CHECKT(look({true, false, false, false, false, 1, 100, 0}, 11000) == W::Dead);
        CHECKT(look({true, true, true, false, false, 1, 100, 0}, 11000) == W::Parked && look({false, true}, 11000) == W::Parked);
        CHECKT(look({}, 11000) == W::Gone);
        CHECKT(look({true, false, true, false, false, 0, 100, 0}, 11000) == W::Jump); // another map
        CHECKT(look({true, false, true, false, false, 1, 900, 0}, 11000) == W::Jump); // 900 yd in 10 s
        CHECKT(look({true, false, true, false, false, 1, 100, 0}, 1000 + O::kWatchMs + 1) == W::Late);
        O::Leaver walker = start; // 100 yd every 10 s: past 500 yd it has left on foot
        W way = W::Here;
        uint32_t steps = 0;
        while (way == W::Here && ++steps < 100)
            way = O::Look(walker, {true, false, true, false, false, 1, 100.0f * steps, 0}, 1000 + 10000 * steps);
        CHECKT(way == W::Foot && steps == 6 && std::string(O::WayName(way)) == "foot" && std::string(O::WayName(W::Late)) == "late");
    }

    // The log.
    {
        auto const name = [](uint32_t id) { return id == 35 ? std::string("Booty Bay") : "area" + std::to_string(id); };
        CHECKT(T::ListText(Read(""), true, name) ==
            std::vector<std::string>{"0 towns (empty: LivingNearCityMin/Max/Zones decide)"});
        std::vector<std::string> const text = T::ListText(Read("Booty Bay:35:3;Brill:159+2118:2.25:H;X:y:1"), true, name);
        CHECKT(text.size() == 3 && text[0].find("2 towns, 1 left out (") == 0 && text[0].find("are set but not read") != std::string::npos);
        CHECKT(text[1] == "towns: Booty Bay = 35 Booty Bay x3 N; Brill = 159 area159 + 2118 area2118 x2.25 H");
        CHECKT(text[2] == "left out: X:y:1 (bad id)");
        CHECKT(T::MultiplierText(1.05) == "1.05" && T::MultiplierText(2.5) == "2.5" && T::MultiplierText(20) == "20");
        T::List const list = Read(kList);
        T::Hold hold;
        CHECKT(T::TownLine(7, 35, T::TownFor(list, {35, 33, 0, 0, 0, false}, hold, 200), kVillage) ==
            "near town player=7 area=35 name=Booty Bay x=3 band=36-45 side=N hold=0");
        CHECKT(T::TownLine(7, 122, T::TownFor(list, {122, 33, 0, 50, 0, false}, hold, 200), kVillage) ==
            "near town player=7 area=122 name=Booty Bay x=3 band=36-45 side=N hold=1");
        CHECKT(T::TownLine(7, 122, T::TownFor(list, {122, 33, 0, 500, 0, false}, hold, 200), kVillage) ==
            "near town player=7 area=122 name=- x=1 band=12-15 side=- hold=0");
    }

    std::printf(g_fail ? "test_town_crowd: FAILED %d\n" : "test_town_crowd: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
