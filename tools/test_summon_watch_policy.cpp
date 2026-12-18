// H5: the run's summon lines (runtime/SummonWatchPolicy.h).
#include "../runtime/SummonWatchPolicy.h"

#include <cstdlib>
#include <iostream>
#include <set>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::SummonWatch;

static Seen Golem(std::uint64_t guid, std::uint64_t owner)
{
    Seen s;
    s.guid = guid;
    s.entry = 2520;
    s.owner = owner;
    s.ownerEntry = 622;
    return s;
}

int main()
{
    Tracker t;
    std::set<std::uint64_t> alive = {100, 7, 8};
    auto const isAlive = [&](std::uint64_t g) { return alive.count(g) != 0; };
    // One line per summon, once.
    auto lines = NoteSummons(t, {Golem(7, 100)});
    CHECK(lines.size() == 1 && lines[0] == "summon 2520 of 622 (guid 100): tank picks up");
    CHECK(NoteSummons(t, {Golem(7, 100)}).empty());
    Seen burn = Golem(8, 100);
    burn.diesWithOwner = true;
    lines = NoteSummons(t, {Golem(7, 100), burn});
    CHECK(lines.size() == 1 && lines[0] == "summon 2520 of 622 (guid 100): burn owner");
    // A summon with no owner, or no guid, is no summon.
    CHECK(NoteSummons(t, {Golem(9, 0), Golem(0, 100)}).empty());
    CHECK(t.owners.size() == 1 && t.owners[100].summons.size() == 2);
    // The owner lives: nothing.
    CHECK(NoteOwners(t, 1000, isAlive).empty());
    // It dies at 2000: the line 3 s later, with its summons alive then.
    alive.erase(100);
    CHECK(NoteOwners(t, 2000, isAlive).empty());
    CHECK(NoteOwners(t, 4999, isAlive).empty());
    alive.erase(8);
    lines = NoteOwners(t, 5001, isAlive);
    CHECK(lines.size() == 1 && lines[0] == "summoner died: 622 (guid 100) own summons alive after 3 s: 1/2");
    CHECK(t.owners.empty());
    // Once per owner: a later tick says nothing.
    CHECK(NoteOwners(t, 9000, isAlive).empty());
    // A death seen at timer 0 still counts as seen (| 1).
    NoteSummons(t, {Golem(20, 200)});
    CHECK(NoteOwners(t, 0, isAlive).empty() && t.owners[200].deadAtMs == 1);
    lines = NoteOwners(t, 3001, isAlive);
    CHECK(lines.size() == 1 && lines[0] == "summoner died: 622 (guid 200) own summons alive after 3 s: 0/1");
    // The told set is bounded.
    for (std::uint64_t g = 1000; g < 1000 + kSummonToldCap + 2; ++g)
        NoteSummons(t, {Golem(g, 300)});
    NoteSummons(t, {Golem(5000, 300)});
    CHECK(t.told.size() <= kSummonToldCap + 1);
    std::cout << "summon watch policy: ok\n";
    return 0;
}
