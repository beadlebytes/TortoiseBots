// tools/test_async_move_plan.cpp: the rules of AiPlayerbot.AsyncMovePlan (runtime/AsyncMovePlanPolicy.h).
// Build: cl /nologo /std:c++17 /EHsc /W4 tools/test_async_move_plan.cpp, then run; exit 0 = pass.

#include "../runtime/AsyncMovePlanPolicy.h"

#include <cstdio>

using namespace ai::asyncplan;

static int g_checks = 0;
static int g_failed = 0;

static void Check(bool ok, char const* what)
{
    ++g_checks;
    if (!ok)
    {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

int main()
{
    // Maps: Eastern Kingdoms and Kalimdor only.
    Check(MapEligible(0) && MapEligible(1), "maps 0 and 1 eligible");
    Check(!MapEligible(30) && !MapEligible(36) && !MapEligible(530), "other maps not eligible");

    // Launch: every condition is needed.
    Check(ShouldLaunch(1, true, true, true, true, 0, 0), "launch: all met");
    Check(ShouldLaunch(1, true, true, true, true, 0, 1), "launch: EK to Kalimdor");
    Check(!ShouldLaunch(0, true, true, true, true, 0, 0), "no launch: setting 0");
    Check(!ShouldLaunch(2, true, true, true, true, 0, 0), "no launch: unknown setting");
    Check(!ShouldLaunch(1, false, true, true, true, 0, 0), "no launch: outside a travel move");
    Check(!ShouldLaunch(1, true, false, true, true, 0, 0), "no launch: mover is not the bot");
    Check(!ShouldLaunch(1, true, true, false, true, 0, 0), "no launch: no snapshot (transport, flying)");
    Check(!ShouldLaunch(1, true, true, true, false, 0, 0), "no launch: terrain not preloaded");
    Check(!ShouldLaunch(1, true, true, true, true, 36, 36), "no launch: dungeon map");
    Check(!ShouldLaunch(1, true, true, true, true, 0, 36), "no launch: end in a dungeon");

    // Install: same spot, same end.
    Check(CheckInstall(0, 0, 0, 0, 0, 1000, 0, 0, 0, 0, 0, 0, 0, 1000, 0, 0, 100.0f) == InstallVerdict::Install,
        "install: nothing moved");
    Check(CheckInstall(0, 0, 0, 0, 0, 1000, 0, 0, 0, 9.9f, 0, 0, 0, 1000, 0, 0, 100.0f) == InstallVerdict::Install,
        "install: bot 9.9 yd off the start");
    Check(CheckInstall(0, 0, 0, 0, 0, 1000, 0, 0, 0, 10.1f, 0, 0, 0, 1000, 0, 0, 100.0f) == InstallVerdict::StaleStart,
        "stale: bot 10.1 yd off the start");
    Check(CheckInstall(0, 0, 0, 0, 0, 1000, 0, 0, 0, 0, 0, 10.5f, 0, 1000, 0, 0, 100.0f) == InstallVerdict::StaleStart,
        "stale: the start check is 3D (a fall)");
    Check(CheckInstall(0, 0, 0, 0, 0, 1000, 0, 0, 1, 0, 0, 0, 0, 1000, 0, 0, 100.0f) == InstallVerdict::StaleMap,
        "stale: bot on another map");
    Check(CheckInstall(0, 0, 0, 0, 0, 1000, 0, 0, 0, 0, 0, 0, 0, 1099, 0, 0, 100.0f) == InstallVerdict::Install,
        "install: end within 10% of the move");
    Check(CheckInstall(0, 0, 0, 0, 0, 1000, 0, 0, 0, 0, 0, 0, 0, 1101, 0, 0, 100.0f) == InstallVerdict::StaleEnd,
        "stale: end moved past 10% of the move");
    Check(CheckInstall(0, 0, 0, 0, 0, 40, 0, 0, 0, 0, 0, 0, 0, 44.9f, 0, 0, 4.0f) == InstallVerdict::Install,
        "install: short move keeps the 5 yd end floor");
    Check(CheckInstall(0, 0, 0, 0, 0, 40, 0, 0, 0, 0, 0, 0, 0, 45.1f, 0, 0, 4.0f) == InstallVerdict::StaleEnd,
        "stale: past the 5 yd end floor");
    Check(CheckInstall(0, 0, 0, 0, 1, 1000, 0, 0, 0, 0, 0, 0, 0, 1000, 0, 0, 100.0f) == InstallVerdict::StaleEnd,
        "stale: the move now ends on another map");
    Check(CheckInstall(0, 0, 0, 0, 0, 1000, 0, 0, 0, 20, 0, 0, 0, 2000, 0, 0, 100.0f) == InstallVerdict::StaleStart,
        "start is checked before the end");

    // Poll: age first (a done plan past the limit is old); pending until the wait limit; then timed out.
    Check(Poll(true, 1000, 1000) == PollVerdict::Ready, "poll: ready");
    Check(Poll(true, 1000, 1000 + kMaxWaitUs) == PollVerdict::Ready, "poll: ready at the limit");
    Check(Poll(true, 0, kMaxWaitUs * 5) == PollVerdict::TimedOut, "poll: ready but old is timed out");
    Check(Poll(true, 1000, 1001 + kMaxWaitUs) == PollVerdict::TimedOut, "poll: ready just past the limit is timed out");
    Check(Poll(true, 5000, 1000) == PollVerdict::Ready, "poll: clock behind the launch, ready");
    Check(Poll(false, 1000, 1000 + kMaxWaitUs) == PollVerdict::Pending, "poll: pending at the limit");
    Check(Poll(false, 1000, 1001 + kMaxWaitUs) == PollVerdict::TimedOut, "poll: timed out past the limit");
    Check(Poll(false, 5000, 1000) == PollVerdict::Pending, "poll: clock behind the launch is pending");

    // Stats: max helper and read-and-reset.
    Stats& s = TheStats();
    s.launched.fetch_add(3);
    s.installed.fetch_add(2);
    RaiseMax(s.waitTurnsMax, 4);
    RaiseMax(s.waitTurnsMax, 2);
    RaiseMax(s.runUsMax, 900);
    StatsTaken const t = TakeStats();
    Check(t.launched == 3 && t.installed == 2, "stats: counts");
    Check(t.waitTurnsMax == 4 && t.runUsMax == 900, "stats: max keeps the largest");
    StatsTaken const t2 = TakeStats();
    Check(t2.launched == 0 && t2.installed == 0 && t2.waitTurnsMax == 0 && t2.runUsMax == 0, "stats: reset after take");

    std::printf("ASYNC_MOVE_PLAN checks=%d failed=%d\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
