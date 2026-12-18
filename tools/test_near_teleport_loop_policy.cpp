// Tests for runtime/NearTeleportLoopPolicy.h (R105 2026-12-18: lead bots acked near teleports to their own spot
// 8 a second for 15 min).
//
// Build: cl /EHsc /std:c++17 /Iruntime tools/test_near_teleport_loop_policy.cpp

#include "../runtime/NearTeleportLoopPolicy.h"

#include <cstdio>
#include <cstdlib>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::NearTeleportLoop;

static Ack Own(std::uint32_t nowMs, float x = -73.0f, float y = -404.0f, float z = 56.3f)
{
    return Ack{x, y, z, x, y, z + 0.2f, nowMs};
}

static void TestLoopIsReported()
{
    State s;
    std::uint32_t now = 1000;
    for (std::uint32_t i = 1; i < kLoopAcks; ++i, now += 125)
        CHECK(Note(s, Own(now)) == Step::None);
    CHECK(s.count == kLoopAcks - 1 && s.firstMs == 1000);
    CHECK(Note(s, Own(now)) == Step::Report);
    CHECK(s.loops == 1 && s.count == 0);
    // It goes on: reported again after kLoopAcks more.
    now += 125;
    std::uint32_t reports = 0;
    for (std::uint32_t i = 0; i < kLoopAcks; ++i, now += 125)
        reports += Note(s, Own(now)) == Step::Report ? 1u : 0u;
    CHECK(reports == 1 && s.loops == 2);
}

static void TestRealTeleportsAreNoLoop()
{
    State s;
    std::uint32_t now = 1000;
    // A summon or a hop: the bot lands away from where it stood.
    for (std::uint32_t i = 0; i < kLoopAcks * 3; ++i, now += 125)
        CHECK(Note(s, Ack{0.0f, 0.0f, 0.0f, 10.0f + i, 0.0f, 0.0f, now}) == Step::None);
    CHECK(s.loops == 0);
    // One real teleport in the middle of a run of own-spot acks starts the count over.
    for (std::uint32_t i = 0; i < kLoopAcks - 1; ++i, now += 125)
        Note(s, Own(now));
    Note(s, Ack{-73.0f, -404.0f, 56.3f, -50.0f, -404.0f, 56.3f, now});
    CHECK(s.count == 0);
    CHECK(Note(s, Own(now += 125)) == Step::None && s.count == 1);
}

static void TestGapsAndSpots()
{
    State s;
    std::uint32_t now = 1000;
    // Own-spot acks far apart in time (a stay snap now and then): no loop.
    for (std::uint32_t i = 0; i < kLoopAcks * 2; ++i, now += kGapMs + 1)
        CHECK(Note(s, Own(now)) == Step::None);
    CHECK(s.loops == 0 && s.count == 1);
    // Own-spot acks on a new spot each time (a bot inching along by tiny teleports): no loop.
    State t;
    for (std::uint32_t i = 0; i < kLoopAcks * 2; ++i, now += 125)
        CHECK(Note(t, Own(now, -73.0f + 2.0f * i)) == Step::None);
    CHECK(t.loops == 0);
    // Just inside the same-spot radius counts as the same spot.
    State u;
    for (std::uint32_t i = 0; i < kLoopAcks; ++i, now += 125)
        Note(u, Own(now, -73.0f + (i % 2 ? 0.5f : 0.0f)));
    CHECK(u.loops == 1);
}

static void TestLogThrottle()
{
    CHECK(LogLoop(1, false) && !LogLoop(2, false) && LogLoop(kLogEveryLoops, false) && !LogLoop(kLogEveryLoops + 1, false));
    CHECK(LogLoop(2, true) && LogLoop(7, true));
}

int main()
{
    TestLoopIsReported();
    TestRealTeleportsAreNoLoop();
    TestGapsAndSpots();
    TestLogThrottle();
    std::printf("near teleport loop: %d checks passed\n", checks);
    return 0;
}
