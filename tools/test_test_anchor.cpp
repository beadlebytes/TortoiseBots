// runtime/TestAnchor.h: the settings' parse, the ids, the hop times and the minute line. Standalone: cl /std:c++17 /EHsc /I. tools\test_test_anchor.cpp
#include "runtime/TestAnchor.h"

#include <cstdio>

static int g_fail = 0;
#define CHECKA(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace A = TortoiseBots::TestAnchor;
    A::Spot s = A::Parse("0 -13567.5 134.25 42");
    CHECKA(s.on && s.map == 0 && s.x == -13567.5f && s.y == 134.25f && s.z == 42.0f);
    CHECKA(A::Parse("1 10 20 30").map == 1);
    CHECKA(!A::Parse("").on);
    CHECKA(!A::Parse("0 1 2").on);
    CHECKA(!A::Parse("0 1 2 3 4").on);
    CHECKA(!A::Parse("-1 1 2 3").on);
    CHECKA(!A::Parse("map 1 2 3").on);
    CHECKA(A::Parse("  0   1 2 3  ").on);

    // The list: six cities, each with its town.
    std::string const six = "Stormwind|0 -8833.38 628.628 94.0066|0 -9448.55 68.236 56.3225;"
        "Ironforge|0 -4918.88 -940.406 501.564|0 -5597.31 -483.398 396.981;"
        "Darnassus|1 9949.56 2284.21 1341.4|1 9848.37 966.953 1306.38;"
        "Orgrimmar|1 1629.36 -4373.39 31.2564|1 326.81 -4706.65 15.3665;"
        "ThunderBluff|1 -1277.37 124.804 131.287|1 -2240.91 -399.174 -9.42446;"
        "Undercity|0 1584.07 241.987 -52.1534|0 1843.5 1590 93.2971";
    A::List list = A::ParseList(six);
    CHECKA(list.error.empty() && list.entries.size() == 6);
    CHECKA(list.entries[0].name == "Stormwind" && list.entries[5].name == "Undercity");
    CHECKA(list.entries[4].spot[0].map == 1 && list.entries[4].spot[0].x == -1277.37f && list.entries[4].spot[1].z == -9.42446f);
    CHECKA(A::ParseList(" one | 0 1 2 3 | 0 4 5 6 ").entries.size() == 1);
    CHECKA(A::ParseList(" one | 0 1 2 3 | 0 4 5 6 ").entries[0].name == "one");
    auto off = [](std::string const& text, char const* error)
    {
        A::List const l = A::ParseList(text);
        if (l.error != error)
            std::printf("error \"%s\", not \"%s\"\n", l.error.c_str(), error);
        return l.entries.empty() && l.error == error;
    };
    CHECKA(off("", "empty") && off("  ", "empty"));
    std::string nine;
    for (int i = 1; i <= 9; ++i)
        nine += (i > 1 ? ";a" : "a") + std::to_string(i) + "|0 1 2 3|0 4 5 6";
    CHECKA(off(nine, "9 entries, at most 8"));
    CHECKA(A::ParseList(nine.substr(0, nine.rfind(';'))).entries.size() == 8);
    CHECKA(off(six + ";", "entry 7: not name|city|town"));
    CHECKA(off("a|0 1 2 3;b|0 1 2 3|0 4 5 6", "entry 1: not name|city|town"));
    CHECKA(off("a|0 1 2 3|0 4 5 6;b|0 1 2|0 4 5 6", "entry 2: bad city spot"));
    CHECKA(off("a|0 1 2 3|0 4 5 6;b|0 1 2 3|x", "entry 2: bad town spot"));
    CHECKA(off("a|0 1 2 3|0 4 5 6;a|0 1 2 3|0 4 5 6", "entry 2: name used twice"));
    CHECKA(off("Thunder Bluff|0 1 2 3|0 4 5 6", "entry 1: bad name"));
    CHECKA(off("|0 1 2 3|0 4 5 6", "entry 1: bad name"));
    CHECKA(off(std::string(25, 'a') + "|0 1 2 3|0 4 5 6", "entry 1: bad name"));

    // The ids: the first anchor keeps its two old ones; no two alike, and no player's.
    CHECKA(A::DirectorId(0) == 0 && A::SpotId(0) == A::kGuidLow);
    for (uint32_t i = 0; i < A::kMaxAnchors; ++i)
    {
        CHECKA(A::IsAnchorId(A::DirectorId(i)) && A::IndexOf(A::DirectorId(i)) == i);
        CHECKA(A::IsAnchorId(A::SpotId(i)) && A::IndexOf(A::SpotId(i)) == i);
        for (uint32_t j = 0; j < i; ++j)
            CHECKA(A::DirectorId(i) != A::DirectorId(j) && A::SpotId(i) != A::SpotId(j));
    }
    // A wake for nobody (player 0, not "near") or for a real player is no anchor's.
    CHECKA(A::OfWake("near", 0) == 0 && A::OfWake("near", A::DirectorId(5)) == 5 && A::OfWake("near", 3000000) == -1);
    CHECKA(A::OfWake("claimed", 0) == -1 && A::OfWake("off", 0) == -1);
    CHECKA(!A::IsAnchorId(1) && !A::IsAnchorId(3000000) && !A::IsAnchorId(A::kGuidLow - A::kMaxAnchors));

    // The hops: six anchors, 4 minutes: 40 s apart, then every 4 minutes. From a clock about to wrap.
    uint32_t const start = 0xFFFFFFFFu - 100000u;
    for (uint32_t i = 0; i < 6; ++i)
    {
        CHECKA(A::HopClock::FirstMs(i, 6, 4) == i * 40000u);
        A::HopClock each;
        bool inTown = false;
        std::vector<uint32_t> hops;
        for (uint32_t sec = 0; sec < 720; ++sec)
            if (each.Due(start + sec * 1000u, i, 6, 4, inTown))
            {
                hops.push_back(sec);
                inTown = !inTown;
            }
        CHECKA((hops == std::vector<uint32_t>{i * 40u, i * 40u + 240u, i * 40u + 480u}));
    }
    A::HopClock clock;
    CHECKA(!clock.Due(5000, 0, 6, 0, false) && !clock.minutes); // 0: nobody moves
    CHECKA(clock.Due(10000, 0, 6, 4, false));
    CHECKA(!clock.Due(20000, 0, 6, 0, true));                   // back to 0 in the town: home at the next hop time
    CHECKA(clock.Due(250000, 0, 6, 0, true));
    CHECKA(!clock.Due(490000, 0, 6, 0, false) && !clock.minutes); // and stays
    CHECKA(clock.Due(500000, 0, 6, 2, false) && clock.dueMs == 620000);
    CHECKA(clock.Due(1000000, 0, 6, 2, true) && clock.dueMs == 1100000);   // after a long stall: one hop, on schedule
    CHECKA(!clock.Due(1010000, 3, 6, 6, false) && clock.dueMs == 1190000); // another number: anew from now

    CHECKA(A::Starved(5, 2, 10, 10));   // shared: the others took 8
    CHECKA(!A::Starved(12, 10, 10, 10)); // alone: it got the whole budget
    CHECKA(!A::Starved(5, 5, 10, 10)); // it got all it was short of
    CHECKA(!A::Starved(5, 2, 9, 10));  // budget left: something else held it back
    CHECKA(!A::Starved(5, 0, 0, 0));   // no budget at all: noBudget
    CHECKA(!A::Starved(0, 0, 10, 10));

    A::Tally tally;
    tally.wakes = 1, tally.parks = 2, tally.bounce = 3, tally.bounceMoved = 4, tally.noBudget = 6, tally.starved = 7;
    uint32_t const bots = 12;
    CHECKA(A::MinuteLine("Stormwind", false, &bots, 5, tally) == "test anchor minute name=Stormwind at=city near=12 wakes=1 "
        "parks=2 bounce=3 bounceMoved=4 lit=5 noBudget=6 starved=7");
    CHECKA(A::MinuteLine("x", true, nullptr, 0, A::Tally()) == "test anchor minute name=x at=town near=- wakes=0 parks=0 "
        "bounce=0 bounceMoved=0 lit=0 noBudget=0 starved=0");
    std::printf(g_fail ? "test_test_anchor: FAILED %d\n" : "test_test_anchor: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
