// runtime/TestAnchor.h: the settings' parse, the ids, the hop times and the minute line. Standalone: cl /std:c++17 /EHsc /I. tools\test_test_anchor.cpp
#include "runtime/TestAnchor.h"

#include <cstdio>
#include <utility>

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
    // The 4th field: this anchor's own hop minutes.
    A::List const own = A::ParseList("a|0 1 2 3|0 4 5 6| 8 ;b|0 1 2 3|0 4 5 6");
    CHECKA(own.error.empty() && own.entries.size() == 2 && own.entries[0].hopMin == 8 && !own.entries[1].hopMin);
    CHECKA(A::ParseList("a|0 1 2 3|0 4 5 6|1440").entries.size() == 1);
    for (char const* bad : {"", "0", "x", "-4", "8.5", "1441", "4 8", "99999999999"})
        CHECKA(off(std::string("a|0 1 2 3|0 4 5 6|") + bad, "entry 1: bad hop minutes"));
    CHECKA(off("a|0 1 2 3|0 4 5 6|8|8", "entry 1: not name|city|town"));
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
    // A wake for nobody (player 0, not "near" or "air") or for a real player is no anchor's.
    CHECKA(A::OfWake("near", 0) == 0 && A::OfWake("near", A::DirectorId(5)) == 5 && A::OfWake("near", 3000000) == -1);
    CHECKA(A::OfWake("air", 0) == 0 && A::OfWake("air", A::DirectorId(5)) == 5 && A::OfWake("air", 3000000) == -1);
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
    {
        // Stormwind (0) and Thunder Bluff (4) at 8 min, the others at 4: same first hops, and never two within 30 s.
        std::vector<std::pair<uint32_t, uint32_t>> all; // second, anchor
        A::HopClock clocks[6];
        bool town[6] = {};
        for (uint32_t sec = 0; sec < 96 * 60; ++sec)
            for (uint32_t i = 0; i < 6; ++i)
                if (clocks[i].Due(start + sec * 1000u, i, 6, 4, town[i], i == 0 || i == 4 ? 8 : 0))
                {
                    all.emplace_back(sec, i);
                    town[i] = !town[i];
                }
        uint32_t hopsOf[6] = {};
        for (size_t k = 0; k < all.size(); ++k)
        {
            ++hopsOf[all[k].second];
            CHECKA(!k || all[k].first - all[k - 1].first >= 30);
        }
        CHECKA(all[0].first == 0 && all[4].first == 160 && all[4].second == 4);
        CHECKA(hopsOf[0] == 12 && hopsOf[4] == 12 && hopsOf[1] == 24 && hopsOf[5] == 24);
        // Asked 0: its own minutes alone start nothing.
        A::HopClock off0;
        CHECKA(!off0.Due(5000, 0, 6, 0, false, 8) && !off0.minutes);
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
    tally.viaNormal = 9, tally.viaWide = 10, tally.viaNear = 11, tally.viaAir = 12, tally.viaNone = 13;
    uint32_t const bots = 12;
    A::Awake awake;
    A::CountAwake(awake, true, false, false);
    A::CountAwake(awake, true, true, true);   // steered again after a failed walk: on its way
    A::CountAwake(awake, true, false, true);
    A::CountAwake(awake, false, true, false);
    A::CountAwake(awake, false, true, true);  // failed later: the last thing counts
    A::CountAwake(awake, false, false, true);
    for (int i = 0; i < 4; ++i)
        A::CountAwake(awake, false, false, false);
    CHECKA(awake.walkIn == 3 && awake.failedWalk == 2 && awake.leftAgain == 1 && awake.other == 4);
    A::Doing doing;
    for (char const* kind : {"banker", "auctioneer", "AH", "mailbox", "Mail", "Mail", "trainer", "Trainer", "Trainer", "Trainer",
        "innkeeper", "innkeeper", "innkeeper", "innkeeper", "innkeeper", "quest", "QuestGiver", "QuestObjective3", "QuestTaker",
        "Quest", "quest", "GenericRpg", "Grind", "Repair", "", "Vendor", "Explore", "Boss"})
        A::CountDoing(doing, true, kind);
    for (int i = 0; i < 8; ++i)
        A::CountDoing(doing, false, "AH"); // no active goal: the kind is stale
    CHECKA(doing.bank == 1 && doing.auction == 2 && doing.mail == 3 && doing.trainer == 4 && doing.inn == 5 &&
        doing.quest == 6 && doing.other == 7 && doing.none == 8);
    CHECKA(A::MinuteLine("Stormwind", false, &bots, 5, tally, awake, doing) == "test anchor minute name=Stormwind at=city near=12 wakes=1 "
        "parks=2 bounce=3 bounceMoved=4 lit=5 noBudget=6 starved=7 walkIn=3 leftAgain=1 failedWalk=2 otherAwake=4 doBank=1 doAuction=2 doMail=3 "
        "doTrainer=4 doInn=5 doQuest=6 doOther=7 doNone=8 viaNormal=9 viaWide=10 viaNear=11 viaAir=12 viaNone=13");
    CHECKA(A::MinuteLine("x", true, nullptr, 0, A::Tally(), A::Awake(), A::Doing()) == "test anchor minute name=x at=town near=- wakes=0 parks=0 "
        "bounce=0 bounceMoved=0 lit=0 noBudget=0 starved=0 walkIn=0 leftAgain=0 failedWalk=0 otherAwake=0 doBank=0 "
        "doAuction=0 doMail=0 doTrainer=0 doInn=0 doQuest=0 doOther=0 doNone=0 "
        "viaNormal=0 viaWide=0 viaNear=0 viaAir=0 viaNone=0");
    std::printf(g_fail ? "test_test_anchor: FAILED %d\n" : "test_test_anchor: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
