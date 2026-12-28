// Tests for runtime/WalkTestTrailPolicy.h (2026-12-27: the walk test's finer trail and arrival distance).
//
// Build: cl /EHsc /std:c++17 /Iruntime tools/test_walktest_trail_policy.cpp

#include "../runtime/WalkTestTrailPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::WalkTestTrail;

struct Line { uint32_t ms; float at; };

// A straight walk of `yards` at 7 yd/s, looked at every tickMs, with the test's own lines (each second: 2 s or 10 yd
// since the last line) beside the finer ones, the order UpdateWalkTest runs them in.
static std::vector<Line> Walk(Settings const& s, float yards, uint32_t tickMs)
{
    std::vector<Line> lines{ { 0, 0.0f } };
    uint32_t sinceCheck = 0;
    for (uint32_t now = tickMs; ; now += tickMs)
    {
        float const at = std::fmin(yards, 7.0f * now / 1000.0f);
        if (NearLineDue(s, now - lines.back().ms, at, yards - at))
            lines.push_back({ now, at });
        sinceCheck += tickMs;
        if (sinceCheck >= 1000)
        {
            sinceCheck = 0;
            if (now - lines.back().ms >= 2000 || at - lines.back().at >= 10.0f)
                lines.push_back({ now, at });
            if (at >= yards)
                return lines;
        }
    }
}

int main()
{
    // 0 adds no line: the same file as a walk with the old rule alone.
    Settings const off = Clean(0, 15.0f, 12.0f);
    CHECK(!off.wake && !Clean(250, 15.0f, 2.0f).wake); // off unless the setting says so
    CHECK(!off.cleanStart && !Clean(250, 15.0f, 2.0f).cleanStart);
    for (uint32_t age : { 0u, 1u, 2u, 59u, 3600u, 86399u, 86400u })
        CHECK(AgeSec([age](uint32_t sec) { return age >= sec; }) == age);
    CHECK(AgeSec([](uint32_t) { return true; }) == kMaxAgeSec);
    CHECK(!NearLineDue(off, 100000, 0.0f, 0.0f));
    for (Line const& line : Walk(off, 200.0f, 50))
        CHECK(line.ms % 1000 == 0);

    // 250 ms: gaps of at most .35 s in the first and last 15 yd, at the server's 50 ms step and a slow 100 ms one,
    // and the old spacing in between.
    Settings const fine = Clean(250, 15.0f, 2.0f);
    for (uint32_t tick : { 50u, 100u })
    {
        std::vector<Line> const lines = Walk(fine, 200.0f, tick);
        std::size_t inside = 0, between = 0;
        for (std::size_t i = 1; i < lines.size(); ++i)
        {
            bool const first = lines[i].at <= 15.0f, last = lines[i - 1].at >= 185.0f;
            if (first || last)
            {
                CHECK(lines[i].ms - lines[i - 1].ms <= 350);
                ++inside;
            }
            else
                ++between;
        }
        CHECK(inside >= 14 && between <= 22);
    }

    CHECK(NearLineDue(fine, 250, 15.0f, 500.0f) && NearLineDue(fine, 250, 500.0f, 15.0f));
    CHECK(!NearLineDue(fine, 249, 0.0f, 0.0f) && !NearLineDue(fine, 5000, 15.1f, 15.1f));

    // The old arrival rule at 12; tighter in height and from the centre below it.
    CHECK(off.arriveYd == 12.0f && !FromCentre(off) && ArriveHeight(off) == 10.0f);
    CHECK(fine.arriveYd == 2.0f && FromCentre(fine) && ArriveHeight(fine) == 2.0f);

    // The spot aimed at: as before at 12 (and at anything from 10 up), half the arrival distance below; logged only off the defaults.
    CHECK(AimRadius(off, 5.0f) == 5.0f && AimRadius(fine, 5.0f) == 1.0f && AimRadius(Clean(0, 15, 11), 5.0f) == 5.0f);
    CHECK(!LogAim(off) && LogAim(fine) && LogAim(Clean(250, 15, 12)) && LogAim(Clean(0, 15, 2)));

    // The start height. A lookup from z sees the highest floor at or below z + 2, as the core's does.
    {
        std::vector<float> floors;
        auto const from = [&floors](float z)
        {
            float best = -200000.0f;
            for (float const f : floors)
                if (f <= z + 2.0f && f > best)
                    best = f;
            return best;
        };
        auto const at = [](float a, float b) { return std::fabs(a - b) < 0.001f; };
        floors = { 100.0f, 105.0f };          // a room with a floor above: the farmhouse
        CHECK(at(StartHeight(off, 100.0f, from), 105.5f) && at(StartHeight(fine, 100.0f, from), 100.5f));
        for (float over = 1.1f; over < 8.0f; over += 0.1f) // a beam at any height over the room
        {
            floors = { 100.0f, 100.0f + over };
            CHECK(at(StartHeight(fine, 100.0f, from), 100.5f));
        }
        floors = { 100.8f };                  // the list a little low
        CHECK(at(StartHeight(fine, 100.0f, from), 101.3f) && at(StartHeight(off, 100.0f, from), 101.3f));
        floors = { 101.5f };                  // the list under the only ground: up onto it, as before
        CHECK(at(StartHeight(fine, 100.0f, from), 102.0f) && at(StartHeight(off, 100.0f, from), 102.0f));
        floors = { 90.0f };                   // the list in the air: down to the ground, as before
        CHECK(at(StartHeight(fine, 100.0f, from), 90.5f) && at(StartHeight(off, 100.0f, from), 90.5f));
        floors = { 80.0f };
        CHECK(at(StartHeight(fine, 100.0f, from), 100.0f) && at(StartHeight(off, 100.0f, from), 100.0f));
        floors = {};
        CHECK(at(StartHeight(fine, 100.0f, from), 100.0f) && at(StartHeight(off, 100.0f, from), 100.0f));
    }

    // Odd values.
    CHECK(Clean(-5, 15, 12).nearMs == 0 && Clean(1, 15, 12).nearMs == 50 && Clean(9000, 15, 12).nearMs == 2000);
    CHECK(Clean(250, -1, 12).nearYd == 0.0f && Clean(250, 900, 12).nearYd == 100.0f);
    CHECK(Clean(250, 15, 0).arriveYd == 1.0f && Clean(250, 15, 900).arriveYd == 50.0f);
    CHECK(Clean(250, std::nanf(""), std::nanf("")).nearYd == 0.0f && Clean(0, 0, std::nanf("")).arriveYd == 12.0f);

    std::printf("walktest trail policy: %d checks passed\n", checks);
    return 0;
}
