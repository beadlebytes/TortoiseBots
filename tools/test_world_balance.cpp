// Continent balance (runtime/WorldBalance.h): the weighted pick and the minute's line. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_world_balance.cpp
#include "runtime/WorldBalance.h"
#include <cstdio>

static int g_fail = 0;
#define CHECKC(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace WB = TortoiseBots::WorldBalance;
    // R136: 1385 EK, 615 Kal: a pick goes to Kalimdor 69% of the time.
    int kal = 0;
    for (int i = 0; i < 10000; ++i)
        kal += WB::PreferredMap(1385, 615, i / 10000.0) == WB::kKalimdor ? 1 : 0;
    CHECKC(kal == 6925);
    CHECKC(WB::PreferredMap(0, 0, 0.49) == WB::kKalimdor);   // empty: even
    CHECKC(WB::PreferredMap(0, 0, 0.51) == WB::kEasternKingdoms);
    CHECKC(WB::PreferredMap(100, 0, 0.999) == WB::kKalimdor); // all on EK: always Kalimdor
    CHECKC(WB::PreferredMap(0, 100, 0.0) == WB::kEasternKingdoms);
    CHECKC(WB::PreferredMap(500, 500, 0.4999) == WB::kKalimdor);
    CHECKC(WB::PreferredMap(500, 500, 0.5) == WB::kEasternKingdoms);

    // The picks' inflow balances the split: start 1385/615, add 2000 bots by the rule; the shares converge.
    double ek = 1385, k = 615;
    for (int i = 0; i < 2000; ++i)
    {
        double const pKal = ek / (ek + k);
        k += pKal;
        ek += 1 - pKal;
    }
    std::printf("after 2000 balanced picks: ek %.0f kal %.0f\n", ek, k);
    CHECKC(k / (ek + k) > 0.45);

    WB::SetCounts(1385, 615);
    WB::NotePick(WB::kKalimdor, false);
    WB::NotePick(WB::kKalimdor, false);
    WB::NotePick(WB::kEasternKingdoms, false);
    WB::NotePick(WB::kEasternKingdoms, true);
    std::string const line = WB::TakeLine();
    std::printf("%s\n", line.c_str());
    CHECKC(line == "worldBalance ek=1385 kal=615 picks ek=1 kal=2 single=1");
    CHECKC(WB::TakeLine() == "worldBalance ek=1385 kal=615 picks ek=0 kal=0 single=0");

    std::printf("test_world_balance: %s\n", g_fail ? "FAILED" : "passed");
    return g_fail ? 1 : 0;
}
