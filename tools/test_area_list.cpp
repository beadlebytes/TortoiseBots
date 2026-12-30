// AreaList.h: reading a setting by area, which entry counts at a place, the smaller of a way's two ends, and the shared list.
//   cl /std:c++17 /EHsc /I. tools/test_area_list.cpp && test_area_list.exe
#define near // as the Windows headers have them
#define far
#include "ai/playerbot/policy/travel/AreaList.h"
#undef near
#undef far
#include <cstdio>
#include <thread>

using namespace ai::AreaList;
static int failed = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

int main()
{
    // Western Plaguelands 28 with the Weeping Cave 198 and Caer Darrow 2298, Eastern Plaguelands 139.
    Place const zone{{28}}, cave{{198, 28}}, darrow{{2298, 28}}, outside{{139}}, unknown{};
    Place const deep{{5017, 5016, 5015}}; // three levels
    CHECK(zone.Zone() == 28 && cave.Zone() == 28 && deep.Zone() == 5015 && unknown.Zone() == 0);

    std::vector<std::string> bad;
    // Empty: the world-wide number everywhere.
    for (char const* text : {"", " ", "\"\"", " , ,"})
        CHECK(Parse(text, bad).empty() && bad.empty());
    CHECK(ValueForWay({}, cave, outside, 0) == 0 && ValueForWay({}, cave, outside, 4096) == 4096);

    // A zone's entry holds for its subzones; a way with one end outside takes the world-wide number when that is smaller.
    List const plague = Parse("28:4096", bad);
    CHECK(plague.size() == 1 && plague[0].area == 28 && plague[0].value == 4096 && bad.empty());
    CHECK(ValueAt(plague, zone, 0) == 4096 && ValueAt(plague, cave, 0) == 4096);
    CHECK(ValueAt(plague, outside, 0) == 0 && ValueAt(plague, unknown, 0) == 0);
    CHECK(ValueForWay(plague, cave, zone, 0) == 4096);
    CHECK(ValueForWay(plague, cave, outside, 0) == 0 && ValueForWay(plague, outside, cave, 0) == 0);
    CHECK(ValueForWay(plague, outside, outside, 0) == 0 && ValueForWay(plague, unknown, zone, 0) == 0);
    CHECK(ValueForWay(plague, cave, outside, 8192) == 4096 && ValueForWay(plague, outside, outside, 8192) == 8192);

    // A subzone before its zone, in any order, on or off.
    List const without = Parse(" 2298 : 0 , \"28:4096\" ", bad);
    CHECK(without.size() == 2 && bad.empty());
    CHECK(ValueAt(without, darrow, 0) == 0 && ValueAt(without, cave, 0) == 4096);
    CHECK(ValueForWay(without, cave, darrow, 0) == 0 && ValueForWay(without, darrow, cave, 0) == 0);
    List const only = Parse("28:0,198:4096", bad);
    CHECK(ValueAt(only, cave, 0) == 4096 && ValueAt(only, zone, 8192) == 0);

    // 0 in the list with the world on.
    List const off = Parse("28:0", bad);
    CHECK(ValueForWay(off, cave, zone, 4096) == 0 && ValueForWay(off, outside, cave, 4096) == 0);
    CHECK(ValueForWay(off, outside, outside, 4096) == 4096);

    // Three levels: the innermost entry counts.
    CHECK(ValueAt(Parse("5015:1", bad), deep, 9) == 1 && ValueAt(Parse("5015:1,5016:2", bad), deep, 9) == 2);
    CHECK(ValueAt(Parse("5015:1,5016:2,5017:3", bad), deep, 9) == 3 && bad.empty());

    // Bad entries are named, the good ones count. The first of two for one area stays.
    List const mixed = Parse("28:4096,abc,139,139:,:5,0:7,-1:4,4:-1,1:2:3,1.5:2,28:0,1234567890:1,12:1234567890,33:2048", bad);
    CHECK(mixed.size() == 2 && ValueAt(mixed, zone, 0) == 4096 && mixed[1].area == 33 && mixed[1].value == 2048);
    std::vector<std::string> const expected = {"abc", "139", "139:", ":5", "0:7", "-1:4", "4:-1", "1:2:3", "1.5:2", "28:0",
        "1234567890:1", "12:1234567890"};
    CHECK(bad == expected);

    // The shared list: null when empty; a reader keeps its copy through a change.
    Shared shared;
    CHECK(!shared.Get() && shared.Size() == 0);
    shared.Set(plague);
    std::shared_ptr<List const> const kept = shared.Get();
    CHECK(shared.Size() == 1 && kept && (*kept)[0].value == 4096);
    shared.Set({});
    CHECK(!shared.Get() && shared.Size() == 0 && (*kept)[0].value == 4096);
    std::atomic<bool> stop{false}, wrong{false};
    std::thread reader([&] {
        while (!stop.load())
            if (std::shared_ptr<List const> const now = shared.Get())
                if (now->size() != (*now)[0].value)
                    wrong.store(true);
    });
    for (int i = 0; i < 20000; ++i)
        shared.Set(i % 3 ? List(i % 3, Entry{28, static_cast<std::uint32_t>(i % 3)}) : List{});
    stop.store(true);
    reader.join();
    CHECK(!wrong.load());

    std::printf("%s: %d checks, %d failed\n", failed ? "FAILED" : "ok", checks, failed);
    return failed ? 1 : 0;
}
