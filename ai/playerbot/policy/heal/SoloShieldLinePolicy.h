#pragma once

// Solo priest shield diag (AiPlayerbot.PriestShieldSoloLog, default 0; vault task "solo priest shield loop").
// Jeff saw a solo priest stand by a mob re-shielding until it died (Silverheart, level 23, Duskwood,
// 2026-12-20). The cause is not confirmed: mana, target and the actions between the shields were not logged.
// This writes one line per Power Word: Shield a solo priest casts in combat, so the loop can be read: what hit
// it, how much mana it had, what it did between shields and how long since the last one. Log only.
//
// Pure: callers pass game facts; tested in tools/test_solo_shield_line.cpp.

#include <cstdint>
#include <cstdio>
#include <string>

namespace ai
{
namespace SoloShieldLine
{
    // Only a priest with no group, in combat: the loop Jeff saw. A grouped priest shields others by design.
    inline bool ShouldWrite(bool switchOn, bool inGroup, bool inCombat)
    {
        return switchOn && !inGroup && inCombat;
    }

    // Seconds since this bot's previous line, or -1 for its first (or one more than 10 min ago: a new fight).
    inline int SinceSeconds(uint32_t lastMs, uint32_t nowMs)
    {
        if (!lastMs)
            return -1;
        uint32_t const diff = nowMs - lastMs;
        return diff > 600000u ? -1 : static_cast<int>(diff / 1000u);
    }

    struct Line
    {
        std::string bot;
        uint32_t level = 0;
        float hpPct = 0.0f;
        float manaPct = 0.0f;
        uint32_t mana = 0;
        uint32_t attackers = 0;      // units attacking the priest
        std::string attacker = "none"; // nearest attacker: name/entry, or name/player
        uint32_t attackerLevel = 0;
        float attackerYd = -1.0f;
        std::string target = "none"; // the priest's own target (what it fights)
        bool moving = false;
        bool shieldUp = false;       // a shield aura was still on when it cast (the cast replaced it)
        int since = -1;
        std::string actions = "-";   // newest>older>oldest; the newest is this shield
    };

    inline std::string Format(Line const& l)
    {
        char buf[160];
        std::string s = "priest shield solo: bot=" + l.bot;
        std::snprintf(buf, sizeof(buf), " lvl=%u hp=%.0f mana=%.0f (%u)", l.level, l.hpPct, l.manaPct, l.mana);
        s += buf;
        std::snprintf(buf, sizeof(buf), " attackers=%u", l.attackers);
        s += buf;
        s += " att=" + l.attacker;
        if (l.attackerYd >= 0.0f)
        {
            std::snprintf(buf, sizeof(buf), " att_lvl=%u att_d=%.1f", l.attackerLevel, l.attackerYd);
            s += buf;
        }
        s += " target=" + l.target;
        s += l.moving ? " moving=1" : " moving=0";
        s += l.shieldUp ? " shieldup=1" : " shieldup=0";
        if (l.since < 0)
            s += " since=first";
        else
        {
            std::snprintf(buf, sizeof(buf), " since=%ds", l.since);
            s += buf;
        }
        s += " actions=" + l.actions;
        return s;
    }
}
}
