#pragma once

// Pure rules for the dungeon run's pet leash (Commander: LeashRunPets, on the run leader's 1 Hz tick). A party
// bot's pet that fights away from the party holds its owner: Deadmines 2026-12-17 G1, Seliara's pet fought on the
// factory floor 11 yd below her, so she was summoned to the lead bot again and again (14:37-15:44) and went back
// each time, her summons were cancelled while the pet kept her in combat, and the run paused four times waiting for
// her. A pet away from its owner (farther than kRunPetLeashYd, or on another floor: more than kRunPetFloorDz above
// or below) is first called back (stop its attack, follow the owner); one still away kRunPetFetchMs later is fetched
// (the core's temporary unsummon and resummon, which puts it beside the owner). A pet far out on the same fight as
// the party (its victim the owner's or another party bot's victim, or attacking a party bot) is not called back for
// the distance alone, and on another floor only when farther than kRunPetPartyFloorYd: a party fight on a ramp or a
// stair landing puts the party's target 9+ yd below the tank, with the pet on it (wow review). No core includes: tools/test_run_pet_leash_policy.cpp tests these.

#include <cmath>
#include <cstdint>

namespace ai
{
    constexpr float kRunPetLeashYd = 45.0f;
    constexpr float kRunPetFloorDz = 8.0f;
    constexpr float kRunPetPartyFloorYd = 20.0f;
    constexpr std::uint32_t kRunPetFetchMs = 8000;

    enum class RunPetLeash : std::uint8_t
    {
        None,
        Recall, // stop the pet's attack, follow the owner
        Fetch,  // bring the pet to the owner (temporary unsummon and resummon)
    };

    struct RunPetLeashFacts
    {
        bool petAlive = false;
        bool ownerAlive = false;
        bool ownerReady = false;      // in the world, on the pet's map, not teleporting, not on a taxi
        float yd = 0.0f;              // pet to owner, 3D
        float dz = 0.0f;              // pet's height minus the owner's
        bool partyFight = false;      // the pet's fight is the party's (see above)
    };

    inline bool RunPetAway(const RunPetLeashFacts& f)
    {
        if (!f.petAlive || !f.ownerAlive || !f.ownerReady)
            return false;
        if (std::fabs(f.dz) > kRunPetFloorDz && (f.yd > kRunPetPartyFloorYd || !f.partyFight))
            return true;
        return f.yd > kRunPetLeashYd && !f.partyFight;
    }

    // One tick of `dtMs`; `awayMs` is the pet's own time away (the caller keeps it per pet, 0 when new).
    inline RunPetLeash RunPetLeashTick(const RunPetLeashFacts& f, std::uint32_t dtMs, std::uint32_t& awayMs)
    {
        if (!RunPetAway(f))
        {
            awayMs = 0;
            return RunPetLeash::None;
        }
        bool const first = awayMs == 0;
        awayMs += dtMs ? dtMs : 1;
        if (awayMs >= kRunPetFetchMs)
        {
            awayMs = 0;
            return RunPetLeash::Fetch;
        }
        return first ? RunPetLeash::Recall : RunPetLeash::None;
    }
}
