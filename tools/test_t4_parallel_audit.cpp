// Tests for runtime/T4ParallelAudit.h (T4.0: the phase flag and the per-site line throttle).
//
// Build: cl /EHsc /std:c++17 /Iruntime tools/test_t4_parallel_audit.cpp

#include "../runtime/T4ParallelAudit.h"

#include <cstdio>
#include <cstdlib>
#include <thread>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::T4;

static void TestScope()
{
    CHECK(!InParallelBotPhase());
    {
        PhaseScope scope("Tanky", 36, 7);
        CHECK(InParallelBotPhase());
        CHECK(PhaseBot().mapId == 36 && PhaseBot().instanceId == 7);
        // Another thread has its own flag.
        bool other = true;
        std::thread t([&] { other = InParallelBotPhase(); });
        t.join();
        CHECK(!other);
    }
    CHECK(!InParallelBotPhase());
    CHECK(PhaseBot().name == nullptr && PhaseBot().mapId == 0);
    // Off on an unwind too.
    try
    {
        PhaseScope scope("Tanky", 36, 7);
        throw 1;
    }
    catch (int)
    {
    }
    CHECK(!InParallelBotPhase());
}

static void TestThrottle()
{
    SiteLog s;
    CHECK(NoteHit(s, 1000));            // the first hit: a line
    CHECK(!NoteHit(s, 2000));
    CHECK(!NoteHit(s, 1000 + kLogEveryMs - 1));
    CHECK(s.hits == 3 && s.sinceLine == 3);
    s.sinceLine = 0;                    // the line was written
    CHECK(NoteHit(s, 1000 + kLogEveryMs));
    CHECK(s.hits == 4 && s.sinceLine == 1);
    // The clock wraps.
    SiteLog w;
    CHECK(NoteHit(w, 0xFFFFFF00u));
    CHECK(!NoteHit(w, 0x00000100u));
    CHECK(NoteHit(w, 0xFFFFFF00u + kLogEveryMs));
}

// T4.2: the turns that would change a master stay serial; a bound bot, a leader and a lone bot without a master do not.
static void TestMasterChangePending()
{
    CHECK(MasterChangePending(false, false, true, false, false));  // fresh in a group: adopts the leader
    CHECK(!MasterChangePending(false, false, true, true, false));  // the leader itself
    CHECK(!MasterChangePending(false, false, false, false, false)); // alone, no master
    CHECK(!MasterChangePending(true, true, true, false, false));   // bound to the leader already
    CHECK(MasterChangePending(true, false, true, false, false));   // a master that is not the leader: strip or rebind
    CHECK(MasterChangePending(true, false, false, false, false));  // a master and no group: strip
    // A human in the group: never eligible. Bot leader, human member, master = the bot leader: the turn rebinds to
    // the human (GetGroupMaster prefers a real player); the bot leader itself hands the lead over.
    CHECK(MasterChangePending(true, true, true, false, true));
    CHECK(MasterChangePending(false, false, true, true, true));
}

int main()
{
    TestMasterChangePending();
    TestScope();
    TestThrottle();
    std::printf("test_t4_parallel_audit: %d checks passed\n", checks);
    return 0;
}
