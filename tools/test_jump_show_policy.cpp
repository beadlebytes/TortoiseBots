// Standalone test for the counts of jumps shown to players (AiPlayerbot.ShowJumpsToPlayers).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_jump_show_policy.cpp -o test_jump_show_policy
//   ./test_jump_show_policy

#include "../runtime/policy/movement/JumpShowPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai::JumpShowPolicy;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Has(std::string const& line, char const* part)
{
    return line.find(part) != std::string::npos;
}

int main()
{
    CHECK(!On().load()); // off by default

    std::string const empty =
        "JUMPSHOW sent to players:"
        " jumps 0 (packets 0; not sent: noPlayer 0, teleporting 0, onTransport 0, onPath 0, badPlace 0) |"
        " turns 0 (packets 0; not sent: noPlayer 0, teleporting 0, onTransport 0, onPath 0, badPlace 0) |"
        " landings 0 (packets 0; not sent: noPlayer 0, teleporting 0, onTransport 0, onPath 0, badPlace 0) |"
        " run-ups 0 (packets 0; not sent: noPlayer 0, teleporting 0, onTransport 0, onPath 0, badPlace 0) |"
        " places 0 (packets 0; not sent: noPlayer 0, teleporting 0, onTransport 0, onPath 0, badPlace 0) |"
        " stops 0 (packets 0; not sent: noPlayer 0, teleporting 0, onTransport 0, onPath 0, badPlace 0)";
    Stats s;
    CHECK(TakeLine(s) == empty);

    // A jump two players saw, one nobody saw: only the first counts as seen.
    Sent(s, MoveJump, 2);
    Sent(s, MoveJump, 0);
    Sent(s, MoveTurn, 1);
    Sent(s, MoveTurn, 1);
    Refuse(s, MoveLand, OnPath);
    Refuse(s, MoveLand, OnTransport);
    Refuse(s, MoveLand, OnTransport);
    Refuse(s, MoveLand, OnTransport);
    Refuse(s, MoveLand, Teleporting);
    Refuse(s, MoveLand, Teleporting);
    Refuse(s, MoveRun, BadPlace);
    std::string const line = TakeLine(s);
    CHECK(Has(line, "jumps 1 (packets 2; not sent: noPlayer 1, teleporting 0, onTransport 0, onPath 0, badPlace 0)"));
    CHECK(Has(line, "turns 2 (packets 2; not sent: noPlayer 0, "));
    CHECK(Has(line, "landings 0 (packets 0; not sent: noPlayer 0, teleporting 2, onTransport 3, onPath 1, badPlace 0)"));
    CHECK(Has(line, "run-ups 0 (packets 0; not sent: noPlayer 0, teleporting 0, onTransport 0, onPath 0, badPlace 1)"));

    // The line took every count, and nothing is cut off at the largest ones.
    CHECK(TakeLine(s) == empty);
    for (int m = 0; m < MoveCount; ++m)
    {
        s.seen[m] = s.packets[m] = 4294967295u;
        for (auto& r : s.refused[m])
            r = 4294967295u;
    }
    std::string const big = TakeLine(s);
    CHECK(big.back() == ')');
    CHECK(Has(big, "run-ups 4294967295 (packets 4294967295; not sent: noPlayer 4294967295, "
        "teleporting 4294967295, onTransport 4294967295, onPath 4294967295, badPlace 4294967295)"));

    std::printf("jump show policy: %d checks passed\n", checks);
    return 0;
}
