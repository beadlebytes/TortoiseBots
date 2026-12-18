#pragma once

// H5 / H2 (pull tactics s8, Jeff 2026-12-18: "Goblin Engineers summon golems that get nasty if not handled"): the one
// summoner fact. A creature is a summoner when its creature_spells list holds a summon (the SPELL_EFFECT_SUMMON family),
// or it is casting one now. Two readers: the kill order (RunTuning summonerFirst: DungeonRun::PickPackFocus, the
// DpsTargetValue tournaments' HostileMobRole, the interrupt pick) and the pull estimate (RunTuning estimateSummons:
// Commander's ReadPullJoiners adds the summons as bodies). Read once per spell list and kept per thread (no lock,
// T4-safe, like HostileMobRole's heal read); a creature_spells reload needs a restart.
// The Deadmines engineer 622: list 6220 casts 3605 (a 3 s cast, SPELL_EFFECT_SUMMON_GUARDIAN of 2520, 60 s) at once
// in combat and every 70-90 s. The core unsummons such a guardian only when its owner is dead AND it has no one to
// fight (Pet::Update), so a golem fights on after its engineer died: the tank picks it up.

#include "playerbot/playerbot.h" // the core's Creature, Spell, SpellMgr and ObjectMgr, as every bot source has them

#include <cstdint>
#include <unordered_map>

namespace ai
{

// A summon effect of the SPELL_EFFECT_SUMMON family (not totems, not pets of players).
inline bool IsSummonEffect(std::uint32_t effect)
{
    return effect == SPELL_EFFECT_SUMMON || effect == SPELL_EFFECT_SUMMON_WILD ||
        effect == SPELL_EFFECT_SUMMON_GUARDIAN || effect == SPELL_EFFECT_SUMMON_POSSESSED ||
        effect == SPELL_EFFECT_SUMMON_DEMON;
}

// The creatures one cast of the spell summons (0: no summon): per summon effect its base points + 1, at least 1, at
// most 5 (a dice-rolled count is read at its base).
inline std::uint32_t SummonBodies(SpellEntry const* spell)
{
    if (!spell)
        return 0;
    std::uint32_t bodies = 0;
    for (int i = 0; i < MAX_EFFECT_INDEX; ++i)
        if (IsSummonEffect(spell->Effect[i]))
        {
            int const n = spell->EffectBasePoints[i] + 1;
            bodies += static_cast<std::uint32_t>(n < 1 ? 1 : n > 5 ? 5 : n);
        }
    return bodies;
}

inline bool IsSummonSpell(SpellEntry const* spell)
{
    return SummonBodies(spell) != 0;
}

// The bodies a creature's creature_spells list summons, one cast of each summon spell (0: not a summoner by its list).
inline std::uint32_t CreatureSummonBodies(Creature const* creature)
{
    CreatureInfo const* const info = creature ? creature->GetCreatureInfo() : nullptr;
    std::uint32_t const listId = info ? info->spell_list_id : 0;
    if (!listId)
        return 0;
    thread_local std::unordered_map<std::uint32_t, std::uint32_t> known;
    auto const it = known.find(listId);
    if (it != known.end())
        return it->second;
    std::uint32_t bodies = 0;
    if (CreatureSpellsList const* list = sObjectMgr.GetCreatureSpellsList(listId))
        for (CreatureSpellsEntry const& entry : *list)
            bodies += entry.spellId ? SummonBodies(sSpellMgr.GetSpellEntry(entry.spellId)) : 0;
    known[listId] = bodies;
    return bodies;
}

// A hostile creature that summons: a summon in its list, or a summon cast under way now. Never a player's pet.
inline bool IsSummoner(Unit* unit)
{
    Creature* const creature = unit ? unit->ToCreature() : nullptr;
    if (!creature || creature->GetCharmerOrOwnerPlayerOrPlayerItself())
        return false;
    for (CurrentSpellTypes type : {CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL})
        if (Spell* const spell = creature->GetCurrentSpell(type))
            if (IsSummonSpell(spell->m_spellInfo))
                return true;
    return CreatureSummonBodies(creature) != 0;
}

} // namespace ai
