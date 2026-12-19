// runtime/TestAnchor.h: the setting's parse. Standalone: cl /std:c++17 /EHsc /I. tools\test_test_anchor.cpp
#include "runtime/TestAnchor.h"

#include <cstdio>

static int g_fail = 0;
#define CHECKA(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace A = TortoiseBots::TestAnchor;
    A::Spot s = A::Parse("0 -13567.5 134.25 42");
    CHECKA(s.on && s.map == 0 && s.x == -13567.5f && s.y == 134.25f && s.z == 42.0f);
    CHECKA(A::Parse("1 10 20 30").map == 1);
    CHECKA(!A::Parse("").on);
    CHECKA(!A::Parse("0 1 2").on);
    CHECKA(!A::Parse("0 1 2 3 4").on);
    CHECKA(!A::Parse("-1 1 2 3").on);
    CHECKA(!A::Parse("map 1 2 3").on);
    CHECKA(A::Parse("  0   1 2 3  ").on);
    std::printf(g_fail ? "test_test_anchor: FAILED %d\n" : "test_test_anchor: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
