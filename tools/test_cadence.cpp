// R-cad C-0/C-1 (runtime/Cadence.h): the floor rule and the window line. Standalone:
// cl /std:c++17 /EHsc /I. tools\test_cadence.cpp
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

    std::printf("test_cadence: %s\n", g_fail ? "FAILED" : "passed");
    return g_fail ? 1 : 0;
}
