// Standalone regression test for the turn profile (ai/playerbot/TurnProfile.h).
// Exercises the rules that must not regress: nothing is recorded while off,
// self time excludes timed calls made inside (so the figures add up),
// inclusive time contains them, a name maps to one slot per kind, a call from
// another thread is not timed, and a report empties the counters.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra -pthread tools/test_turn_profile.cpp -o /tmp/test_turn_profile
//   /tmp/test_turn_profile

#include "../ai/playerbot/TurnProfile.h"

#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace ai::turnprof;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

struct Named
{
    std::string name;
    uint16_t turnProfSlot = 0;
    std::string getName() { return name; }
};

static void Spin(int ms)
{
    int64_t const until = NowNs() + int64_t(ms) * 1000000;
    while (NowNs() < until) {}
}

static ReportLine const* Find(std::vector<ReportLine> const& lines, char kind, char const* name)
{
    for (ReportLine const& line : lines)
        if (line.kind == kind && line.name == name)
            return &line;
    return nullptr;
}

static void TestOffRecordsNothing()
{
    Begin(false);
    Named value{"off value"};
    {
        ObjectScope scope(&value, KIND_VALUE);
        Spin(1);
    }
    CHECK(value.turnProfSlot == 0);
    uint64_t total = 0;
    CHECK(TakeReport(10, total).empty());
    CHECK(total == 0);
}

static void TestSelfTimeExcludesNestedCalls()
{
    Begin(true);
    Named outer{"outer"};
    Named inner{"inner"};
    static uint16_t turnSlot = 0;
    {
        SectionScope turn(turnSlot, "turn");
        Spin(2);
        {
            ObjectScope a(&outer, KIND_TRIGGER);
            Spin(4);
            {
                ObjectScope b(&inner, KIND_VALUE);
                Spin(8);
            }
        }
    }
    uint64_t total = 0;
    std::vector<ReportLine> const lines = TakeReport(10, total);
    ReportLine const* turn = Find(lines, 'S', "turn");
    ReportLine const* trig = Find(lines, 'T', "outer");
    ReportLine const* val = Find(lines, 'V', "inner");
    CHECK(turn && trig && val);
    CHECK(turn->calls == 1 && trig->calls == 1 && val->calls == 1);
    // Largest self time first.
    CHECK(lines[0].name == "inner");
    // Self times: ~8, ~4, ~2 ms; generous bounds for a busy machine.
    CHECK(val->selfUs >= 8000 && val->selfUs < 16000);
    CHECK(trig->selfUs >= 4000 && trig->selfUs < 8000);
    CHECK(turn->selfUs >= 2000 && turn->selfUs < 4000);
    // Inclusive contains the nested calls.
    CHECK(trig->inclusiveUs >= trig->selfUs + val->inclusiveUs);
    CHECK(turn->inclusiveUs >= 14000);
    // Self times add up to the whole turn (to rounding).
    CHECK(total + 3 >= turn->inclusiveUs && total <= turn->inclusiveUs + 3);
}

static void TestSameNameSharesASlotPerKind()
{
    Begin(true);
    Named first{"shared"};
    Named second{"shared"};
    Named asAction{"shared"};
    { ObjectScope scope(&first, KIND_VALUE); }
    { ObjectScope scope(&second, KIND_VALUE); }
    { ObjectScope scope(&asAction, KIND_ACTION); }
    CHECK(first.turnProfSlot != 0);
    CHECK(first.turnProfSlot == second.turnProfSlot);
    CHECK(asAction.turnProfSlot != first.turnProfSlot);
    uint64_t total = 0;
    std::vector<ReportLine> const lines = TakeReport(10, total);
    ReportLine const* value = Find(lines, 'V', "shared");
    ReportLine const* action = Find(lines, 'A', "shared");
    CHECK(value && value->calls == 2);
    CHECK(action && action->calls == 1);
}

static void TestOtherThreadIsNotTimed()
{
    Begin(true);
    Named value{"threaded"};
    std::thread other([&value]()
    {
        ObjectScope scope(&value, KIND_VALUE);
    });
    other.join();
    CHECK(value.turnProfSlot == 0);
    uint64_t total = 0;
    CHECK(TakeReport(10, total).empty());
}

static void TestReportIsCappedAndResets()
{
    Begin(true);
    Named a{"a"}, b{"b"}, c{"c"};
    { ObjectScope scope(&a, KIND_VALUE); Spin(1); }
    { ObjectScope scope(&b, KIND_VALUE); Spin(3); }
    { ObjectScope scope(&c, KIND_VALUE); Spin(2); }
    uint64_t total = 0;
    std::vector<ReportLine> const lines = TakeReport(2, total);
    CHECK(lines.size() == 2);
    CHECK(lines[0].name == "b" && lines[1].name == "c");
    // The total still counts the line that was cut.
    CHECK(total >= lines[0].selfUs + lines[1].selfUs + 1000);
    uint64_t again = 0;
    CHECK(TakeReport(10, again).empty());
    CHECK(again == 0);
}

int main()
{
    TestOffRecordsNothing();
    TestSelfTimeExcludesNestedCalls();
    TestSameNameSharesASlotPerKind();
    TestOtherThreadIsNotTimed();
    TestReportIsCappedAndResets();
    std::printf("test_turn_profile: %d checks passed\n", checks);
    return 0;
}
