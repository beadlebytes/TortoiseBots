// M-near (runtime/NearPerf.h): the MNEAR line's sums. Build: cl /std:c++17 /EHsc /I. tools/test_near_perf.cpp
#include "runtime/NearPerf.h"

#include <cstdio>
#include <cstring>

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

int main()
{
    using namespace TortoiseBots::NearPerf;
    Window w;
    // Two samples: 3 near bots (2 active), then 1 near bot (idle).
    w.Seen(42, "Jeff", 0, 12);
    w.SampleBot(42, true);
    w.SampleBot(42, true);
    w.SampleBot(42, false);
    w.Seen(42, "Jeff", 0, 12);
    w.SampleBot(42, false);
    for (int i = 0; i < 120; ++i)
        w.AddTurn(42, 500, i == 7 ? 90 : 10);
    w.AddTurn(0, 99999, 9999); // not near: nothing
    std::vector<std::string> lines = w.Lines(60000, 250);
    CHECK(lines.size() == 1);
    if (!lines.empty())
    {
        std::printf("%s\n", lines[0].c_str());
        CHECK(lines[0] == "MNEAR player=Jeff map=0 zone=12 nearYd=250 bots=2.0 active=50% turnsPerS=2.0 "
                          "usPerTurn=500 lateAvgMs=10 lateMaxMs=90 late=fromEntry ringEntries=0 carried=0 ringPromote=0");
    }
    // A player with turns but no sample says nothing.
    Window x;
    x.AddTurn(7, 1, 1);
    CHECK(x.Lines(60000, 250).empty());
    // No near bots: bots=0.0 active=0%.
    Window y;
    y.Seen(5, "Solo", 1, 14);
    CHECK(y.Lines(60000, 250).size() == 1 && y.Lines(60000, 250)[0].find("bots=0.0 active=0% turnsPerS=0.0") != std::string::npos);
    // Ring entry: a turn due before the bot came into the ring counts from the entry, and is marked carried.
    bool carried = false;
    CHECK(NearLateMs(10000, 6400, 9900, carried) == 100 && carried);
    CHECK(NearLateMs(10000, 9950, 9900, carried) == 50 && !carried);
    CHECK(NearLateMs(10000, 9900, 9900, carried) == 100 && !carried);
    CHECK(NearLateMs(5, 0xFFFFFF00u, 0xFFFFFFF0u, carried) == 21 && carried); // wraps
    CHECK(NearLateMs(100, 50, 150, carried) == 0 && carried);                 // entered after "now": no negative
    Window z;
    z.Seen(9, "Anchor", 0, 33);
    z.RingEntry(9);
    z.RingEntry(0); // not near: nothing
    z.AddTurn(9, 100, 100, true);
    z.AddTurn(9, 100, 20);
    z.RingPromote(9);
    z.RingPromote(0); // not near: nothing
    CHECK(z.Lines(60000, 250)[0].find("lateAvgMs=60 lateMaxMs=100 late=fromEntry ringEntries=1 carried=1 ringPromote=1") != std::string::npos);
    w.Reset();
    CHECK(w.players.empty());
    std::printf(failures ? "FAILED %d\n" : "ok\n", failures);
    return failures ? 1 : 0;
}
