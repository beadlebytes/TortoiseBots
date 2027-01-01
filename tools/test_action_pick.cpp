// Standalone test for the cheaper queueing of a bot's actions (ai/playerbot/policy/engine/ActionPickPolicy.h,
// AiPlayerbot.ActionPickCache, ActionPickSkipTriggers and ActionPickCompare).
// Covers: the relevance an action is queued with, for every kind of push, against the old rules; what a second request
// changes on a queued action; the counters, the longest queue, the limit on "differ" lines; the log line prints every
// field also when 0, and starts again after each window.
// Not covered here: the queue itself needs the server's types. ActionPickCompare checks it on live bots.
//
// Build and run:
//   cl /std:c++17 /W4 /EHsc tools/test_action_pick.cpp   (or g++ -std=c++17 -Wall -Wextra)
//   test_action_pick

#include "../ai/playerbot/policy/engine/ActionPickPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

using namespace ai::actionpick;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Has(std::string const& line, char const* text) { return line.find(text) != std::string::npos; }

// The rules as Engine::MultiplyAndPush had them before the change.
static PushAt OldRules(float own, float forced, char const* pushType)
{
    bool shouldPush = false;
    float k = own;
    if (forced > 0.0f)
        k = forced;
    else if (std::strcmp(pushType, "default") == 0)
    {
        k -= 200.0f;
        shouldPush = true;
    }
    else if (std::strcmp(pushType, "prereq") == 0 || std::strcmp(pushType, "alt") == 0 || std::strcmp(pushType, "again") == 0)
    {
        k = forced;
        shouldPush = true;
    }
    if (!shouldPush)
        shouldPush = k > 0.0f;
    return {k, shouldPush};
}

int main()
{
    // relevance: every kind of push, with relevances below, at and above 0
    float const values[] = {-200.0f, -1.0f, 0.0f, 0.03f, 1.0f, 99.5f, 300.0f};
    for (char const* const type : {"trigger", "default", "prereq", "alt", "again", "cont"})
        for (float const own : values)
            for (float const forced : values)
            {
                PushAt const now = RelevanceFor(own, forced, type), before = OldRules(own, forced, type);
                CHECK(now.push == before.push);
                CHECK(now.relevance == before.relevance);
            }
    CHECK(!RelevanceFor(0.0f, 0.0f, "trigger").push);
    CHECK(RelevanceFor(1.0f, 0.0f, "default").relevance == -199.0f);
    CHECK(RelevanceFor(1.0f, -0.5f, "prereq").push); // a prerequisite is queued also at a relevance below 0

    // asked for again
    CHECK(AskedAgain(10.0f, 11.0f, false).raise);
    CHECK(!AskedAgain(10.0f, 10.0f, false).raise); // the same relevance keeps the first event
    CHECK(!AskedAgain(10.0f, 9.0f, false).raise);
    CHECK(AskedAgain(10.0f, 9.0f, false).rearm); // also a lower request re-arms the prerequisites
    CHECK(!AskedAgain(10.0f, 11.0f, true).rearm);

    // an empty window prints every field
    std::string line = TakeLine();
    for (char const* const field : {"cache=0 ", "skipTriggers=0 ", "compare=0 ", "passes=0 ", "pushes=0 ", "duplicates=0 ",
        "skipped=0 ", "queueTurns=0 ", "queueAvg=0.0 ", "queueMax=0 ", "cmpCombat=0 ", "cmpNonCombat=0 ", "cmpDead=0 ",
        "cmpReaction=0 ", "cmpDungeon=0 ", "cmpTown=0 ", "cmpSteps=0 ", "cmpDiffer=0 ", "cmpSkippedFired=0 ", "cmpMarks=0"})
        CHECK(Has(line, field));

    // counts of several threads add up, and a flush empties the engine's own counts
    Cache().store(1);
    std::vector<std::thread> threads;
    for (uint64_t t = 1; t <= 4; ++t)
        threads.emplace_back([t]
        {
            for (int i = 0; i < 1000; ++i)
            {
                Counts counts;
                counts.pushes = 2;
                counts.duplicates = 3;
                counts.skipped = 4;
                Flush(counts);
                if (counts.pushes || counts.duplicates || counts.skipped)
                    std::abort();
                NoteQueue(t * 10);
            }
        });
    for (std::thread& thread : threads)
        thread.join();
    TheStats().compared[3].fetch_add(7);
    line = TakeLine();
    CHECK(Has(line, "cache=1 "));
    CHECK(Has(line, "passes=4000 pushes=8000 duplicates=12000 skipped=16000 queueTurns=4000 queueAvg=25.0 queueMax=40 "));
    CHECK(Has(line, "cmpReaction=7 "));
    CHECK(Has(TakeLine(), "passes=0 pushes=0 duplicates=0 skipped=0 queueTurns=0 queueAvg=0.0 queueMax=0 "));

    // the longest line still fits
    for (std::atomic<uint64_t>* const value : {&TheStats().passes, &TheStats().pushes, &TheStats().duplicates,
        &TheStats().skipped, &TheStats().queueTurns, &TheStats().queueSum, &TheStats().queueMax, &TheStats().compared[0],
        &TheStats().compared[1], &TheStats().compared[2], &TheStats().compared[3], &TheStats().comparedDungeon, &TheStats().comparedTown,
        &TheStats().steps, &TheStats().differ, &TheStats().skippedFired, &TheStats().marks})
        value->store(~uint64_t(0));
    CHECK(Has(TakeLine(), "cmpMarks=18446744073709551615"));

    // "differ" lines: the first few of each window
    uint64_t lines = 0;
    for (int i = 0; i < 50; ++i)
        lines += LineDue(KIND_MARK) ? 1 : 0;
    CHECK(lines == DIFFER_LINES);
    CHECK(LineDue(KIND_QUEUE)); // a flood of one kind leaves room for the others
    TakeLine();
    CHECK(LineDue(KIND_MARK));

    // timing: every way comes equally often at each place, and after each other way
    int at[WAYS][WAYS] = {}, after[WAYS][WAYS] = {};
    for (uint64_t n = 0; n < WAYS; ++n)
    {
        int seen = 0;
        for (int place = 0; place < WAYS; ++place)
        {
            int const way = WayAt(n, place);
            CHECK(way >= 0 && way < WAYS);
            seen |= 1 << way;
            ++at[way][place];
            if (place)
                ++after[way][WayAt(n, place - 1)];
        }
        CHECK(seen == 15);
    }
    for (int way = 0; way < WAYS; ++way)
        for (int place = 0; place < WAYS; ++place)
            CHECK(at[way][place] == 1);
    for (int way = 0; way < WAYS; ++way)
        for (int before = 0; before < WAYS; ++before)
            CHECK(after[way][before] == (way == before ? 0 : 1));

    Compare().store(0);
    CHECK(TakeTimeLine().empty());
    Compare().store(2);
    CHECK(Has(TakeTimeLine(), "decisions=0 interrupted=0 oldNs=0.0 cacheNs=0.0 skipNs=0.0 bothNs=0.0"));
    NoteTimed({400, 200, 300, 100});
    NoteTimed({600, 300, 400, 200});
    NoteTimed({600, 300, MAX_TIMED_NS + 1, 200}); // interrupted: none of its four times counts
    CHECK(Has(TakeTimeLine(), "decisions=2 interrupted=1 oldNs=500.0 cacheNs=250.0 skipNs=350.0 bothNs=150.0"));
    CHECK(Has(TakeTimeLine(), "decisions=0 interrupted=0 "));

    std::printf("test_action_pick: %d checks passed\n", checks);
    return 0;
}
