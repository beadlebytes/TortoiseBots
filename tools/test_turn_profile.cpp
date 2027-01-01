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

// Names asked for by kind and name are listed also below the cut, in order of cost; one that never ran is not.
static void TestReportAlwaysLists()
{
    Begin(true);
    Named a{"a"}, b{"b"}, c{"c"}, d{"d"};
    { ObjectScope scope(&a, KIND_VALUE); Spin(1); }
    { ObjectScope scope(&b, KIND_VALUE); Spin(7); }
    { ObjectScope scope(&c, KIND_VALUE); Spin(3); }
    { ObjectScope scope(&d, KIND_VALUE); Spin(5); }
    uint64_t total = 0;
    std::vector<ReportLine> const lines = TakeReport(1, total, {{'V', "a"}, {'V', "c"}, {'T', "d"}, {'V', "none"}});
    CHECK(lines.size() == 3);
    CHECK(lines[0].name == "b" && lines[1].name == "c" && lines[2].name == "a");
}

// A sequence times back-to-back stretches of one function; a timed call inside
// a stretch is taken out of that stretch's self time, and the stretches end
// when the sequence goes out of scope or is stopped.
static void TestSequenceTimesConsecutiveStretches()
{
    Begin(true);
    Named inner{"seq inner"};
    static uint16_t turnSlot = 0, firstSlot = 0, secondSlot = 0;
    {
        SectionScope turn(turnSlot, "seq turn");
        SectionSequence sequence;
        sequence.Next(firstSlot, "seq first");
        Spin(2);
        sequence.Next(secondSlot, "seq second");
        Spin(1);
        { ObjectScope scope(&inner, KIND_VALUE); Spin(4); }
        sequence.Stop();
        sequence.Stop();
        Spin(1);
    }
    uint64_t total = 0;
    std::vector<ReportLine> const lines = TakeReport(10, total);
    ReportLine const* first = Find(lines, 'S', "seq first");
    ReportLine const* second = Find(lines, 'S', "seq second");
    ReportLine const* turn = Find(lines, 'S', "seq turn");
    ReportLine const* value = Find(lines, 'V', "seq inner");
    CHECK(first && second && turn && value);
    CHECK(first->calls == 1 && second->calls == 1);
    CHECK(first->selfUs >= 2000 && first->selfUs < 4000);
    CHECK(second->selfUs >= 1000 && second->selfUs < 3000);
    CHECK(second->inclusiveUs >= second->selfUs + value->inclusiveUs);
    CHECK(turn->selfUs >= 1000 && turn->selfUs < 3000);
    CHECK(total + 4 >= turn->inclusiveUs && total <= turn->inclusiveUs + 4);

    // Off: nothing is entered, and Stop on an idle sequence is harmless.
    Begin(false);
    {
        SectionSequence sequence;
        sequence.Next(firstSlot, "seq first");
        Spin(1);
    }
    Begin(true);
    uint64_t again = 0;
    CHECK(TakeReport(10, again).empty());
    End();
}

static void TestRenameBooksTheWholeCall()
{
    Begin(true);
    static uint16_t turnSlot = 0, refusedSlot = 0, jumpedSlot = 0, innerSlot = 0;
    for (bool const jumps : {false, true, true})
    {
        SectionScope turn(turnSlot, "rename turn");
        SectionScope attempt(refusedSlot, "rename refused");
        { SectionScope inner(innerSlot, "rename inner"); Spin(1); }
        if (jumps)
            attempt.Rename(jumpedSlot, "rename jumped");
    }
    uint64_t total = 0;
    uint64_t refused = 0, jumped = 0, inner = 0, turns = 0;
    for (ReportLine const& line : TakeReport(10, total))
    {
        if (line.name == "rename refused") refused = line.calls;
        if (line.name == "rename jumped") jumped = line.calls;
        if (line.name == "rename inner") inner = line.calls;
        if (line.name == "rename turn") turns = line.calls;
    }
    CHECK(refused == 1 && jumped == 2 && inner == 3 && turns == 3);

    // Off: nothing was entered, so nothing is renamed.
    Begin(false);
    {
        SectionScope attempt(refusedSlot, "rename refused");
        attempt.Rename(jumpedSlot, "rename jumped");
    }
    Begin(true);
    CHECK(TakeReport(10, total).empty());
    End();
}

int main()
{
    TestOffRecordsNothing();
    TestSelfTimeExcludesNestedCalls();
    TestSameNameSharesASlotPerKind();
    TestOtherThreadIsNotTimed();
    TestReportIsCappedAndResets();
    TestReportAlwaysLists();
    TestSequenceTimesConsecutiveStretches();
    TestRenameBooksTheWholeCall();
    std::printf("test_turn_profile: %d checks passed\n", checks);
    return 0;
}
