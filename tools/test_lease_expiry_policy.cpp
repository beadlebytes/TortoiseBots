// Tests for runtime/LeaseExpiryPolicy.h (AiPlayerbot.LeaseScanWhenDue): a made-up lease list run both ways side by side.
// The list is a copy of BotActivityLeaseManager's; test_lease_expiry_wiring.py checks the real one's calls.
// Build: cl /EHsc /std:c++17 tools/test_lease_expiry_policy.cpp
#include "../runtime/LeaseExpiryPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <utility>
#include <vector>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots;

// The map part of BotActivityLeaseManager.
struct Leases
{
    bool whenDue = false;
    uint32_t nowMs = 0;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> held; // guid -> acquired, duration
    LeaseExpiry::Earliest earliest;
    LeaseExpiry::Counts counts;

    void Take(uint32_t guid, uint32_t durationMs)
    {
        held[guid] = { nowMs, durationMs };
        earliest.Taken(durationMs);
    }
    std::vector<uint32_t> Update(uint32_t diffMs)
    {
        std::vector<uint32_t> ended;
        nowMs += diffMs;
        earliest.Pass(diffMs);
        ++counts.updates;
        if (whenDue && !earliest.Due())
            return ended;
        ++counts.scans;
        earliest.Begin();
        for (auto it = held.begin(); it != held.end(); )
        {
            uint32_t const overMs = LeaseExpiry::OverMs(nowMs, it->second.first, it->second.second);
            if (!overMs)
            {
                earliest.Left(nowMs, it->second.first, it->second.second);
                ++it;
                continue;
            }
            ++counts.ends;
            counts.late += overMs > diffMs ? 1 : 0;
            ended.push_back(it->first);
            it = held.erase(it);
        }
        return ended;
    }
};

// Both ways on the same takes, renewals and releases. flip: the second one changes the switch now and then.
static void SideBySide(unsigned seed, uint32_t startMs, bool flip)
{
    std::mt19937 random(seed);
    Leases each, due;
    due.whenDue = true;
    each.nowMs = due.nowMs = startMs;
    for (uint32_t guid = 1; guid <= 400; ++guid)
    {
        each.Take(guid, 0);
        due.Take(guid, 0);
    }
    for (int update = 0; update < 40000; ++update)
    {
        if (random() % 20 == 0)
        {
            uint32_t const guid = 1 + random() % 500;
            uint32_t const kinds[] = { 0, 1, 50, 120000, 600000, 1800000 };
            uint32_t const durationMs = kinds[random() % 6];
            each.Take(guid, durationMs);
            due.Take(guid, durationMs);
        }
        if (random() % 50 == 0)
        {
            uint32_t const guid = 1 + random() % 500;
            each.held.erase(guid);
            due.held.erase(guid);
        }
        if (flip && random() % 1000 == 0)
            due.whenDue = !due.whenDue;
        uint32_t const diffMs = random() % 100 == 0 ? 700 : 40 + random() % 30;
        CHECK(each.Update(diffMs) == due.Update(diffMs));
    }
    CHECK(each.held == due.held);
    CHECK(each.counts.ends > 100 && each.counts.ends == due.counts.ends);
    CHECK(each.counts.late == 0 && due.counts.late == 0);
    CHECK(each.counts.scans == 40000);
    if (!flip)
        CHECK(due.counts.scans < 4000);
}

int main()
{
    for (unsigned seed = 1; seed <= 5; ++seed)
    {
        SideBySide(seed, 0, false);
        SideBySide(seed, UINT32_MAX - 600000, false); // the old clock wraps on the way
        SideBySide(seed, 0, true);
    }
    // A lease ends when more than its time has passed, not at the exact end.
    CHECK(LeaseExpiry::OverMs(1000, 0, 1000) == 0);
    CHECK(LeaseExpiry::OverMs(1001, 0, 1000) == 1);
    CHECK(LeaseExpiry::OverMs(5000, 0, 0) == 0);
    LeaseExpiry::Earliest earliest;
    CHECK(!earliest.Due());
    earliest.Taken(0);
    earliest.Pass(4000000000u);
    earliest.Pass(4000000000u);
    CHECK(!earliest.Due());
    earliest.Taken(100);
    earliest.Pass(100);
    CHECK(!earliest.Due());
    earliest.Pass(1);
    CHECK(earliest.Due());
    earliest.Clear();
    CHECK(!earliest.Due());
    LeaseExpiry::Counts counts;
    counts.updates = 537;
    counts.scans = 4;
    counts.ends = 2;
    CHECK(LeaseExpiry::Line(counts, 4252, 1) == "BOTPERF leases scanWhenDue=0 leases=4252 updates=537 scans=4 ends=2 late=0 overdue=1");
    std::printf("test_lease_expiry_policy: %d checks passed\n", checks);
    return 0;
}
