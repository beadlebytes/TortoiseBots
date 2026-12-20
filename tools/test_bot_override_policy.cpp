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
    OrphanCounts orphans;
    orphans.Add(true, true, true);
    orphans.Add(true, true, false);
    orphans.Add(true, false, false);
    orphans.Add(false, true, false);
    orphans.Add(false, true, false);
    CHECKD(LinePart(counts, orphans, 5) == " overrides=director:0,go:0,unstuck:1,walktest:1,cmd:0 orphanTravelOnce=3 "
        "orphanForced=4 overridesOther=downtime:0,routine:0 forcedLeftover=5 orphansFreePool=travelOnce:1,forced:1 "
        "orphansOther=travelOnce:2,forced:3");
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

        // S2: at least 4 minutes between two re-targets, three a window, then none until it is over.
        Retarget retarget;
        CHECKD(!RetargetTooSoon(retarget, 1000) && !RetargetsUsedUp(retarget, 1000)); // never re-targeted
        CountRetarget(retarget, 1000, 0, 10.0f, 10.0f);
        CHECKD(retarget.count == 1 && retarget.firstMs == 1000);
        CHECKD(RetargetTooSoon(retarget, 11000) && RetargetTooSoon(retarget, 1000 + kRetargetGapMs - 1));
        CHECKD(!RetargetTooSoon(retarget, 1000 + kRetargetGapMs) && !RetargetsUsedUp(retarget, 1000 + kRetargetGapMs));
        CountRetarget(retarget, 1000 + kRetargetGapMs, 0, 10.0f, 10.0f);
        CHECKD(!RetargetsUsedUp(retarget, 1000 + 2 * kRetargetGapMs));
        std::uint32_t const third = kRetargetWindowMs;
        CountRetarget(retarget, third, 0, 10.0f, 10.0f);
        CHECKD(retarget.count == 3 && retarget.firstMs == 1000 && RetargetsUsedUp(retarget, third));
        // The window over: not used up, but the gap still holds, so it is not forgotten yet.
        std::uint32_t const over = 1000 + kRetargetWindowMs;
        CHECKD(!RetargetsUsedUp(retarget, over) && RetargetTooSoon(retarget, over));
        CHECKD(!RetargetForgettable(retarget, over) && RetargetForgettable(retarget, third + kRetargetGapMs));
        CountRetarget(retarget, third + kRetargetGapMs, 0, 10.0f, 10.0f);
        CHECKD(retarget.count == 1 && retarget.firstMs == third + kRetargetGapMs);

        // Did it work: a goal or a move within a minute, once per re-target.
        Retarget asked;
        CHECKD(!RetargetWorked(asked, 1000, true, 0, 0, 0)); // nothing pending
        CountRetarget(asked, 1000, 0, 10.0f, 10.0f);
        CHECKD(!RetargetWorked(asked, 11000, false, 0, 12.0f, 10.0f) && asked.pending);  // a step aside
        CHECKD(!RetargetWorked(asked, 11000, false, 1, 500.0f, 10.0f) && asked.pending); // taken to another map
        CHECKD(RetargetWorked(asked, 21000, false, 0, 16.0f, 10.0f) && !asked.pending);
        CHECKD(!RetargetWorked(asked, 31000, true, 0, 90.0f, 10.0f)); // counted once
        CountRetarget(asked, 1000 + kRetargetGapMs, 0, 10.0f, 10.0f);
        CHECKD(RetargetWorked(asked, 1000 + kRetargetGapMs + kRetargetOkMs, true, 0, 10.0f, 10.0f));
        CountRetarget(asked, 600000, 0, 10.0f, 10.0f);
        CHECKD(!RetargetWorked(asked, 600001 + kRetargetOkMs, true, 0, 90.0f, 10.0f) && !asked.pending); // too late

        // Unstuck's own park stays shut; a later park of the same search does not.
        CHECKD(IsUnstuckPark(5000, 5000) && !IsUnstuckPark(5001, 5000) && !IsUnstuckPark(5000, 0) && !IsUnstuckPark(0, 0));

        TortoiseBots::RecentOutcomes outcomes;
        CHECKD(!TriedToMove(outcomes, 100));
        outcomes.minute[0] = 101; // minute 100
        outcomes.counts[0][1][TortoiseBots::RO_EXECUTED] = 1; // choosing is not moving
        CHECKD(!TriedToMove(outcomes, 100));
        outcomes.counts[0][0][TortoiseBots::RO_FAILED] = 1;
        CHECKD(TriedToMove(outcomes, 100) && TriedToMove(outcomes, 103) && !TriedToMove(outcomes, 104));

        GuardCounts guard;
        guard.restored = 1; guard.orphans = 2; guard.leftovers = 6; guard.retargeted = 3; guard.retargetOk = 7;
        guard.held = 4; guard.idleLeft = 5;
        guard.Swept(300);
        guard.Swept(100);
        CHECKD(GuardPart(guard) == " guard=restored:1,orphans:2,leftovers:6,retargeted:3,retargetOk:7,held:4,idleLeft:5,"
            "sweepAvgUs:200,sweepMaxUs:300");
        guard.NextLine();
        CHECKD(GuardPart(guard) == " guard=restored:0,orphans:0,leftovers:0,retargeted:0,retargetOk:0,held:4,idleLeft:5,"
            "sweepAvgUs:0,sweepMaxUs:0");
    }

    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
