#pragma once

// Which successful casts get a bot_events.csv row of their own, so a dungeon
// run can be judged on them (2026-12-17: interrupts, tank cooldowns and
// potions wrote no log line, and "0 rows" could not tell "never used" from
// "not logged").
//
// No core includes: testable in tools/test_cooldown_use_log_policy.cpp.

#include <string>

namespace ai
{
    // The event name for a cast of `spell` (the action's lower-case spell
    // name), or nullptr when the cast gets no row.
    //   "InterruptCast": Kick, Pummel, Shield Bash, Counterspell, Silence.
    //   "DefensiveCast": the save-a-life cooldowns of a tank or a healer.
    //   "RezCast": a resurrection started on a dead party member (Redemption,
    //   Resurrection, Ancestral Spirit, Rebirth, and the druid's out-of-combat
    //   Revive, Turtle's), so a run's "revive in place" can be told from a
    //   spirit-healer revive.
    // Earth Shock is left out: shamans cast it for damage every few seconds.
    inline const char* CooldownUseEvent(const std::string& spell)
    {
        static const char* const interrupts[] = {"kick", "pummel", "shield bash", "counterspell", "silence"};
        static const char* const defensives[] = {"shield wall", "last stand", "lay on hands", "divine protection",
            "divine shield", "blessing of protection", "evasion", "barkskin", "frenzied regeneration"};
        for (const char* name : interrupts)
            if (spell == name)
                return "InterruptCast";
        for (const char* name : defensives)
            if (spell == name)
                return "DefensiveCast";
        static const char* const rezzes[] = {"redemption", "resurrection", "ancestral spirit", "rebirth", "revive"};
        for (const char* name : rezzes)
            if (spell == name)
                return "RezCast";
        return nullptr;
    }
}
