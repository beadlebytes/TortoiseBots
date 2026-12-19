// "BOTPERF host" (runtime/HostPerf.h): the window, the tick total and the line.
#include "../runtime/HostPerf.h"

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

int main()
{
    TestNames();
    TestWindow();
    TestScope();
    std::cout << "test_host_perf: " << checks << " checks passed\n";
    return 0;
}
