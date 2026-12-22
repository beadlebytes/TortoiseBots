#include "../ai/playerbot/PoolFleePolicy.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::kPoolFleeHeadingCount;
using ai::kPoolFleeNoSpotBackoffMs;
using ai::FleePackPoint;
using ai::PoolFleeHeadingOffsets;
using ai::PoolFleeLandingWakesMob;
using ai::PoolFleeMobInReach;
using ai::PoolFleePackCentroid;
using ai::PoolFleeSearchBackedOff;

int main()
{
    std::cout << "Starting TortoiseBots pool flee policy tests...\n";

    // Straight back first, then alternating sides, widening to 90 degrees.
    {
        float out[kPoolFleeHeadingCount] = {};
        CHECK(PoolFleeHeadingOffsets(out) == kPoolFleeHeadingCount);
        CHECK(out[0] == 0.0f);
        for (int i = 1; i < kPoolFleeHeadingCount; i += 2)
        {
            CHECK(out[i] > 0.0f);
            CHECK(std::fabs(out[i] + out[i + 1]) < 1e-6f);
            if (i > 1)
                CHECK(out[i] > out[i - 2]);
        }
        CHECK(std::fabs(out[kPoolFleeHeadingCount - 2] - 1.5707963f) < 1e-5f);
        // Never a heading that turns back toward the target.
        for (int i = 0; i < kPoolFleeHeadingCount; ++i)
            CHECK(std::fabs(out[i]) <= 1.5707964f);
    }
    std::cout << "  [PASS] fan order: away, then +-22.5 .. +-90 degrees\n";

    // Backoff after a failed search: 2 s, wrap-safe, 0 = none.
    CHECK(!PoolFleeSearchBackedOff(0, 500));
    CHECK(PoolFleeSearchBackedOff(1000, 1000));
    CHECK(PoolFleeSearchBackedOff(1000, 1000 + kPoolFleeNoSpotBackoffMs - 1));
    CHECK(!PoolFleeSearchBackedOff(1000, 1000 + kPoolFleeNoSpotBackoffMs));
    CHECK(PoolFleeSearchBackedOff(0xFFFFFF00u, 0x00000100u)); // 512 ms across the wrap
    CHECK(!PoolFleeSearchBackedOff(0xFFFFFF00u, 0x00001000u));
    std::cout << "  [PASS] no-spot backoff window\n";

    // Unpulled mob: veto landings inside radius+margin that get closer.
    CHECK(PoolFleeLandingWakesMob(15.0f, 25.0f, 18.0f));
    CHECK(PoolFleeLandingWakesMob(19.5f, 25.0f, 18.0f));   // inside the 2 yd margin
    CHECK(!PoolFleeLandingWakesMob(20.5f, 25.0f, 18.0f));  // outside radius+margin
    CHECK(!PoolFleeLandingWakesMob(12.0f, 10.0f, 18.0f));  // already inside, stepping away
    CHECK(!PoolFleeLandingWakesMob(10.0f, 10.0f, 18.0f));  // not closer
    std::cout << "  [PASS] unpulled-mob landing veto\n";

    CHECK(PoolFleeMobInReach(30.0f, 18.0f, 16.0f));
    CHECK(!PoolFleeMobInReach(36.0f, 18.0f, 16.0f));
    std::cout << "  [PASS] mob pre-filter by one step\n";

    // Pack centroid: the average of the live attackers' positions; empty
    // means no pack. A bot between two mobs gets the middle, so the fan
    // finds the gap instead of stepping toward one of them.
    {
        struct Mob { float x, y; bool live; };
        auto posOf = [](Mob const& mob, float& x, float& y) {
            if (!mob.live)
                return false;
            x = mob.x;
            y = mob.y;
            return true;
        };
        std::vector<Mob> none;
        CHECK(!PoolFleePackCentroid(none, posOf).valid);
        std::vector<Mob> split = { { -10.0f, 0.0f, true }, { 10.0f, 0.0f, true } };
        FleePackPoint middle = PoolFleePackCentroid(split, posOf);
        CHECK(middle.valid);
        CHECK(std::fabs(middle.x) < 1e-6f && std::fabs(middle.y) < 1e-6f);
        std::vector<Mob> withCorpse = { { -10.0f, 0.0f, true }, { 10.0f, 0.0f, false }, { 0.0f, 6.0f, true } };
        FleePackPoint pair = PoolFleePackCentroid(withCorpse, posOf);
        CHECK(pair.valid);
        CHECK(std::fabs(pair.x + 5.0f) < 1e-5f && std::fabs(pair.y - 3.0f) < 1e-5f);
        std::cout << "  [PASS] pack centroid averages live attackers only\n";
    }
    // Same centroid over the flee tick's fixed stack scratch: a prefix over
    // a filled array (no per-tick heap vector) averages the same live pack.
    {
        struct StackMob { float x, y; bool live; };
        auto stackPosOf = [](StackMob const& mob, float& x, float& y) {
            if (!mob.live)
                return false;
            x = mob.x;
            y = mob.y;
            return true;
        };
        StackMob pack[ai::kPoolFleeMaxPackAttackers] = { { -10.0f, 0.0f, true }, { 10.0f, 0.0f, true } };
        FleePackPoint middle = PoolFleePackCentroid(ai::FleeAttackerPrefix<StackMob>{ pack, 2 }, stackPosOf);
        CHECK(middle.valid);
        CHECK(std::fabs(middle.x) < 1e-6f && std::fabs(middle.y) < 1e-6f);
        std::cout << "  [PASS] pack centroid runs on stack scratch\n";
    }

    // FleeStepCap: the first walk check of a turn always runs, later ones only inside the turn's time.
    CHECK(ai::PoolFleeMayCheckPath(0, 0));
    CHECK(ai::PoolFleeMayCheckPath(0, 1000000));
    CHECK(ai::PoolFleeMayCheckPath(1, ai::kPoolFleeTurnUs - 1));
    CHECK(!ai::PoolFleeMayCheckPath(1, ai::kPoolFleeTurnUs));
    std::cout << "  [PASS] walk checks per turn\n";

    // The search goes on at the heading that was not asked, for the same attacker, for a while.
    ai::FleeSearchFrom const here{ 7, 1, 100.0f, 200.0f, 10.0f, 0.0f };
    {
        ai::FleeSearchFrom other = here;
        other.target = 8;
        ai::FleeSearchResume resume;
        CHECK(resume.Begin(here, 1000) == 0);
        resume.Stop(3, here, 1000);
        CHECK(resume.Begin(here, 1100) == 3);
        CHECK(resume.Begin(other, 1100) == 0);
        CHECK(resume.Begin(here, 1000 + ai::kPoolFleeResumeMs - 1) == 3);
        CHECK(resume.Begin(here, 1000 + ai::kPoolFleeResumeMs) == 0);
        resume.Stop(4, here, 0xFFFFFF00u); // the ms clock wraps
        CHECK(resume.Begin(here, 0x100u) == 4);
        resume.Done();
        CHECK(resume.Begin(here, 0x100u) == 0);
        std::cout << "  [PASS] a stopped search goes on\n";
    }

    // From another place, or with "away" turned, it starts over at "straight away".
    {
        ai::FleeSearchResume resume;
        resume.Stop(4, here, 1000);
        auto from = [&](std::uint32_t mapId, float dx, float dz, float away) {
            ai::FleeSearchFrom f = here;
            f.mapId = mapId;
            f.x += dx;
            f.z += dz;
            f.away = away;
            return f;
        };
        CHECK(resume.Begin(from(1, 1.0f, 1.0f, 0.3f), 1100) == 4);
        CHECK(resume.Begin(from(1, 2.0f, 0.0f, 0.0f), 1100) == 0); // moved
        CHECK(resume.Begin(from(1, 0.0f, 2.0f, 0.0f), 1100) == 0); // other floor
        CHECK(resume.Begin(from(0, 0.0f, 0.0f, 0.0f), 1100) == 0); // other map
        CHECK(resume.Begin(from(1, 0.0f, 0.0f, 0.5f), 1100) == 0); // the mob went round it
        CHECK(resume.Begin(from(1, 0.0f, 0.0f, 3.1f), 1100) == 0);
        CHECK(resume.Begin(from(1, 0.0f, 0.0f, 6.2f), 1100) == 4); // same direction, other side of 2 PI
        // Steps under the limit add up: the place stays the one the search began at.
        resume.Stop(5, from(1, 1.0f, 0.0f, 0.0f), 1200);
        CHECK(resume.Begin(from(1, 1.0f, 0.0f, 0.0f), 1300) == 5);
        CHECK(resume.Begin(from(1, 2.0f, 0.0f, 0.0f), 1300) == 0);
        // Stopped anew from the other place, it goes on from there.
        resume.Stop(1, from(1, 2.0f, 0.0f, 0.0f), 1400);
        CHECK(resume.Begin(from(1, 2.0f, 0.0f, 0.0f), 1500) == 1);
        CHECK(resume.Begin(here, 1500) == 0);
        std::cout << "  [PASS] a stopped search does not follow the bot elsewhere\n";
    }

    // The worst ground: every check takes longer than the turn's time. Each heading is still asked once, in
    // order, one per turn, and a good last heading is found.
    {
        ai::FleeSearchResume resume;
        std::vector<int> asked;
        int turns = 0;
        bool moved = false, ended = false;
        while (!moved && !ended && turns < 50)
        {
            ++turns;
            std::uint32_t const nowMs = 1000 + turns * 200;
            std::uint64_t spentUs = 500;
            int checks = 0;
            bool stopped = false;
            for (int i = resume.Begin(here, nowMs); i < kPoolFleeHeadingCount; ++i)
            {
                if (!ai::PoolFleeMayCheckPath(checks, spentUs))
                {
                    resume.Stop(i, here, nowMs);
                    stopped = true;
                    break;
                }
                ++checks;
                asked.push_back(i);
                spentUs += 15000;
                if (i == kPoolFleeHeadingCount - 1)
                {
                    moved = true;
                    break;
                }
            }
            CHECK(checks == 1);
            ended = !stopped;
        }
        CHECK(moved);
        CHECK(turns == kPoolFleeHeadingCount);
        CHECK(int(asked.size()) == kPoolFleeHeadingCount);
        for (int i = 0; i < kPoolFleeHeadingCount; ++i)
            CHECK(asked[i] == i);
        std::cout << "  [PASS] a capped search asks every heading once\n";
    }

    // Landings it could not walk to: same map, start and landing, for kFleeBlockedMs.
    {
        ai::FleeBlockedMemory blocked;
        CHECK(!blocked.IsBlocked(0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0)); // empty slots match nothing
        blocked.Remember(1, 100.0f, 200.0f, 10.0f, 116.0f, 200.0f, 5000);
        CHECK(blocked.IsBlocked(1, 100.0f, 200.0f, 10.0f, 116.0f, 200.0f, 5000));
        CHECK(blocked.IsBlocked(1, 101.0f, 200.0f, 11.0f, 117.0f, 200.0f, 6000));
        CHECK(!blocked.IsBlocked(0, 100.0f, 200.0f, 10.0f, 116.0f, 200.0f, 6000));
        CHECK(!blocked.IsBlocked(1, 102.0f, 200.0f, 10.0f, 116.0f, 200.0f, 6000)); // moved
        CHECK(!blocked.IsBlocked(1, 100.0f, 200.0f, 12.0f, 116.0f, 200.0f, 6000)); // other floor
        CHECK(!blocked.IsBlocked(1, 100.0f, 200.0f, 10.0f, 116.0f, 202.0f, 6000)); // other landing
        CHECK(blocked.IsBlocked(1, 100.0f, 200.0f, 10.0f, 116.0f, 200.0f, 5000 + ai::kFleeBlockedMs - 1));
        CHECK(!blocked.IsBlocked(1, 100.0f, 200.0f, 10.0f, 116.0f, 200.0f, 5000 + ai::kFleeBlockedMs));
        // The oldest goes first when it is full, and one whole search fits.
        CHECK(ai::kFleeBlockedSpots >= kPoolFleeHeadingCount);
        for (int i = 1; i < ai::kFleeBlockedSpots; ++i)
            blocked.Remember(1, 100.0f, 200.0f, 10.0f, 116.0f + 10.0f * i, 200.0f, 5000);
        CHECK(blocked.IsBlocked(1, 100.0f, 200.0f, 10.0f, 116.0f, 200.0f, 5000));
        blocked.Remember(1, 100.0f, 200.0f, 10.0f, 0.0f, 200.0f, 5000);
        CHECK(!blocked.IsBlocked(1, 100.0f, 200.0f, 10.0f, 116.0f, 200.0f, 5000));
        CHECK(blocked.IsBlocked(1, 100.0f, 200.0f, 10.0f, 0.0f, 200.0f, 5000));
        std::cout << "  [PASS] landings it could not walk to\n";
    }

    std::cout << "All pool flee policy tests passed.\n";
    return 0;
}
