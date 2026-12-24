// R-cad C-0/C-1 (runtime/Cadence.h): the floor rule and the window line. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_cadence.cpp
#include "runtime/BotTurnScheduler.h"
#include "runtime/Cadence.h"
#include <cstdio>
#include <thread>
#include <vector>

static int g_fail = 0;
#define CHECKC(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace C = TortoiseBots::Cadence;
    namespace TK = TortoiseBots::TurnKinds;
    using namespace TortoiseBots;

    C::Tiers off;
    CHECKC(!off.On());
    // Defaults: every state's floor is 0 and the delay is untouched (the no-op proof's rule).
    for (int k = 0; k < TK::Count; ++k)
        CHECKC(C::FloorMs(off, static_cast<TK::Kind>(k)) == 0);
    CHECKC(C::Apply(137, 0, 50, 1.0) == 137);
    CHECKC(C::Apply(0, 0, 0, 0.0) == 0);

    C::Tiers t;
    t.combatMs = 300; t.runMs = 1000; t.travelMs = 1500; t.idleMs = 5000; t.jitterPct = 20;
    CHECKC(t.On());
    CHECKC(C::FloorMs(t, TK::Combat) == 300);
    CHECKC(C::FloorMs(t, TK::Run) == 1000);
    CHECKC(C::FloorMs(t, TK::Travel) == 1500);
    CHECKC(C::FloorMs(t, TK::Idle) == 5000);
    CHECKC(C::FloorMs(t, TK::Passive) == 5000);
    CHECKC(C::FloorMs(t, TK::Ordered) == 0); // a companion keeps today's rule
    CHECKC(C::FloorMs(t, TK::Other) == 0);
    // A floor: raises a shorter delay, keeps a longer one (a cast, the GCD), jitter adds 0..20 %.
    CHECKC(C::Apply(100, 300, 20, 0.0) == 300);
    CHECKC(C::Apply(100, 300, 20, 1.0) == 360);
    CHECKC(C::Apply(100, 300, 20, 0.5) == 330);
    CHECKC(C::Apply(2500, 300, 20, 1.0) == 2500);
    CHECKC(C::Apply(100, 300, 20, 7.0) == 360);  // a roll is clamped to [0, 1]
    CHECKC(C::Apply(100, 300, 20, -1.0) == 300);

    // LOD: bands by distance, and the band floor on travel/idle only.
    CHECKC(C::BandOf(false, false, 0.0f, 250.0f * 250.0f) == C::BandFar);      // no real player on the map
    CHECKC(C::BandOf(true, true, 1e12f, 250.0f * 250.0f) == C::BandNear);      // a real player in its dungeon copy
    CHECKC(C::BandOf(true, false, 249.0f * 249.0f, 250.0f * 250.0f) == C::BandNear);
    CHECKC(C::BandOf(true, false, 600.0f * 600.0f, 250.0f * 250.0f) == C::BandMid);
    CHECKC(C::BandOf(true, false, 1001.0f * 1001.0f, 250.0f * 250.0f) == C::BandFar);
    C::Tiers lod;
    CHECKC(!lod.On());
    lod.midMs = 1500; lod.farMs = 5000;
    CHECKC(lod.On());
    CHECKC(C::BandFloorMs(lod, TK::Idle, C::BandNear) == 0);       // near: today's rule
    CHECKC(C::BandFloorMs(lod, TK::Idle, C::BandUnknown) == 0);    // not a pool bot: today's rule
    CHECKC(C::BandFloorMs(lod, TK::Idle, C::BandMid) == 1500);
    CHECKC(C::BandFloorMs(lod, TK::Travel, C::BandFar) == 5000);
    CHECKC(C::BandFloorMs(lod, TK::Run, C::BandFar) == 0);         // a dungeon run keeps its rule (wow)
    CHECKC(C::BandFloorMs(lod, TK::Passive, C::BandMid) == 1500);
    CHECKC(C::BandFloorMs(lod, TK::Combat, C::BandFar) == 0);      // combat keeps its rule
    CHECKC(C::BandFloorMs(lod, TK::Ordered, C::BandFar) == 0);     // a companion keeps its rule
    CHECKC(C::BandFloorMs(lod, TK::Other, C::BandFar) == 0);
    lod.idleMs = 8000;
    CHECKC(C::BandFloorMs(lod, TK::Idle, C::BandFar) == 8000);     // the larger floor wins
    CHECKC(C::BandFloorMs(off, TK::Idle, C::BandFar) == 0);        // all 0: today
    CHECKC(std::string(C::BandName(C::BandNear)) == "near" && std::string(C::BandName(C::BandMid)) == "mid" &&
        std::string(C::BandName(C::BandFar)) == "far" && std::string(C::BandName(C::BandUnknown)) == "na");

    // The window: wake counts by reason, the average delay per bucket (c/r/i/b/o), reset after a take.
    CHECKC(C::TakeWindow() == "wake=combat:0,groupfight:0,rest:0,damage:0,aggro:0,targetdied:0,command:0,near:0 delayAvg c/r/i/b/o=0/0/0/0/0 lod n/m/f=0/0/0");
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i)
        threads.emplace_back([] {
            for (int n = 0; n < 250; ++n)
            {
                C::NoteWake(C::WakeCombat);
                C::NoteDelay(TK::Combat, 100);
                C::NoteDelay(TK::Idle, n % 2 ? 10000 : 0);
            }
        });
    for (auto& th : threads)
        th.join();
    C::NoteWake(C::WakeTargetDied);
    C::NoteDelay(TK::Run, 1000);
    C::NoteDelay(TK::Travel, 1500);
    C::NoteDelay(TK::Ordered, 400);
    std::string const line = C::TakeWindow();
    C::NoteBand(C::BandNear); C::NoteBand(C::BandFar); C::NoteBand(C::BandFar); C::NoteBand(C::BandUnknown);
    C::NoteWake(C::WakeNear);
    CHECKC(C::TakeWindow() == "wake=combat:0,groupfight:0,rest:0,damage:0,aggro:0,targetdied:0,command:0,near:1 delayAvg c/r/i/b/o=0/0/0/0/0 lod n/m/f=1/0/2");
    std::printf("%s\n", line.c_str());
    CHECKC(line == "wake=combat:1000,groupfight:0,rest:0,damage:0,aggro:0,targetdied:1,command:0,near:0 delayAvg c/r/i/b/o=100/1000/5000/1500/400 lod n/m/f=0/0/0");
    CHECKC(C::TakeWindow() == "wake=combat:0,groupfight:0,rest:0,damage:0,aggro:0,targetdied:0,command:0,near:0 delayAvg c/r/i/b/o=0/0/0/0/0 lod n/m/f=0/0/0");

    // `.reload config`: Live() gives the new values at once, and SetLive says whether one changed.
    CHECKC(!C::Live().On());
    CHECKC(!C::SetLive(off));
    C::Tiers idleOnly;
    idleOnly.idleMs = 3000; idleOnly.jitterPct = 20;
    CHECKC(C::SetLive(idleOnly));
    CHECKC(!C::SetLive(idleOnly));
    CHECKC(C::Live().idleMs == 3000 && C::Live().jitterPct == 20 && C::Live().midMs == 0);
    CHECKC(C::BandFloorMs(C::Live(), TK::Idle, C::BandNear) == 3000);
    // Idle alone turns the wake-ups on (the near wake asked for a mid / far value before).
    CHECKC(C::Live().On());
    C::Tiers seven;
    seven.combatMs = 1; seven.runMs = 2; seven.travelMs = 3; seven.idleMs = 4; seven.jitterPct = 5; seven.midMs = 6;
    seven.farMs = 7;
    CHECKC(C::SetLive(seven));
    C::Tiers const got = C::Live();
    CHECKC(got.combatMs == 1 && got.runMs == 2 && got.travelMs == 3 && got.idleMs == 4 && got.jitterPct == 5 &&
        got.midMs == 6 && got.farMs == 7);
    CHECKC(C::SetLive(off));
    CHECKC(!C::Live().On());

    // A wait longer than the setting is not shortened, with or without jitter.
    CHECKC(C::Apply(10000, 3000, 0, 0.0) == 10000);
    CHECKC(C::Apply(10000, 3000, 20, 1.0) == 10000);

    // An idle bot under a 3 s setting is attacked 100 ms into its wait: the next pass finds its turn due.
    for (TurnSituation idle : { TurnSituation::Normal, TurnSituation::Passive })
    {
        uint32_t const turnMs = 50000;
        uint32_t due = TurnNextDueMs(turnMs, C::Apply(0, 3000, 0, 0.0), idle);
        uint32_t const passMs = turnMs + 100;
        CHECKC(!TurnIsDue(passMs, due));
        CHECKC(TurnSituationChangeMakesDue(idle, TurnSituation::Combat));
        if (TurnSituationChangeMakesDue(idle, TurnSituation::Combat))
            due = passMs;
        CHECKC(TurnIsDue(passMs, due));
    }

    // The wake wait: 0 window, average and longest, the first wake keeps the stamp, a visit that does not think keeps
    // it waiting, busy is set aside, and the window resets.
    CHECKC(C::TakeWakeWait() == " wakeWait n/avg/max/busy=0/0/0/0");
    uint32_t seen = 0;
    C::AnswerWake(seen, 900, C::TurnThought); // no wake pending
    C::StampWake(seen, 1000);
    C::StampWake(seen, 1200);
    CHECKC(seen == 1000);
    C::AnswerWake(seen, 1300, C::TurnNone);
    CHECKC(seen == 1000);
    C::AnswerWake(seen, 4000, C::TurnThought); // a late turn shows
    CHECKC(seen == 0);
    C::StampWake(seen, 5000);
    C::AnswerWake(seen, 5000, C::TurnThought);
    C::StampWake(seen, 6000);
    C::AnswerWake(seen, 9000, C::TurnBusy);
    CHECKC(seen == 0);
    CHECKC(C::TakeWakeWait() == " wakeWait n/avg/max/busy=2/1500/3000/1");
    CHECKC(C::TakeWakeWait() == " wakeWait n/avg/max/busy=0/0/0/0");
    C::StampWake(seen, 0xFFFFFFF0u); // across the timer's wrap
    C::AnswerWake(seen, 0x10u, C::TurnThought);
    CHECKC(C::TakeWakeWait() == " wakeWait n/avg/max/busy=1/32/32/0");
    C::TheTurn() = C::TurnThought;
    std::thread([] { CHECKC(C::TheTurn() == C::TurnNone); }).join(); // each thread its own
    C::TheTurn() = C::TurnNone;

    std::printf("test_cadence: %s\n", g_fail ? "FAILED" : "passed");
    return g_fail ? 1 : 0;
}
