// TEMPORARY (Jeff, 2026-12-18): the melee flank probe. Remove once 2 rounds show the share (telemetry register row
// 15): this file, MeleeFlankProbe.h, MeleeFlankProbeGlue.h, tools/test_melee_flank_probe.cpp, and the calls marked
// "melee flank probe" (BotManager, BotPacketAdapter, PlayerbotAISpells, MovementActions).

#include "MeleeFlankProbe.h"
#include "MeleeFlankProbeGlue.h"

#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../host/ModuleLog.h"

#include "Config/Config.h"
#include "Log.h"
#include "Player.h"
#include "SharedDefines.h"
#include "Spells/SpellEntry.h"
#include "Timer.h"
#include "Unit.h"
#include "WorldPacket.h"
#include "WorldSession.h"

#include <cstdlib>
#include <string>

namespace TortoiseBots
{
namespace MeleeFlankProbe
{
namespace
{
Counters& Totals()
{
    static Counters counters;
    return counters;
}

Marks& MemberMarks()
{
    static Marks marks;
    return marks;
}

char const* ClassName(std::uint8_t cls)
{
    switch (cls)
    {
        case CLASS_WARRIOR: return "warrior";
        case CLASS_PALADIN: return "paladin";
        case CLASS_HUNTER: return "hunter";
        case CLASS_ROGUE: return "rogue";
        case CLASS_PRIEST: return "priest";
        case CLASS_SHAMAN: return "shaman";
        case CLASS_MAGE: return "mage";
        case CLASS_WARLOCK: return "warlock";
        case CLASS_DRUID: return "druid";
        default: return "other";
    }
}

std::uint8_t MarkOf(Player* bot)
{
    return bot ? MemberMarks().Get(bot->GetGUIDLow()) : kNotMember;
}
} // namespace

bool On()
{
    static bool const on = []
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("MeleeFlankProbe"))
            if (entry.first == "AiPlayerbot.MeleeFlankProbe")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.MeleeFlankProbe", "0");
        bool const v = !value.empty() && std::atoi(value.c_str()) != 0;
        sLog.outString("TortoiseBots: run switch AiPlayerbot.MeleeFlankProbe: %s (temporary, read at load: dungeon-run "
            "melee arcs, parries, blocks, from-behind casts; one \"melee flank:\" line per class every 10 min)",
            v ? "on" : "off");
        return v;
    }();
    return on;
}

void MarkMember(Player* bot, bool heldByRun, bool tank, bool melee)
{
    if (!On() || !bot)
        return;
    MemberMarks().Set(bot->GetGUIDLow(), !heldByRun ? kNotMember : (tank ? kTank : (melee ? kMelee : kNotMember)));
}

void OnAttackState(WorldSession* session, WorldPacket const& packet)
{
    if (!On() || !session)
        return;
    // The recipient is the attacker (SendMessageToSet with self) or a bot near it. The swing is sent from the
    // attacker's own update, on its map's thread, so the recipient's and the target's positions are that thread's to
    // read when the recipient is the attacker or the target.
    Player* const me = session->GetPlayer();
    if (!me)
        return;
    AttackState s;
    if (!ParseAttackState(packet.contents(), packet.size(), s))
        return;
    std::uint64_t const mine = me->GetObjectGuid().GetRawValue();
    if (s.attacker == mine)
    {
        if (MarkOf(me) != kMelee)
            return;
        Unit* const victim = me->GetVictim();
        if (!victim || victim->GetObjectGuid().GetRawValue() != s.target)
            return;
        std::uint8_t const cls = me->GetClass();
        Totals().AddArc(cls, SwingFront, Arc(victim->GetPositionX(), victim->GetPositionY(), victim->GetOrientation(),
            me->GetPositionX(), me->GetPositionY()));
        if (s.targetState == kVictimParry)
            Totals().Add(cls, SwingParried);
        else if (s.targetState == kVictimDodge)
            Totals().Add(cls, SwingDodged);
        if (s.targetState == kVictimBlocks || s.blocked)
            Totals().Add(cls, SwingBlocked);
    }
    else if (s.target == mine && MarkOf(me) == kTank)
    {
        std::uint8_t const cls = me->GetClass();
        Totals().Add(cls, TankHitsTaken);
        if (s.targetState == kVictimParry)
            Totals().Add(cls, TankParried);
    }
}

void NoteCast(Player* bot, Unit* target, SpellEntry const* spell, bool castOk, bool refusedNotBehind)
{
    if (!On() || !bot || !spell || MarkOf(bot) != kMelee)
        return;
    std::uint8_t const cls = bot->GetClass();
    bool const fromBehind = spell->IsFromBehindOnlySpell();
    if (refusedNotBehind && fromBehind)
        Totals().Add(cls, BehindRefusedCast);
    if (!castOk)
        return;
    if (fromBehind)
        Totals().Add(cls, BehindCastOk);
    // A melee ability: on a hostile target in the bot's melee reach.
    if (target && target != bot && bot->IsHostileTo(target) && bot->CanReachWithMeleeAutoAttack(target))
        Totals().AddArc(cls, AbilityFront, Arc(target->GetPositionX(), target->GetPositionY(), target->GetOrientation(),
            bot->GetPositionX(), bot->GetPositionY()));
}

void NoteBehindProbeRefused(Player* bot, SpellEntry const* spell)
{
    if (!On() || !bot || !spell || MarkOf(bot) != kMelee || !spell->IsFromBehindOnlySpell())
        return;
    Totals().Add(bot->GetClass(), BehindRefusedProbe);
}

void NoteRearFlank(Player* bot)
{
    if (!On() || !bot || MarkOf(bot) != kMelee)
        return;
    Totals().Add(bot->GetClass(), RearFlankFired);
}

void MaybeLogSummary(std::uint32_t nowMs)
{
    if (!On())
        return;
    static std::uint32_t lineMs = 0;
    if (lineMs && WorldTimer::getMSTimeDiff(lineMs, nowMs) < 600000)
        return;
    bool const first = !lineMs;
    lineMs = nowMs ? nowMs : 1;
    for (std::uint8_t cls = 0; cls < kClassCount; ++cls)
    {
        std::string const body = Summary(Totals().Take(cls));
        if (!first && !body.empty())
            sLog.outString("TortoiseBots: melee flank (last 10 min) %s: %s", ClassName(cls), body.c_str());
    }
}

} // namespace MeleeFlankProbe
} // namespace TortoiseBots
