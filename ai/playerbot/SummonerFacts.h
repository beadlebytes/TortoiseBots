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
#include <iterator>
#include <mutex>
#include <string>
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

// The summon spell a creature is casting now (0: none).
inline std::uint32_t SummonCastOf(Unit* unit)
{
    if (!unit)
        return 0;
    for (CurrentSpellTypes type : {CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL})
        if (Spell* const spell = unit->GetCurrentSpell(type))
            if (spell->m_spellInfo && IsSummonSpell(spell->m_spellInfo))
                return spell->m_spellInfo->Id;
    return 0;
}

// The interrupts the H2 makeup check knows (rank 1 ids; a learned rank 1 stays in the spellbook): Kick, Pummel, Shield
// Bash (needs a shield), Earth Shock, Counterspell. A party with one counts no summons in its pull estimate: the
// summon cast (3605: 3 s) is its first interrupt target (InterruptTargetValue with summonerFirst).
constexpr std::uint32_t kSummonInterruptSpells[] = {1766, 6552, 72, 8042, 2139};

// H5b: which bot's interrupt went at a summon cast (CastInterruptSpellAction::Execute, any bot thread), read by the
// run's "summon cast ... interrupted by" line (SummonWatch::NoteCasts). One lock, taken only when an interrupt goes at
// a summon cast and when a watched summon cast stops: rare.
struct SummonInterruptNote
{
    std::string bot;
    std::uint32_t atMs = 0;
};

inline std::mutex& SummonInterruptLock()
{
    static std::mutex lock;
    return lock;
}

inline std::unordered_map<std::uint64_t, SummonInterruptNote>& SummonInterruptNotes()
{
    static std::unordered_map<std::uint64_t, SummonInterruptNote> notes;
    return notes;
}

inline void NoteSummonInterrupt(std::uint64_t casterRaw, std::string const& bot, std::uint32_t nowMs)
{
    std::lock_guard<std::mutex> guard(SummonInterruptLock());
    auto& notes = SummonInterruptNotes();
    if (notes.size() > 64) // a bound: notes nobody read (the caster left the run's read)
        for (auto it = notes.begin(); it != notes.end();)
            it = nowMs - it->second.atMs > 10000 ? notes.erase(it) : std::next(it);
    notes[casterRaw] = SummonInterruptNote{bot, nowMs};
}

// The bot whose interrupt went at the caster's summon cast within `withinMs` before now ("" none); the note is used up.
inline std::string TakeSummonInterrupter(std::uint64_t casterRaw, std::uint32_t nowMs, std::uint32_t withinMs = 3000)
{
    std::lock_guard<std::mutex> guard(SummonInterruptLock());
    auto& notes = SummonInterruptNotes();
    auto const it = notes.find(casterRaw);
    if (it == notes.end())
        return std::string();
    std::string const bot = nowMs - it->second.atMs <= withinMs ? it->second.bot : std::string();
    notes.erase(it);
    return bot;
}

// A hostile creature that summons: a summon in its list, or a summon cast under way now. Never a player's pet.
inline bool IsSummoner(Unit* unit)
{
    Creature* const creature = unit ? unit->ToCreature() : nullptr;
    if (!creature || creature->GetCharmerOrOwnerPlayerOrPlayerItself())
        return false;
    return SummonCastOf(creature) != 0 || CreatureSummonBodies(creature) != 0;
}

} // namespace ai
