#include "../ai/playerbot/policy/gear/TrainerListPolicy.h"

#include <cstdlib>
#include <iostream>
#include <set>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai::TrainerLists;

int main()
{
    // Every spell id has a share of its own, and none is 0 (a spell that would not show).
    std::set<std::uint64_t> shares;
    for (std::uint32_t id = 1; id <= 60000; ++id)
    {
        CHECK(Share(id) != 0);
        CHECK(shares.insert(Share(id)).second);
    }

    // One lost, one learned: the number of spells stays, the sum does not. Neither for two
    // swaps whose ids add up to the same.
    CHECK(Share(100) + Share(200) != Share(100) + Share(201));
    CHECK(Share(100) + Share(200) != Share(101) + Share(199));

    // A skill (id in the high half) one up and another one down: not the same sum.
    auto const skill = [](std::uint32_t id, std::uint32_t value) { return Share((id << 16) | value); };
    CHECK(skill(186, 49) + skill(43, 11) != skill(186, 50) + skill(43, 10));

    // In the first hour the 50th, 100th, ... kept list is compared, all are counted.
    Stats stats;
    int picked = 0;
    for (int i = 1; i <= 200; ++i)
    {
        bool const compare = KeptAndCompare(stats, kSpells, 3599);
        CHECK(compare == (i % 50 == 0));
        picked += compare;
    }
    CHECK(picked == 4);

    // The two lists take turns of their own.
    CHECK(!KeptAndCompare(stats, kTrainers, 10));
    stats.lists[kTrainers].kept = 0;

    // After it none, and the count of kept lists goes on.
    for (int i = 0; i < 100; ++i)
        CHECK(!KeptAndCompare(stats, kSpells, 3600));

    Made(stats, kSpells);
    Made(stats, kTrainers);
    Compared(stats, kTrainers, true);
    Compared(stats, kSpells, true);
    Compared(stats, kSpells, true);
    Compared(stats, kSpells, false);
    CHECK(TakeLine(stats, 300) == "trainer lists (300 s): spells kept 300, made anew 1, compared 3, different 1; "
        "trainers kept 0, made anew 1, compared 1, different 0");
    CHECK(TakeLine(stats, 300) == "trainer lists (300 s): spells kept 0, made anew 0, compared 0, different 0; "
        "trainers kept 0, made anew 0, compared 0, different 0");

    std::cout << "trainer list policy OK\n";
    return 0;
}
