// LongSearchPolicy.h: the settings' limits, the open try per thread with its time stop, and the five-minute line.
//   cl /std:c++17 /EHsc /I. tools/test_long_search.cpp && test_long_search.exe
#define near // as the Windows headers have them
#define far
#include "ai/playerbot/policy/travel/LongSearchPolicy.h"
#undef near
#undef far
#include <thread>

using namespace ai::LongSearch;
static int failed = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

int main()
{
    // Off until the host reads the setting. Up to the core's own room there is nothing to win.
    CHECK(Conf().nodes.load() == 0 && Conf().corners.load() == 16 && Conf().maxMs.load() == 40);
    CHECK(ClampNodes(0) == 0 && ClampNodes(1024) == 0 && ClampNodes(2048) == 0);
    CHECK(ClampNodes(2049) == 2049 && ClampNodes(4096) == 4096 && ClampNodes(1000000) == 16384);
    CHECK(ClampCorners(1) == 3 && ClampCorners(16) == 16 && ClampCorners(99) == 32);
    CHECK(ClampMaxMs(0) == 1 && ClampMaxMs(40) == 40 && ClampMaxMs(5000) == 1000);

    // The open try is this thread's alone. Without one nothing stops.
    std::uint64_t const later = NowUs() + 60000000;
    CHECK(!Try::Current() && !Try::MustStop());
    {
        Try open(4096, 16, later);
        CHECK(Try::Current() == &open && Try::Current()->nodes == 4096 && Try::Current()->corners == 16);
        CHECK(!Try::MustStop() && !open.outOfTime);
        bool other = true;
        std::thread([&] { other = Try::Current() != nullptr || Try::MustStop(); }).join();
        CHECK(!other);
        {
            Try late(8192, 3, NowUs());  // its time is over at once
            CHECK(Try::MustStop() && late.outOfTime);
        }
        CHECK(Try::Current() == &open && !open.outOfTime);
    }
    CHECK(!Try::Current() && !Try::MustStop());

    Stats s;
    CHECK(TakeLine(s, 300, 0) == "direct ways of travel plans (300 s, LongSearchNodes 0): 0, ended short in the turn 0 (travel moves 0), on the pool 0 "
        "(300 yd or more 0), second tries 0, won 0, out of time 0, second tries ms total 0.0 longest 0.0, both tries longest 0.0");
    NoteWay(s, true, true, false, 1000.0f);
    NoteWay(s, true, false, true, 1000.0f);
    NoteWay(s, false, false, false, 299.0f); // short, in the turn, a fight or a command
    NoteWay(s, false, false, true, 100.0f);  // short, in the turn, a travel move
    NoteWay(s, false, true, false, 300.0f);  // short, on the pool, far goal
    NoteWay(s, false, true, false, 100.0f);
    NoteWay(s, false, true, true, 2900.0f);  // the pool goes first
    NoteTry(s, true, false, 9000, 12000);
    NoteTry(s, false, true, 30000, 41000);
    NoteTry(s, true, true, 1500, 2000); // near enough when its time ran out: won, not out of time
    NoteNoTime(s);
    CHECK(TakeLine(s, 300, 4096) == "direct ways of travel plans (300 s, LongSearchNodes 4096): 7, ended short in the turn 2 (travel moves 1), on the pool 3 "
        "(300 yd or more 2), second tries 3, won 2, out of time 2, second tries ms total 40.5 longest 30.0, both tries longest 41.0");
    CHECK(TakeLine(s, 300, 0).find("LongSearchNodes 0): 0, ended short in the turn 0") != std::string::npos); // the line takes the counters

    std::printf("%s: %d checks, %d failed\n", failed ? "FAILED" : "ok", checks, failed);
    return failed ? 1 : 0;
}
