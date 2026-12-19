// "BOTPERF host" (runtime/HostPerf.h): the window, the tick total and the line.
#include "../runtime/HostPerf.h"
#include "../runtime/TurnKind.h"
#include "../runtime/LockWaitStats.h"

#include <mutex>
#include <shared_mutex>

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::HostPerf;

static int checks = 0;
#define CHECKC(x) do { CHECK(x); ++checks; } while (0)

static void TestNames()
{
    for (int i = 0; i < Count; ++i)
        CHECKC(std::string(ItemName(static_cast<Item>(i))) != "?");
    CHECKC(std::string(ItemName(Pass)) == "pass" && std::string(ItemName(LftFill)) == "lftFill");
}

static void TestWindow()
{
    Window w;
    // Tick 1: the drain 100, the pass 5000; the Lfg adapter ran 50 before it.
    w.Add(Lfg, 50);
    w.Add(Drain, 100);
    w.Add(Pass, 5000);
    w.EndTick(6000);
    // Tick 2: the drain 300, the pass 7000, no adapter.
    w.Add(Drain, 300);
    w.Add(Pass, 7000);
    w.EndTick(8000);
    CHECKC(w.ticks.calls == 2 && w.ticks.usSum == 14050 && w.ticks.usMax == 8000);
    CHECKC(w.adaptersUs == 0);
    std::string const line = w.Line();
    std::cout << line << '\n';
    // total per tick 7025, pass 6000, the rest 1025
    CHECKC(line == "BOTPERF host ticks=2 totalAvgUs=7025 totalMaxUs=8000 passAvgUs=6000 nonPassAvgUs=1025 "
        "items=drain:2/200/300,pass:2/6000/7000,lfg:1/50/50");
    w.Reset();
    CHECKC(w.ticks.calls == 0 && w.items[Pass].calls == 0);
    CHECKC(w.Line() == "BOTPERF host ticks=0 totalAvgUs=0 totalMaxUs=0 passAvgUs=0 nonPassAvgUs=0 items=-");
}

static void TestScope()
{
    Current().Reset();
    On() = false;
    { Scope s(Drain); }
    CHECKC(Current().items[Drain].calls == 0); // off: nothing timed
    On() = true;
    { Scope s(Drain); }
    CHECKC(Current().items[Drain].calls == 1);
    On() = false;
}

static void TestTurnKinds()
{
    namespace TK = TortoiseBots::TurnKinds;
    TK::Facts f;
    CHECKC(TK::KindOf(f) == TK::Idle);
    f.hasMaster = true;
    CHECKC(TK::KindOf(f) == TK::Ordered);
    f.moving = true;
    CHECKC(TK::KindOf(f) == TK::Travel);
    f.heldByRun = true;
    CHECKC(TK::KindOf(f) == TK::Run);
    f.passive = true;
    CHECKC(TK::KindOf(f) == TK::Passive);
    f.other = true;
    CHECKC(TK::KindOf(f) == TK::Other);
    f.combat = true;
    CHECKC(TK::KindOf(f) == TK::Combat);
    TK::Facts taxi;
    taxi.taxi = true;
    CHECKC(TK::KindOf(taxi) == TK::Travel);

    TK::Window w;
    for (int i = 0; i < 6; ++i) w.Add(TK::Idle, 100);
    for (int i = 0; i < 3; ++i) w.Add(TK::Combat, 900);
    w.Add(TK::Run, 400);
    w.unclassed = 0;
    w.parkHolds = 40;
    std::string const line = w.Line(7);
    std::cout << line << std::endl;
    CHECKC(line == "BOTPERF kinds turns=10 idlePct=60 combat=3 passive=0 run=1 travel=0 ordered=0 idle=6 other=0 "
        "unclassed=0 parkedBots=7 parkHolds=40 turns c/r/i/b/o=3/1/6/0/0 turnUs c/r/i/b/o=900/400/100/0/0");
    // The five states fold the kinds: passive into idle, travel to busy, ordered and unclassed into other.
    w.Add(TK::Passive, 300);
    w.Add(TK::Travel, 500);
    w.Add(TK::Ordered, 200);
    w.AddUnclassed(400);
    CHECKC(w.StatesPart() == " turns c/r/i/b/o=3/1/7/1/2 turnUs c/r/i/b/o=900/400/128/500/300");
    w.Reset();
    CHECKC(w.Line(0) == "BOTPERF kinds turns=0 idlePct=0 combat=0 passive=0 run=0 travel=0 ordered=0 idle=0 other=0 "
        "unclassed=0 parkedBots=0 parkHolds=0 turns c/r/i/b/o=0/0/0/0/0 turnUs c/r/i/b/o=0/0/0/0/0");
}

static void TestLockWait()
{
    namespace LW = TortoiseBots::LockWait;
    LW::TakeWindow(); // a fresh window
    std::mutex m;
    { LW::Guard<std::mutex> g(m, LW::Values()); } // free: not counted
    std::shared_mutex sm;
    {
        LW::SharedGuard<std::shared_mutex> a(sm, LW::Storage());
        LW::SharedGuard<std::shared_mutex> b(sm, LW::Storage()); // readers share: not a wait
    }
    LW::Snapshot const s = LW::TakeWindow();
    CHECKC(s.valuesWaits == 0 && s.storageWaits == 0);
    LW::Values().Add(25);
    LW::Values().Add(5);
    LW::Snapshot const t = LW::TakeWindow();
    CHECKC(t.valuesWaits == 2 && t.valuesWaitUs == 30 && t.storageWaits == 0);
    CHECKC(LW::TakeWindow().valuesWaits == 0); // the window moved on
}

int main()
{
    TestNames();
    TestWindow();
    TestScope();
    TestTurnKinds();
    TestLockWait();
    std::cout << "test_host_perf: " << checks << " checks passed\n";
    return 0;
}
