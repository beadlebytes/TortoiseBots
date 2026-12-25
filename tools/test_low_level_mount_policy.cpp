// Standalone policy test for ai/playerbot/policy/travel/LowLevelMountPolicy.h.
//
// Build and run from the repo root:
//   g++ -std=c++17 -Wall -Wextra tools/test_low_level_mount_policy.cpp -o /tmp/test_low_level_mount_policy
//   /tmp/test_low_level_mount_policy
#include "../ai/playerbot/policy/travel/LowLevelMountPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <map>

namespace
{
    int checks = 0;

    void Check(bool ok, const char* expr, int line)
    {
        ++checks;
        if (!ok)
        {
            std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
            std::exit(1);
        }
    }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

int main()
{
    using namespace LowLevelMountPolicy;

    CHECK(DefaultShare == 0);
    uint32_t bad = 0;
    std::vector<Entry> const list = ParseList(DefaultList, &bad);
    CHECK(list.size() == 11 && bad == 0);
    CHECK(list[0].itemId == 8630 && list[0].minLevel == 18);
    CHECK(list[10].itemId == 81253 && list[10].minLevel == 30);

    // Unreadable entries are counted, the rest still count; empty text is an empty list.
    CHECK(ParseList("", &bad).empty() && bad == 0);
    CHECK(ParseList(" 8630 : 18 , ,12303:20,", &bad).size() == 2 && bad == 0);
    CHECK(ParseList("8630,abc:18,1:2:3,5:0,6:40,7:-3,99999999999:18,12303:39", &bad).size() == 1 && bad == 7);

    constexpr uint32_t kBots = 20000;
    uint32_t in30 = 0;
    uint32_t ride30 = 0;
    std::map<uint32_t, uint32_t> perItem;
    for (uint32_t guid = 1; guid <= kBots; ++guid)
    {
        // Share 0: nobody. 40 and up: nobody, at any share.
        CHECK(!PickFor(list, guid, 25, 0));
        CHECK(!PickFor(list, guid, 40, 100) && !PickFor(list, guid, 60, 100));
        CHECK(!PickFor(list, guid, 17, 100));
        CHECK(!PickFor({}, guid, 25, 100));
        // Everyone at 100, from the level where all entries are open.
        Entry const* const all = PickFor(list, guid, 39, 100);
        CHECK(all != nullptr);
        // Raising the share keeps the bot and its mount.
        Entry const* const at30 = PickFor(list, guid, 39, 30);
        CHECK(!at30 || at30 == all);
        CHECK(!at30 || PickFor(list, guid, 39, 31) == at30);
        // Below its mount's level: the turtle, not another mount.
        Entry const* const at18 = PickFor(list, guid, 18, 100);
        CHECK(all->minLevel <= 18 ? at18 == all : at18 == nullptr);
        in30 += at30 ? 1 : 0;
        ride30 += PickFor(list, guid, 18 + guid % 22, 30) ? 1 : 0;
        if (at30)
            ++perItem[at30->itemId];
    }
    // Share 30 gives about 30%, and over a spread of levels stays inside the 20 to 40% of the pass test.
    CHECK(in30 > kBots * 28 / 100 && in30 < kBots * 32 / 100);
    CHECK(ride30 > kBots * 20 / 100 && ride30 < kBots * 32 / 100);
    // Every mount is used, about equally.
    CHECK(perItem.size() == list.size());
    for (auto const& item : perItem)
        CHECK(item.second > in30 / 11 * 8 / 10 && item.second < in30 / 11 * 12 / 10);

    std::printf("PASS test_low_level_mount_policy: %d checks\n", checks);
    return 0;
}
