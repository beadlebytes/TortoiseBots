// C3-0 (runtime/CombatQueuePerf.h): the cast gap, the percentiles and the line. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_combat_queue_perf.cpp
#include "runtime/CombatQueuePerf.h"

#include <cstdio>
#include <thread>
#include <vector>

static int g_fail = 0;
#define CHECKC(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace C3 = TortoiseBots::C3;
    // The gap: none before the first cast, 0 when cast before ready, a lull is not a gap.
    CHECKC(C3::GapMs(0, 5000) == -1);
    CHECKC(C3::GapMs(5000, 4900) == 0);
    CHECKC(C3::GapMs(5000, 5180) == 180);
    CHECKC(C3::GapMs(5000, 5000 + C3::kBreakMs) == -1);
    CHECKC(C3::GapMs(5000, 5000 + C3::kBreakMs - 1) == static_cast<int64_t>(C3::kBreakMs - 1));

    CHECKC(C3::TakeLine() == "c3");
    // Warrior: 90 gaps of 100 ms and 10 of 1000 ms; 4 threads of combat turns, half of them thinking.
    for (int i = 0; i < 90; ++i)
        C3::NoteGap(1, 100);
    for (int i = 0; i < 10; ++i)
        C3::NoteGap(1, 1000);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([] {
            for (int n = 0; n < 250; ++n)
                C3::NoteTurn(1, 200, n % 2 == 0);
        });
    for (auto& th : threads)
        th.join();
    // Priest: one gap past the last bucket (kept in it), no turns.
    C3::NoteGap(5, 99999);
    C3::NoteTurn(99, 1, true); // an unknown class id: ignored
    std::string const line = C3::TakeLine();
    std::printf("%s\n", line.c_str());
    CHECKC(line == "c3 warrior:gapP50=112,gapP90=112,gaps=100,turns=1000,fullThinkPct=50,usPerTurn=200 "
                   "priest:gapP50=4987,gapP90=4987,gaps=1,turns=0,fullThinkPct=0,usPerTurn=0");
    CHECKC(C3::TakeLine() == "c3"); // reset
    // p90 crosses into the slow tail.
    for (int i = 0; i < 80; ++i)
        C3::NoteGap(8, 50);
    for (int i = 0; i < 20; ++i)
        C3::NoteGap(8, 700);
    std::string const mage = C3::TakeLine();
    CHECKC(mage.find("mage:gapP50=62,gapP90=712,gaps=100") != std::string::npos);
    std::printf(g_fail ? "test_combat_queue_perf: FAILED %d\n" : "test_combat_queue_perf: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
