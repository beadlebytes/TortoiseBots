// LongSearchPolicy.h: which walks get a second try, the open try per thread, and the five-minute line.
//   cl /std:c++17 /EHsc /I. tools/test_long_search.cpp && test_long_search.exe
#include "ai/playerbot/policy/travel/LongSearchPolicy.h"
#include <thread>

using namespace ai::LongSearch;
static int failed = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

int main()
{
    // Up to the core's own room there is nothing to win.
    CHECK(Conf().nodes.load() == 0);
    CHECK(ClampNodes(0) == 0 && ClampNodes(1024) == 0 && ClampNodes(2048) == 0);
    CHECK(ClampNodes(2049) == 2049 && ClampNodes(4096) == 4096 && ClampNodes(1000000) == 16384);
    CHECK(ClampCorners(1) == 3 && ClampCorners(16) == 16 && ClampCorners(99) == 32);
    CHECK(ClampMinLeftYd(0) == 1 && ClampMinLeftYd(5) == 5 && ClampMinLeftYd(500) == 100);
    CHECK(ClampMaxMs(0) == 1 && ClampMaxMs(40) == 40 && ClampMaxMs(5000) == 1000);

    // Whole ways on the two continents, not links of the travel graph.
    CHECK(WholeWay(0, 40, false) && WholeWay(1, 40, false));
    CHECK(!WholeWay(0, 8, false) && !WholeWay(0, 39, false));
    CHECK(!WholeWay(30, 40, false) && !WholeWay(533, 40, false));
    CHECK(!WholeWay(0, 40, true));

    // The open try is this thread's alone and nests.
    CHECK(!Try::Current());
    {
        Try const outer(4096, 16);
        CHECK(Try::Current() == &outer && Try::Current()->nodes == 4096 && Try::Current()->corners == 16);
        { Try const inner(8192, 3); CHECK(Try::Current() == &inner); }
        CHECK(Try::Current() == &outer);
        bool other = true;
        std::thread([&] { other = Try::Current() != nullptr; }).join();
        CHECK(!other);
    }
    CHECK(!Try::Current());

    Stats s;
    CHECK(TakeLine(s, 300, 0) == "whole-way searches (300 s, LongSearchNodes 0): searches 0, not there 0 (300 yd or more 0), "
        "second tries 0, won 0, out of time 0, second tries ms total 0.0 longest 0.0, both tries longest 0.0");
    CHECK(!NoteWalk(s, 0.2f, 1000.0f, 5));  // arrived
    CHECK(!NoteWalk(s, 4.9f, 1000.0f, 5));  // near enough
    CHECK(NoteWalk(s, 5.0f, 299.0f, 5));    // short, near goal
    CHECK(NoteWalk(s, 500.0f, 300.0f, 5));  // short, far goal
    CHECK(NoteWalk(s, 500.0f, 1100.0f, 5));
    NoteTry(s, true, false, 9000, 12000);
    NoteTry(s, false, true, 30000, 41000);
    NoteTry(s, true, true, 1500, 2000);     // arrived as the time ran out: won, not out of time
    CHECK(TakeLine(s, 300, 4096) == "whole-way searches (300 s, LongSearchNodes 4096): searches 5, not there 3 (300 yd or more 2), "
        "second tries 3, won 2, out of time 1, second tries ms total 40.5 longest 30.0, both tries longest 41.0");
    CHECK(TakeLine(s, 300, 0).find("searches 0, not there 0") != std::string::npos);   // the line takes the counters

    std::printf("%s: %d checks, %d failed\n", failed ? "FAILED" : "ok", checks, failed);
    return failed ? 1 : 0;
}
