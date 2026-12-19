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

// The zone sample: rings (early exit at a real mismatch, unloaded points not known), the effect kinds, the line.
static void TestZones()
{
    uint32_t probes = 0;
    CHECKC(RingAt(12, [](int) { return 12u; }, probes) == Ring::Interior && probes == 8);
    probes = 0;
    CHECKC(RingAt(12, [](int i) { return i == 2 ? 13u : 12u; }, probes) == Ring::Edge && probes == 3); // zone 13 at 2
    probes = 0;
    CHECKC(RingAt(12, [](int i) { return i == 1 ? kUnloadedZone : 12u; }, probes) == Ring::Unloaded && probes == 8);
    probes = 0; // an unloaded point, then a real mismatch: an edge
    CHECKC(RingAt(12, [](int i) { return i == 1 ? kUnloadedZone : i == 4 ? 0u : 12u; }, probes) == Ring::Edge &&
        probes == 5);
    probes = 0;
    CHECKC(RingAt(0, [](int) { return 0u; }, probes) == Ring::Edge && probes == 0); // no zone: no probe
    probes = 0;
    CHECKC(FarRingAt(Ring::Unloaded, 12, [](int) { return 12u; }, probes) == Ring::Unloaded && probes == 0);
    CHECKC(FarRingAt(Ring::Edge, 12, [](int) { return 12u; }, probes) == Ring::Edge && probes == 0);
    CHECKC(FarRingAt(Ring::Interior, 12, [](int) { return 12u; }, probes) == Ring::Interior && probes == 8);
    CHECKC(MapAddOfEffect(28) == 1 && MapAddOfEffect(74) == 1 && MapAddOfEffect(112) == 1);
    CHECKC(MapAddOfEffect(76) == 2 && MapAddOfEffect(104) == 2 && MapAddOfEffect(83) == 2);
    CHECKC(MapAddOfEffect(2) == 0 && MapAddOfEffect(6) == 0);

    ZoneWindow w;
    BotZone a; a.mapId = 0; a.zone = 12; a.nearRing = Ring::Interior; a.farRing = Ring::Interior; // Elwynn, deep
    BotZone b; b.mapId = 0; b.zone = 12; b.nearRing = Ring::Interior; b.farRing = Ring::Unloaded; // far not known
    BotZone c; c.mapId = 1; c.zone = 14; c.nearRing = Ring::Interior; c.farRing = Ring::Interior; // Durotar, deep
    BotZone d; d.mapId = 1; d.zone = 14; d.nearRing = Ring::Unloaded; d.farRing = Ring::Unloaded; // not known
    w.AddBot(1, a); w.AddBot(2, b); w.AddBot(3, c); w.AddBot(4, d);
    w.probes = 30;
    for (int i = 0; i < 4; ++i) w.AddTurn(1, 0);
    for (int i = 0; i < 2; ++i) w.AddTurn(2, 0);
    for (int i = 0; i < 2; ++i) w.AddTurn(3, 1);
    for (int i = 0; i < 2; ++i) w.AddTurn(4, 1);
    w.AddTurn(9, 0); // not sampled yet: zone 0
    w.kills = 3; w.taxi = 1;
    CHECKC(w.turns == 11 && w.nearTurns == 8 && w.farTurns == 6);
    CHECKC(w.nearUnloadedTurns == 2 && w.farUnloadedTurns == 4);
    std::string const line = w.Line();
    std::cout << line << '\n';
    CHECKC(line.find("BOTPERF world zones bots=4 maps=0:2/7,1:2/4 turns=11 zones=3 zoneMaxPct=54 "
        "topZones=12:6,14:4,0:1") != std::string::npos);
    // floor: 8/11 = 72%, 6/11 = 54%; known rings: 8/9 = 88%, 6/7 = 85%
    CHECKC(line.find("interior250Pct=72 interior533Pct=54 unloaded250=1 unloaded533=2 loaded250Pct=88 "
        "loaded533Pct=85") != std::string::npos);
    // factor250 = 8 / Elwynn's 6 = 1.3; factor533 = 6 / Elwynn's 4 = 1.5
    CHECKC(line.find("factor250=1.3 factor533=1.5") != std::string::npos);
    CHECKC(line.find("kills=3 addCreature=0 addObject=0 tpFar=0 tpNear533=0 taxi=1 probesPerBot=7.5") !=
        std::string::npos);
    w.StartSample();
    CHECKC(w.turns == 0 && w.bots.empty() && w.kills == 0 && w.taxi == 0 && w.probes == 0 &&
        w.nearUnloadedTurns == 0);
    CHECKC(w.Line().find("bots=0 maps=- turns=0 zones=0 zoneMaxPct=0 topZones=- interior250Pct=0") !=
        std::string::npos);
}

int main()
{
    TestBand();
    TestKey();
    TestWindow();
    TestZones();
    std::cout << "test_world_turn_perf: " << checks << " checks passed\n";
    return 0;
}
