// Unit test for runtime/NearStayPolicy.h and the store in runtime/NearStay.h (LivingNearStay).
// Standalone: cl /std:c++17 /EHsc /I. tools\test_near_stay_policy.cpp
#include "runtime/NearStay.h"

#include <cstdio>

namespace N = TortoiseBots::NearStay;

static int g_fail = 0;
#define CHECKF(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

int main()
{
    // Distances are from the centre, and another map is never near.
    N::Centre const centre{0, 100.0f, 200.0f};
    CHECKF(N::Allowed(centre, 250.0f, 0, 350.0f, 200.0f), "on the edge");
    CHECKF(!N::Allowed(centre, 250.0f, 0, 350.5f, 200.0f), "past the edge");
    CHECKF(!N::Allowed(centre, 250.0f, 1, 100.0f, 200.0f), "another map");
    CHECKF(N::SearchYd(5000.0f, 250.0f) == 500.0f && N::SearchYd(300.0f, 250.0f) == 300.0f, "search cap");

    // Who gets a mark.
    N::MarkFacts trip;
    CHECKF(!N::MayMark(trip), "not a trip to a player");
    trip.toPlayer = true;
    CHECKF(N::MayMark(trip), "a free bot sent to a player");
    for (bool N::MarkFacts::* bound : {&N::MarkFacts::group, &N::MarkFacts::instance, &N::MarkFacts::owned,
        &N::MarkFacts::run, &N::MarkFacts::order})
    {
        N::MarkFacts facts = trip;
        facts.*bound = true;
        CHECKF(!N::MayMark(facts), "a bot that belongs to something");
    }

    // How long.
    CHECKF(N::StayMs(10, 20, 0.0f) == 600000 && N::StayMs(10, 20, 1.0f) == 1200000, "10 to 20 min");
    CHECKF(N::StayMs(10, 20, 0.5f) == 900000 && N::StayMs(20, 10, 0.0f) == 600000, "middle, swapped");
    CHECKF(N::StayMs(10, 20, 7.0f) == 1200000 && N::StayMs(10, 20, -1.0f) == 600000, "roll out of range");

    // Why it ends, in order.
    N::EndFacts facts;
    CHECKF(N::EndReason(facts) == N::End::None, "goes on");
    facts.noGoalMs = N::kIdleMs - 1;
    facts.viewerYd = N::kMovedYd;
    CHECKF(N::EndReason(facts) == N::End::None, "both just inside");
    facts.noGoalMs = N::kIdleMs;
    CHECKF(N::EndReason(facts) == N::End::Idle, "idle");
    facts.viewerYd = N::kMovedYd + 1.0f;
    CHECKF(N::EndReason(facts) == N::End::Moved, "moved");
    facts.timeUp = true;
    CHECKF(N::EndReason(facts) == N::End::Time, "time");
    facts.sameMap = false;
    CHECKF(N::EndReason(facts) == N::End::Gone, "another map");
    facts.asked = N::End::Need;
    CHECKF(N::EndReason(facts) == N::End::Need, "asked");
    facts.taken = true;
    CHECKF(N::EndReason(facts) == N::End::Group, "taken");
    facts.inWorld = false;
    CHECKF(N::EndReason(facts) == N::End::Gone, "offline");
    facts.parked = true;
    CHECKF(N::EndReason(facts) == N::End::Parked, "parked");
    facts.on = false;
    CHECKF(N::EndReason(facts) == N::End::Off, "off");

    // A search the stay emptied, and one that was empty anyway.
    CHECKF(N::MissedByStay(true, "nearstay=3,toofar=1", false, false), "rejected by the stay");
    CHECKF(!N::MissedByStay(true, "toofar=1", false, true), "rejected for something else");
    CHECKF(N::MissedByStay(true, "", true, true), "nothing in the capped search");
    CHECKF(!N::MissedByStay(true, "", true, false), "nothing in a full search");
    CHECKF(N::MissedByStay(false, "nearstay=3", false, true), "the stay ended during the pick");
    CHECKF(!N::MissedByStay(false, "toofar=1", false, true) && !N::MissedByStay(false, "", true, true), "no stay");
    CHECKF(N::BlockSec(true, false, 600) == 60 && N::BlockSec(true, false, 60) == 60, "a stay miss: a minute");
    CHECKF(N::BlockSec(true, true, 600) == 600, "a finished quest keeps its ten minutes");
    CHECKF(N::BlockSec(false, false, 600) == 600 && N::BlockSec(false, true, 600) == 600 && N::BlockSec(false, false, 60) == 60,
        "no stay: as ever");

    CHECKF(N::EndLine("Bob", 12, 40, N::End::Idle, 95500, 3, 212.4f) ==
        "near stay end bot=Bob level=12 zone=40 end=idle sec=95 goals=3 farYd=212", "end line");
    CHECKF(N::EndLine("Bob", 12, 40, N::End::Order, 1000, 1, FLT_MAX).find("farYd=-1") != std::string::npos, "other map");

    // The store.
    N::Service& stays = N::Service::Instance();
    N::Mark mark, got;
    CHECKF(!stays.FindLimit(7, got) && !stays.Take(7, got) && !stays.Size(), "empty");
    stays.NoteGoal(7, 0, 0.0f, 0.0f);
    CHECKF(!stays.Size(), "a note on no mark makes none");
    mark.name = "Bob";
    mark.centre = centre;
    mark.radiusYd = 250.0f;
    stays.Set(7, mark);
    CHECKF(stays.FindLimit(7, got) && got.Allows(0, 100.0f, 200.0f) && !got.Allows(0, 900.0f, 200.0f), "limits");
    CHECKF(!stays.FindLimit(8, got), "another bot");
    stays.NoteGoal(7, 0, 130.0f, 240.0f);
    stays.NoteGoal(7, 0, 103.0f, 204.0f);
    stays.NoteBlock(7, "a");
    stays.NoteBlock(7, "a");
    stays.SawGoal(7, 42);
    stays.Ask(7, N::End::Order);
    stays.Ask(7, N::End::Need);
    CHECKF(!stays.FindLimit(7, got), "free to go once it has asked");
    CHECKF(stays.Find(7, got) && got.asked == N::End::Order, "the first reason stands");
    CHECKF(stays.Snapshot().size() == 1 && stays.Size() == 1, "one mark");
    CHECKF(stays.Take(7, got) && got.goals == 2 && got.farYd == 50.0f && got.blocks.size() == 1 && got.lastGoalMs == 42 &&
        got.name == "Bob" && !stays.Size(), "taken whole");

    std::printf(g_fail ? "test_near_stay_policy: FAILED %d\n" : "test_near_stay_policy: passed\n", g_fail);
    return g_fail ? 1 : 0;
}
