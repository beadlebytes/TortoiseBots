// T5.0 "BOTPERF world" (runtime/WorldTurnPerf.h): the core's band maths and the window's line.
#include "../runtime/WorldTurnPerf.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::WorldTurnPerf;

static int checks = 0;
#define CHECKC(x) do { CHECK(x); ++checks; } while (0)

// SIZE_OF_GRID_CELL = 533.3333f / 8 (66.67 yd); the default SafeDistance 1066 gives 16 cell rows a band (15.99 + 1,
// truncated), and 700 gives 11 (10.5 + 1).
static void TestBand()
{
    float const cell = 533.3333f / 8.0f;
    CHECKC(MtCellsBand(0, 1066, cell) == 0);
    CHECKC(MtCellsBand(15, 1066, cell) == 0);
    CHECKC(MtCellsBand(16, 1066, cell) == 1);
    CHECKC(MtCellsBand(511, 1066, cell) == 31);
    CHECKC(MtCellsBand(10, 700, cell) == 0);
    CHECKC(MtCellsBand(11, 700, cell) == 1);
    CHECKC(MtCellsBand(5, 0, cell) == 5); // SafeDistance 0: one row a band
}

static void TestKey()
{
    uint32_t const k = PackKey(1, 25);
    CHECKC(k != 0 && KeyMap(k) == 1 && KeyBand(k) == 25);
    CHECKC(PackKey(0, 0) != 0 && KeyMap(PackKey(0, 0)) == 0 && KeyBand(PackKey(0, 0)) == 0);
    CHECKC(KeyMap(PackKey(814, 3)) == 814);
}

static void TestWindow()
{
    Window w;
    w.AddTurn(0, 999, 999); // not a world turn
    CHECKC(w.turns == 0);
    w.AddTurn(PackKey(0, 4), 100, 10, 2);
    w.AddTurn(PackKey(0, 4), 300, 30, 2);
    w.AddTurn(PackKey(1, 7), 200, 50);
    w.botPasses = 30;
    std::string const line = w.Line(10, 6000);
    CHECKC(w.turns == 3 && w.usSum == 600 && w.usMax == 300 && w.lateMsMax == 50);
    CHECKC(line.find("BOTPERF world bots=3 turns=3 usPerTurn=200 usMax=300 worldUs=600 passShare=10.0% ") == 0);
    CHECKC(line.find("turnLateAvgMs=30 turnLateMaxMs=50 bands=2 bandMaxPct=66 evenTurns=2 oddTurns=1") !=
        std::string::npos);
    CHECKC(line.find(" maps=0:2,1:1 topBands=0/4:2,1/7:1") != std::string::npos);
    CHECKC(line.find(" mapObjCount=2 mapObjMaxPct=66 mapObjs=0/2:2,1/0:1") != std::string::npos);
    w.Reset();
    std::string const empty = w.Line(0, 0);
    CHECKC(empty.find("turns=0 usPerTurn=0") != std::string::npos);
    CHECKC(empty.find(" maps=- topBands=- mapObjCount=0 mapObjMaxPct=0 mapObjs=-") != std::string::npos);
}

int main()
{
    TestBand();
    TestKey();
    TestWindow();
    std::cout << "test_world_turn_perf: " << checks << " checks passed\n";
    return 0;
}
