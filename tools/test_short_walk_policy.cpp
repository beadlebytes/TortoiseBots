// Tests for runtime/ShortWalkPolicy.h (AiPlayerbot.ShortWalkGuardsFirst): the same walks in either order, and what is asked.
// The loop here is a copy; test_short_walk_wiring.py checks the real one's call.
// Build: cl /EHsc /std:c++17 tools/test_short_walk_policy.cpp
#include "../runtime/ShortWalkPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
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

struct Run
{
    std::vector<int> taken; // per bot: the try that gave the walk, -1 none
    std::vector<float> drawn;
    int paths = 0;
    int guards = 0;
};

// WanderOnEmptyPick's loop over a made-up town: random places from a fixed seed, guards and paths by where the place lies.
static Run Walks(bool guardsFirst, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    Run run;
    for (int bot = 0; bot < 2000; ++bot)
    {
        int taken = -1;
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            float const angle = unit(random) * 6.2831853f;
            float const reach = 20.0f + unit(random) * 30.0f;
            float const x = static_cast<float>(bot % 100) + std::cos(angle) * reach;
            float const y = std::sin(angle) * reach;
            run.drawn.push_back(x);
            if (!ShortWalk::Allowed(guardsFirst,
                    [&] { ++run.guards; return x < 50.0f; },
                    [&] { ++run.paths; return y < 20.0f; }))
                continue;
            taken = attempt;
            break;
        }
        run.taken.push_back(taken);
    }
    return run;
}

int main()
{
    for (unsigned seed = 1; seed <= 20; ++seed)
    {
        Run const before = Walks(false, seed);
        Run const after = Walks(true, seed);
        CHECK(before.taken == after.taken);
        CHECK(before.drawn == after.drawn);
        CHECK(after.paths < before.paths);
        CHECK(before.paths == static_cast<int>(before.drawn.size()));
    }
    // Every case: the same answer, and nothing is asked that is not needed.
    for (int closed = 0; closed < 2; ++closed)
        for (int path = 0; path < 2; ++path)
            for (int first = 0; first < 2; ++first)
            {
                int guards = 0, paths = 0;
                bool const go = ShortWalk::Allowed(first != 0, [&] { ++guards; return closed != 0; }, [&] { ++paths; return path != 0; });
                CHECK(go == (!closed && path));
                CHECK(guards == (first || path ? 1 : 0));
                CHECK(paths == (first && closed ? 0 : 1));
            }
    ShortWalk::TheCounts().places = 7;
    ShortWalk::TheCounts().paths = 5;
    ShortWalk::TheCounts().pathUs = 1200;
    ShortWalk::TheCounts().guarded = 2;
    ShortWalk::TheCounts().walks = 3;
    CHECK(ShortWalk::TakeWindow() == "BOTPERF shortWalk guardsFirst=0 places=7 paths=5 pathUs=1200 guarded=2 walks=3");
    CHECK(ShortWalk::TakeWindow() == "BOTPERF shortWalk guardsFirst=0 places=0 paths=0 pathUs=0 guarded=0 walks=0");
    std::printf("test_short_walk_policy: %d checks passed\n", checks);
    return 0;
}
