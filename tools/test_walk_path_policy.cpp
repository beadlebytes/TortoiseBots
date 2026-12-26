// Standalone test for one path per walk (runtime/policy/movement/WalkPathPolicy.h).
// Build: cl /nologo /std:c++17 /EHsc /W4 tools\test_walk_path_policy.cpp /Fe:test_walk_path_policy.exe
#include <cstdio>
#include "../runtime/policy/movement/WalkPathPolicy.h"

using namespace ai::WalkPathPolicy;

static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++g_failed; } } while (0)

int main()
{
    CHECK(!On().load()); // off by default
    Stats s;
    CHECK(TakeLine(s) == "WALKPATH walks 0 | first path hidden 0, shown after all 0");
    Count(s.walks);
    Count(s.walks);
    Count(s.walks);
    Count(s.hidden);
    Count(s.hidden);
    Count(s.shown);
    CHECK(TakeLine(s) == "WALKPATH walks 3 | first path hidden 2, shown after all 1");
    CHECK(TakeLine(s) == "WALKPATH walks 0 | first path hidden 0, shown after all 0"); // taken
    if (!g_failed)
        std::printf("walk path policy: passed\n");
    return g_failed ? 1 : 0;
}
