// Bot override registry rules (runtime/BotOverridePolicy.h). Standalone:
// cl /std:c++17 /EHsc /I. tools\test_bot_override_policy.cpp
#include "runtime/BotOverridePolicy.h"

#include <cstdio>

static int g_fail = 0;
#define CHECKD(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

using namespace TortoiseBots::Overrides;

static Record Make(Owner owner, std::uint32_t sinceMs, std::uint32_t maxMs = 0, char const* reason = "r")
{
    Record record;
    record.owner = owner;
    record.reason = reason;
    record.sinceMs = sinceMs;
    record.maxMs = maxMs;
    record.bot = "Bob";
    return record;
}

int main()
{
    Registry r;
    Record out;
    // One record per bot; the same owner again is a fresh clock, not a replacement.
    CHECKD(r.Register(1, Make(Owner::Director, 1000), false, out) == Took::Yes);
    CHECKD(r.Register(1, Make(Owner::Director, 5000), false, out) == Took::Yes);
    CHECKD(r.Find(1, out) && out.sinceMs == 5000);
    // A new owner replaces it and gets the old record back; the old owner's late release does nothing.
    CHECKD(r.Register(1, Make(Owner::Go, 6000), false, out) == Took::Replaced);
    CHECKD(out.owner == Owner::Director && out.sinceMs == 5000);
    CHECKD(!r.Release(1, Owner::Director, out));
    CHECKD(r.Find(1, out) && out.owner == Owner::Go);
    // ifFree never touches a record, its own included.
    CHECKD(r.Register(1, Make(Owner::Unstuck, 7000), true, out) == Took::No);
    CHECKD(r.Register(2, Make(Owner::Unstuck, 7000), true, out) == Took::Yes);
    CHECKD(r.Register(2, Make(Owner::Unstuck, 9000), true, out) == Took::No);
    CHECKD(r.Find(2, out) && out.sinceMs == 7000);
    // A hold takes the bot from a trip, a trip never from a hold.
    CHECKD(r.Register(1, Make(Owner::Cmd, 8000), false, out) == Took::Replaced && out.owner == Owner::Go);
    for (Owner owner : {Owner::Director, Owner::Go, Owner::Unstuck, Owner::Routine})
        CHECKD(r.Register(1, Make(owner, 9000), false, out) == Took::No);
    CHECKD(r.Register(1, Make(Owner::WalkTest, 9000), false, out) == Took::Replaced && out.owner == Owner::Cmd);
    Counts const counts = r.Count();
    CHECKD(counts.Of(Owner::WalkTest) == 1 && counts.Of(Owner::Unstuck) == 1 && counts.Of(Owner::Go) == 0);
    CHECKD(r.All().size() == 2);
    CHECKD(r.Release(1, Owner::WalkTest, out) && !r.Find(1, out));

    // Time: no limit, the limit, a record later than the pass's clock, and the 32-bit wrap.
    CHECKD(!TimedOut(Make(Owner::Cmd, 0), 4000000000u));
    CHECKD(!TimedOut(Make(Owner::Go, 1000, 500), 1499) && TimedOut(Make(Owner::Go, 1000, 500), 1500));
    CHECKD(AgeMs(1010, 1000) == 0 && !TimedOut(Make(Owner::Go, 1010, 500), 1000));
    CHECKD(AgeMs(0xFFFFFF00u, 0x100u) == 0x200u);

    // Orphans.
    Record const go = Make(Owner::Go, 0), routine = Make(Owner::Routine, 0);
    Held held;
    CHECKD(!OrphanTravelOnce(held, nullptr) && !OrphanForced(held, nullptr) && !ForcedLeftover(held));
    held.travelOnce = held.forced = held.active = true;
    CHECKD(OrphanTravelOnce(held, nullptr) && OrphanForced(held, nullptr));
    CHECKD(!OrphanTravelOnce(held, &go) && !OrphanForced(held, &go));
    CHECKD(OrphanTravelOnce(held, &routine) && !OrphanForced(held, &routine)); // the routine never adds the strategy
    held.active = false;
    CHECKD(!OrphanForced(held, nullptr) && ForcedLeftover(held));

    // The lines the acceptance greps for.
    CHECKD(LinePart(counts, 3, 4, 5) == " overrides=director:0,go:0,unstuck:1,walktest:1,cmd:0 orphanTravelOnce=3 "
        "orphanForced=4 overridesOther=downtime:0,routine:0 forcedLeftover=5");
    CHECKD(ReleaseLine(Make(Owner::Go, 1000, 0, "go"), How::Timeout, 62000) ==
        "override release bot=Bob owner=go reason=go ageSec=61 how=timeout");

    // O2: what is taken back.
    {
        Record const go = Make(Owner::Go, 0);
        Record goOnce = go;
        goOnce.travelOnce = true;
        Held held;
        held.travelOnce = held.forced = held.active = true;
        Undo undo = UndoOf(held, false, nullptr, How::Exit); // an orphan: all of it
        CHECKD(undo.travelOnce && undo.target && undo.flags);
        undo = UndoOf(held, false, &goOnce, How::Exit); // over, another target is active: the owner's strategy only
        CHECKD(undo.travelOnce && !undo.target && !undo.flags);
        undo = UndoOf(held, false, &goOnce, How::Timeout);
        CHECKD(undo.travelOnce && undo.target && undo.flags);
        undo = UndoOf(held, false, &go, How::Timeout); // a "travel once" it did not add
        CHECKD(!undo.travelOnce && undo.target && undo.flags);
        held.active = false;
        undo = UndoOf(held, false, &go, How::Exit); // the forced flag left on an ended target
        CHECKD(!undo.travelOnce && !undo.target && undo.flags);
        held.travelOnce = false;
        CHECKD(!UndoOf(held, true, nullptr, How::Exit).Any()); // being prepared
        CHECKD(!UndoOf(Held(), false, nullptr, How::Timeout).Any());

        CHECKD(MayTakeBackTravelOnce(Owner::Director, nullptr) && MayTakeBackTravelOnce(Owner::Director, &go));
        CHECKD(!MayTakeBackTravelOnce(Owner::Director, &goOnce) && MayTakeBackTravelOnce(Owner::Go, &goOnce));

        // The same owner again keeps the note that it added "travel once".
        Registry again;
        Record out;
        again.Register(7, goOnce, false, out);
        again.Register(7, go, false, out);
        CHECKD(again.Find(7, out) && out.travelOnce);

        // S2: three re-targets a window, then none until it is over.
        Retarget retarget;
        CHECKD(TakeRetarget(retarget, 1000) && TakeRetarget(retarget, 2000) && TakeRetarget(retarget, 3000));
        CHECKD(!TakeRetarget(retarget, 4000) && !TakeRetarget(retarget, 1000 + kRetargetWindowMs - 1));
        CHECKD(TakeRetarget(retarget, 1000 + kRetargetWindowMs) && retarget.count == 1);

        TortoiseBots::RecentOutcomes outcomes;
        CHECKD(!TriedToMove(outcomes, 100));
        outcomes.minute[0] = 101; // minute 100
        outcomes.counts[0][1][TortoiseBots::RO_EXECUTED] = 1; // choosing is not moving
        CHECKD(!TriedToMove(outcomes, 100));
        outcomes.counts[0][0][TortoiseBots::RO_FAILED] = 1;
        CHECKD(TriedToMove(outcomes, 100) && TriedToMove(outcomes, 103) && !TriedToMove(outcomes, 104));

        GuardCounts guard;
        guard.restored = 1; guard.orphans = 2; guard.retargeted = 3; guard.held = 4; guard.idleLeft = 5;
        CHECKD(GuardPart(guard) == " guard=restored:1,orphans:2,retargeted:3,held:4,idleLeft:5");
    }

    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
