#pragma once

// AiPlayerbot.RpgSkipHoldSec: which objects hold their user, read from the game's data (policy/rpg/HoldObjectPolicy.h).

#include "playerbot/ServerFacade.h"
#include "playerbot/policy/rpg/HoldObjectPolicy.h"
#include "ObjectMgr.h"
#include "Timer.h"

namespace ai
{
namespace HoldObject
{
    // The auras that keep a bot from walking off.
    inline bool HoldsUser(uint32 aura)
    {
        return aura == SPELL_AURA_MOD_ROOT || aura == SPELL_AURA_MOD_STUN || aura == SPELL_AURA_MOD_CONFUSE ||
            aura == SPELL_AURA_MOD_FEAR || aura == SPELL_AURA_MOD_CHARM || aura == SPELL_AURA_MOD_POSSESS;
    }

    inline Hold OfSpell(uint32 spellId)
    {
        SpellEntry const* spell = spellId ? sServerFacade.LookupSpellInfo(spellId) : nullptr;
        if (spell)
            for (uint32 i = 0; i < MAX_EFFECT_INDEX; ++i)
                if (Spells::IsEffectAppliesAura(spell->Effect[i]) && HoldsUser(spell->EffectApplyAuraName[i]))
                    return Hold{ spellId, spell->GetDuration() };
        return Hold();
    }

    // The object's own spell, or the one of its linked trap: GameObject::Use casts both on the user. Summoning rituals are
    // left out: their spell is for somebody else.
    inline Hold OfObject(GameObjectInfo const* info)
    {
        if (!info)
            return Hold();
        uint32 own = 0;
        switch (info->type)
        {
            case GAMEOBJECT_TYPE_TRAP: own = info->trap.spellId; break;
            case GAMEOBJECT_TYPE_GOOBER: own = info->goober.spellId; break;
            case GAMEOBJECT_TYPE_SPELLCASTER: own = info->spellcaster.spellId; break;
            default: break;
        }
        uint32 const linked = info->GetLinkedGameObjectEntry();
        GameObjectInfo const* trap = linked ? sObjectMgr.GetGameObjectInfo(linked) : nullptr;
        return Longer(OfSpell(own), OfSpell(trap && trap->type == GAMEOBJECT_TYPE_TRAP ? trap->trap.spellId : 0));
    }

    // True = the bot leaves this object alone.
    inline bool Skips(Player* bot, GameObjectInfo const* info, From from)
    {
        uint32 const limitSec = LimitSec().load(std::memory_order_relaxed);
        if (!limitSec)
            return false;
        Hold const hold = OfObject(info);
        if (!TooLong(hold, limitSec))
            return false;
        if (Lines().Due(info->id, from, WorldTimer::getMSTime()))
            sLog.outString("TortoiseBots: skipped an object that holds its user bot=%s entry=%u spell=%u sec=%d from=%s", bot->GetName(),
                info->id, hold.spell, Seconds(hold.ms), Name(from));
        return true;
    }

    // Just before a bot uses an object or casts on it. Should an object hold a bot after all, this line names the way in.
    // One line for each use, with the setting off too.
    inline void NoteUse(Player* bot, GameObjectInfo const* info, From from)
    {
        Hold const hold = OfObject(info);
        if (TooLong(hold, ReportSec(LimitSec().load(std::memory_order_relaxed))))
            sLog.outString("TortoiseBots: used an object that holds its user bot=%s entry=%u spell=%u sec=%d from=%s", bot->GetName(),
                info->id, hold.spell, Seconds(hold.ms), Name(from));
    }
}
}
