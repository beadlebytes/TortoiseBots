// Tests for runtime/RecentWindowPolicy.h (planner diag, the long-stuck wave: a bot's last 15 minutes on UnstuckTrip).
//
// Build: cl /EHsc /std:c++17 tools/test_recent_window.cpp

#include "../runtime/RecentWindowPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }

int main()
{
    using TortoiseBots::RecentWindow;
    float path = 0.0f, net = 0.0f;
    {
        RecentWindow w;
        CHECK(w.Turns(1000) == 0);
        w.Moved(1000, 0, 0.0f, 0.0f, path, net);
        CHECK(path < 0.0f && net < 0.0f); // nothing seen
    }
    {
        // A bot that walks 10 yd east a minute for 20 minutes, 3 turns a minute.
        RecentWindow w;
        for (std::uint32_t m = 1000; m < 1020; ++m)
            for (int t = 0; t < 3; ++t)
                w.Note(m, 0, static_cast<float>(m - 1000) * 10.0f, 0.0f);
        CHECK(w.Turns(1019) == 45); // the last 15 minutes only
        w.Moved(1019, 0, 195.0f, 0.0f, path, net);
        CHECK(Near(net, 195.0f - 50.0f)); // from minute 1005 (x 50)
        CHECK(Near(path, 145.0f));
        CHECK(w.Turns(1040) == 0); // all old
    }
    {
        // A stuck bot: turns, no move.
        RecentWindow w;
        for (std::uint32_t m = 500; m < 520; ++m)
            w.Note(m, 1, 7.0f, 7.0f);
        w.Moved(519, 1, 7.0f, 7.0f, path, net);
        CHECK(Near(path, 0.0f) && Near(net, 0.0f));
        CHECK(w.Turns(519) == 15);
    }
    {
        // A bot with no turns for 10 minutes: only the live minutes count.
        RecentWindow w;
        w.Note(100, 0, 0.0f, 0.0f);
        w.Note(110, 0, 30.0f, 40.0f);
        CHECK(w.Turns(110) == 2);
        w.Moved(110, 0, 30.0f, 40.0f, path, net);
        CHECK(Near(net, 50.0f) && Near(path, 50.0f));
        CHECK(w.Turns(115) == 1); // minute 100 has left the window
    }
    {
        // A map change starts the sum again.
        RecentWindow w;
        w.Note(10, 0, 0.0f, 0.0f);
        w.Note(11, 1, 500.0f, 500.0f);
        w.Note(12, 0, 100.0f, 0.0f);
        w.Moved(12, 0, 100.0f, 0.0f, path, net);
        CHECK(Near(net, 0.0f) && Near(path, 0.0f));
        w.Moved(12, 2, 0.0f, 0.0f, path, net);
        CHECK(path < 0.0f); // nothing on that map
    }
    {
        // Early minutes (nowMin under the window) do not underflow.
        RecentWindow w;
        w.Note(0, 0, 0.0f, 0.0f);
        w.Note(3, 0, 3.0f, 4.0f);
        CHECK(w.Turns(3) == 2);
        w.Moved(3, 0, 3.0f, 4.0f, path, net);
        CHECK(Near(net, 5.0f));
    }
    std::printf("test_recent_window: %d checks passed\n", checks);
    return 0;
}
