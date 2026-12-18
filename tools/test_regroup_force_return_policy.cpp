// The regroup's forced return (runtime/RegroupForceReturnPolicy.h; AiPlayerbot.DungeonRunRegroupForceReturn).
#include "runtime/RegroupForceReturnPolicy.h"

#include <cstdlib>
#include <cstring>
#include <iostream>

using namespace TortoiseBots::RegroupForceReturn;

#define CHECK(x) \
    do \
    { \
        if (!(x)) \
        { \
            std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
            std::exit(1); \
        } \
    } while (0)

// A bot the rule forces: alive, in the world on the lead bot's map, in a fight it cannot leave.
static Facts Stuck()
{
    Facts f;
    f.refusals = kRefusals;
    f.leadReady = true;
    f.isBot = true;
    f.inWorld = true;
    f.hasMap = true;
    f.alive = true;
    f.sameMap = true;
    return f;
}

int main()
{
    const char* why = nullptr;
    CHECK(Decide(Stuck(), why) == Verdict::Force && !*why);

    Facts f = Stuck();
    f.refusals = kRefusals - 1;
    CHECK(Decide(f, why) == Verdict::Wait);

    // Teleporting: only the acknowledgement, never another teleport; a pending far teleport is left alone.
    f = Stuck();
    f.teleporting = f.teleportingFar = true;
    f.inWorld = false; // a far teleport takes the bot out of the world
    f.hasMap = false;
    CHECK(Decide(f, why) == Verdict::CompleteTeleport);
    f = Stuck();
    f.teleporting = f.teleportingNear = true;
    CHECK(Decide(f, why) == Verdict::CompleteTeleport);
    f = Stuck();
    f.teleporting = true;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "pending"));

    // Between maps without a teleport flag: never touched.
    f = Stuck();
    f.hasMap = false;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "between maps"));
    f = Stuck();
    f.inWorld = false;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "between maps"));

    f = Stuck();
    f.alive = false;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "dead"));
    f = Stuck();
    f.sameMap = false;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "another map"));
    f = Stuck();
    f.taxi = true;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "taxi"));
    f = Stuck();
    f.busy = true;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "holds it"));
    f = Stuck();
    f.leadReady = false;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "lead bot"));
    f = Stuck();
    f.isBot = false;
    CHECK(Decide(f, why) == Verdict::Skip && std::strstr(why, "module bot"));

    CHECK(std::strcmp(VerdictName(Verdict::Force), "force") == 0);
    std::cout << "test_regroup_force_return_policy: ok\n";
    return 0;
}
