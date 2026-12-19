// Tests for runtime/T5Audit.h (T5-W W1: the tiers' key, the interior cache, the pass shape and the reach histogram)
// and the observe-only flag of runtime/T4ParallelAudit.h.
//
// Build: cl /EHsc /std:c++17 /Iruntime tools/test_t5_audit.cpp

#include "../runtime/T4ParallelAudit.h"
#include "../runtime/T5Audit.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots;

// BotManager.cpp's, stubbed: what the deferral helper called.
static int s_asked = 0;
static int s_wouldAsk = 0;
static std::string s_lastWhy;
namespace TortoiseBots { namespace T4 {
void RequestSerialTurn(std::uint32_t, const char* why) { ++s_asked; s_lastWhy = why; }
void NoteWouldAsk(const char* why) { ++s_wouldAsk; s_lastWhy = why; }
} }

static void TestKey()
{
    std::uint64_t const p1 = T5::PackKey(T5::Tier::P1, 1, 0, 440);
    CHECK(T5::KeyTier(p1) == T5::Tier::P1);
    CHECK(T5::KeyMap(p1) == 1 && T5::KeyInstance(p1) == 0 && T5::KeyZone(p1) == 440);
    std::uint64_t const p2 = T5::PackKey(T5::Tier::P2, 0, 3, 12);
    CHECK(T5::KeyTier(p2) == T5::Tier::P2 && T5::KeyMap(p2) == 0 && T5::KeyInstance(p2) == 3);
    CHECK(T5::KeyZone(p2) == 0); // P2 batches by Map: the zone is dropped
    CHECK(T5::PackKey(T5::Tier::P2, 0, 3, 12) == T5::PackKey(T5::Tier::P2, 0, 3, 99));
    CHECK(T5::PackKey(T5::Tier::P1, 0, 0, 12) != T5::PackKey(T5::Tier::P1, 0, 0, 40));
    CHECK(T5::PackKey(T5::Tier::P1, 0, 0, 12) != T5::PackKey(T5::Tier::P1, 1, 0, 12));
    CHECK(T5::PackKey(T5::Tier::P3, 0, 0, 12) == 0 && T5::PackKey(T5::Tier::None, 0, 0, 12) == 0);
    CHECK(p1 != 0 && p2 != 0);
    CHECK(std::string(T5::RestName(T5::Rest::GroupMaps)) == "groupMaps");
    CHECK(std::string(T5::RestName(T5::Rest::Human)) == "human");
    CHECK(std::string(T5::RestName(T5::Rest::Grids)) == "grids");
    // The preload box (coder 2's review): its sample step stays under a grid's side, so no grid it touches is missed.
    for (float const activation : {0.0f, 100.0f, 250.0f, 400.0f, 533.0f, 900.0f})
    {
        float const half = T5::PreloadHalfSide(activation);
        std::uint32_t const steps = T5::PreloadSteps(half);
        CHECK(half >= std::max(activation, T5::kPreloadYd) + T5::kGridCellYd);
        CHECK(2.0f * half / static_cast<float>(steps) < T5::kGridYd);
    }
    CHECK(T5::PreloadSteps(T5::PreloadHalfSide(250.0f)) == 2); // 3 x 3 points at the continents' 250 yd
    for (int i = 1; i < static_cast<int>(T5::Rest::Count); ++i)
        CHECK(std::string(T5::RestName(static_cast<T5::Rest>(i))) != "none"); // every why has a name
}

static void TestCache()
{
    T5::Interior c;
    CHECK(T5::NeedsProbe(c, 0, 0, 10.0f, 10.0f, 1000)); // never probed
    c.valid = true;
    c.mapId = 0;
    c.instanceId = 0;
    c.x = 10.0f;
    c.y = 10.0f;
    c.atMs = 1000;
    CHECK(!T5::NeedsProbe(c, 0, 0, 10.0f, 10.0f, 1000));
    CHECK(!T5::NeedsProbe(c, 0, 0, 30.0f, 30.0f, 2000));        // 28.3 yd: within the margin
    CHECK(T5::NeedsProbe(c, 0, 0, 41.0f, 10.0f, 2000));         // 31 yd moved
    CHECK(T5::NeedsProbe(c, 1, 0, 10.0f, 10.0f, 2000));         // another map
    CHECK(T5::NeedsProbe(c, 0, 2, 10.0f, 10.0f, 2000));         // another Map object
    CHECK(!T5::NeedsProbe(c, 0, 0, 10.0f, 10.0f, 1000 + 59999));
    CHECK(T5::NeedsProbe(c, 0, 0, 10.0f, 10.0f, 1000 + 60000)); // 60 s old
    c.atMs = 0xFFFFFF00u; // wrap
    CHECK(!T5::NeedsProbe(c, 0, 0, 10.0f, 10.0f, 0x100u));
    CHECK(T5::NeedsProbe(c, 0, 0, 10.0f, 10.0f, 0xFFFFFF00u + 60000u));
}

static bool Near(double a, double b) { return std::fabs(a - b) < 1e-9; }

static void TestShape()
{
    T5::PassShape s;
    s.p1 = 40;
    s.p2 = 40;
    s.p3 = 20;
    s.maxP1Batch = 4;
    s.maxP2Batch = 25;
    CHECK(s.Total() == 100);
    // The plan's rule at 4 runners: 40/4 + 40/2 + 20 = 50 turns of time, factor 2.0.
    CHECK(Near(s.PlanTime(4), 50.0));
    CHECK(Near(100.0 / s.PlanTime(4), 2.0));
    // Balanced: P1 max(10, 4) = 10, P2 max(20, 25) = 25 (one continent's batch is longer), + 20 = 55.
    CHECK(Near(s.BalancedTime(4), 55.0));
    // One runner: no gain.
    CHECK(Near(s.PlanTime(1), 100.0));
    // A big P1 batch floors the P1 time.
    s.maxP1Batch = 30;
    CHECK(Near(s.BalancedTime(4), 30.0 + 25.0 + 20.0));
    // The plan's numbers (T5-W): R 533 at 4 runners, P1 37%, P2 63%: about 2.4x.
    T5::PassShape plan;
    plan.p1 = 37;
    plan.p2 = 63;
    CHECK(std::fabs(100.0 / plan.PlanTime(4) - 2.454) < 0.001);
}

static void TestReach()
{
    T5::ReachHist h;
    CHECK(h.Percentile(0.99) == 0 && h.count == 0);
    for (int i = 0; i < 990; ++i)
        h.Add(5.0f);
    for (int i = 0; i < 9; ++i)
        h.Add(40.0f);
    h.Add(700.0f);
    CHECK(h.count == 1000);
    CHECK(h.Percentile(0.99) == 6);    // the 990th lies in [5, 6)
    CHECK(h.Percentile(0.999) == 41);  // the 999th in [40, 41)
    CHECK(h.Percentile(1.0) == 701);
    CHECK(h.maxYd == 700.0f);
    h.Add(5000.0f);                    // over the top bucket
    CHECK(h.Percentile(1.0) == T5::kReachMaxYd + 1 && h.maxYd == 5000.0f);
    h.Add(-3.0f);                      // clamped
    h.Clear();
    CHECK(h.count == 0 && h.Percentile(0.5) == 0 && h.maxYd == 0.0f);
}

// W2b: the world turns' hook-less moves (count and max yd per source).
static void TestReloc()
{
    T5::RelocStats s{};
    s.Add(T5::Reloc::Knockback, 0.0f, 0.0f, 3.0f, 4.0f);   // 5 yd
    s.Add(T5::Reloc::Knockback, 0.0f, 0.0f, 0.0f, 31.25f); // 31.2 yd
    s.Add(T5::Reloc::Jump, 10.0f, 10.0f, 10.0f, 10.0f);    // 0 yd
    CHECK(s.n[0].load() == 2 && s.maxDeciYd[0].load() == 312);
    CHECK(s.n[1].load() == 0 && s.maxDeciYd[1].load() == 0);
    CHECK(s.n[2].load() == 1 && s.maxDeciYd[2].load() == 0);
    CHECK(std::string(T5::RelocName(T5::Reloc::Landing)) == "landing");
}

static void TestObserveFlag()
{
    using namespace TortoiseBots::T4;
    CHECK(!ReportingPhase() && !InParallelBotPhase() && !ObservingPhase());
    CHECK(!DeferToSerialTurn(7, "x") && s_asked == 0 && s_wouldAsk == 0); // off the flag: nothing
    {
        // A dungeon turn (T4): a deferral asks.
        PhaseScope scope("Tanky", 36, 7, 7);
        CHECK(InParallelBotPhase() && ReportingPhase() && !ObservingPhase());
        CHECK(DeferToSerialTurn(7, "unstuck") && s_asked == 1 && s_lastWhy == "unstuck");
    }
    {
        // A world turn in the audit: reports, never defers; the would-ask is counted.
        BotInPhase bot;
        bot.name = "Walker";
        bot.mapId = 1;
        bot.guidLow = 9;
        bot.tier = 1;
        bot.zone = 440;
        PhaseScope scope(bot, true);
        CHECK(ReportingPhase() && ObservingPhase() && !InParallelBotPhase());
        CHECK(PhaseBot().tier == 1 && PhaseBot().zone == 440 && PhaseBot().guidLow == 9);
        CHECK(!DeferToSerialTurn(9, "area trigger") && s_asked == 1 && s_wouldAsk == 1 && s_lastWhy == "area trigger");
        // The phase lock is not taken in an observe-only turn.
        std::unique_lock<std::recursive_mutex> lock = SerialInPhase();
        CHECK(!lock.owns_lock());
        // Another thread has its own flags.
        bool otherReporting = true, otherObserving = true;
        std::thread([&] { otherReporting = ReportingPhase(); otherObserving = ObserveOnlyFlag(); }).join();
        CHECK(!otherReporting && !otherObserving);
    }
    CHECK(!ReportingPhase() && !ObserveOnlyFlag() && PhaseBot().tier == 0);
    {
        // A world turn not observe-only (W3's parallel mode) defers as T4 does.
        BotInPhase bot;
        bot.tier = 2;
        PhaseScope scope(bot, false);
        CHECK(InParallelBotPhase() && !ObservingPhase());
        CHECK(DeferToSerialTurn(9, "owner lookup") && s_asked == 2);
    }
}

int main()
{
    TestKey();
    TestCache();
    TestShape();
    TestReach();
    TestReloc();
    TestObserveFlag();
    std::printf("test_t5_audit: %d checks passed\n", checks);
    return 0;
}
