
#include "playerbot/playerbot.h"
#include "PaladinTriggers.h"
#include "PaladinActions.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/DungeonPlanMgr.h"
#include "runtime/policy/class/JudgementUpkeepPolicy.h"
#include "playerbot/RunTuningConfig.h"
#include "runtime/policy/class/HolyMeleeWeavePolicy.h"

using namespace ai;

// Tortoise Holy Paladin: Daybreak target finder predicate.
// Match a party member who has the Daybreak buff (spell 51322 specifically;
// other "Daybreak" entries 50931 / 51323 are different mechanics — talent
// passive and old vanilla effect respectively) AND HP < 95% (so the heal
// has somewhere to land).
class PlayerWithDaybreakPredicate : public FindPlayerPredicate, public PlayerbotAIAware
{
public:
    PlayerWithDaybreakPredicate(PlayerbotAI* ai)
        : PlayerbotAIAware(ai), FindPlayerPredicate() {}

    virtual bool Check(Unit* unit) override
    {
        if (!unit || !sServerFacade.IsAlive(unit))
            return false;
        // 51322 is the Daybreak buff applied on crit-heals (boost healing
        // taken + max HP). Distinct from 50931 (old) and 51323 (talent).
        if (!ai->HasAura(51322, unit))
            return false;
        // Only return targets that actually need healing — top off allies
        // already at full HP would waste the buff window.
        uint32 hp = unit->GetHealth();
        uint32 maxHp = unit->GetMaxHealth();
        if (maxHp == 0)
            return false;
        return (hp * 100 / maxHp) < 95;
    }
};

Unit* PartyMemberWithDaybreakValue::Calculate()
{
    PlayerWithDaybreakPredicate predicate(ai);
    return FindPartyMember(predicate);
}

bool SealTrigger::IsActive()
{
	Unit* target = GetTarget();
	return !ai->HasAura("seal of justice", target) &&
        !ai->HasAura("seal of command", target) &&
		!ai->HasAura("seal of righteousness", target) &&
		!ai->HasAura("seal of light", target) &&
        !ai->HasAura("seal of wisdom", target) &&
        AI_VALUE2(bool, "combat", "self target");
}

bool SealInMeleeTrigger::IsActive()
{
	if (!SealTrigger::IsActive())
		return false;
	Unit* target = AI_VALUE(Unit*, "current target");
	return target && bot->CanReachWithMeleeAutoAttack(target);
}

namespace
{
// Judgement's range (spell_template rangeIndex 7, the same 10 yd the
// "judgement" action uses).
constexpr float kJudgementRangeYd = 10.0f;

struct JudgementUpkeepState
{
    TortoiseBots::JudgementKind kind = TortoiseBots::JudgementKind::None;
    bool anySealUp = false;
    bool wantedSealUp = false;
    bool needsRefresh = false;
    bool judgementReady = false;
};

// One read of the situation for the three upkeep triggers. Cheap exits first
// (toggle, group, target, spells known); the group walk and the aura read only
// run for a grouped paladin on a boss / elite in judging range. No DB access,
// no world scan: the group list and the target's aura list only.
JudgementUpkeepState ReadJudgementUpkeep(PlayerbotAI* ai, Player* bot, bool wantWisdom, bool wantLight, bool wantCrusader = false)
{
    using namespace TortoiseBots;
    JudgementUpkeepState state;

    if (!sPlayerbotAIConfig.paladinJudgementUpkeep)
        return state;
    Group* group = bot->GetGroup();
    if (!group || group->GetMembersCount() < 2)
        return state;
    AiObjectContext* context = ai->GetAiObjectContext();
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || target->IsPlayer() || !sServerFacade.IsAlive(target) || bot->GetDistance(target) > kJudgementRangeYd)
        return state;
    if ((wantWisdom && !ai->HasSpell("seal of wisdom")) || (wantLight && !ai->HasSpell("seal of light")) ||
        (wantCrusader && !ai->HasSpell("seal of the crusader")) || !ai->HasSpell("judgement"))
        return state;

    Creature* creature = dynamic_cast<Creature*>(target);
    CreatureInfo const* info = creature ? creature->GetCreatureInfo() : nullptr;
    bool const eliteOrBoss = info && (info->rank == CREATURE_ELITE_ELITE || info->rank == CREATURE_ELITE_RAREELITE ||
        info->rank == CREATURE_ELITE_WORLDBOSS);
    bool const inInstance = bot->FindMap() && bot->GetMap()->IsDungeon();
    bool const inFiveMan = inInstance && !bot->GetMap()->IsRaid();
    if (!eliteOrBoss && !inInstance)
        return state;

    uint8 const mana = AI_VALUE2(uint8, "mana", "self target");
    bool const healer = ai->IsHeal(bot);
    bool partyNeedsHealing = false;
    if (healer)
    {
        Unit* toHeal = AI_VALUE(Unit*, "party member to heal");
        partyNeedsHealing = toHeal && toHeal->GetHealthPercent() < (float)sPlayerbotAIConfig.mediumHealth;
    }
    if (!JudgementUpkeepAffordable(healer, mana, (uint8)sPlayerbotAIConfig.mediumMana, partyNeedsHealing))
        return state;

    // One walk of the group: the paladin bots (owner rule) and, when the target
    // is not an elite, whether a tank is on it.
    JudgementPaladin paladins[kMaxJudgementPaladins];
    std::size_t paladinCount = 0;
    bool tankTarget = false;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || !sServerFacade.IsAlive(member))
            continue;

        if (!eliteOrBoss && !tankTarget && PlayerbotAI::IsTank(member))
        {
            PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
            if (memberAi)
            {
                Unit* memberTarget = memberAi->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
                tankTarget = memberTarget == target;
            }
            else
                tankTarget = member->GetSelectionGuid() == target->getObjectGuid();
        }

        if (member->GetClass() != CLASS_PALADIN || paladinCount >= kMaxJudgementPaladins)
            continue;
        PlayerbotAI* paladinAi = member == bot ? ai : PlayerbotAIStorage::Instance().GetAI(member);
        if (!paladinAi)
            continue; // a player paladin: not ours to assign
        if (member != bot && (member->GetMapId() != bot->GetMapId() || bot->GetDistance(member) > 100.0f))
            continue;
        JudgementPaladin& entry = paladins[paladinCount++];
        entry.id = member->GetObjectGuid().GetRawValue();
        entry.healer = PlayerbotAI::IsHeal(member);
        entry.tank = PlayerbotAI::IsTank(member);
        entry.canWisdom = paladinAi->HasSpell("seal of wisdom");
        entry.canLight = paladinAi->HasSpell("seal of light");
        entry.canCrusader = paladinAi->HasSpell("seal of the crusader");
    }

    if (!IsJudgementUpkeepTarget(true, eliteOrBoss, tankTarget && inInstance, (uint8)target->GetHealthPercent()))
        return state;

    bool const tankMayOwnWisdom = sPlayerbotAIConfig.protPaladinDungeonWisdom && inFiveMan;
    // The crusader owner: the bot's run tuning (its genome's while bound, else the config's; every paladin of one run
    // reads the same).
    state.kind = JudgementKindFor(bot->GetObjectGuid().GetRawValue(), paladins, paladinCount, tankMayOwnWisdom,
        RunTuningFor(bot->GetObjectGuid().GetRawValue()).paladinJudgementCrusader != 0);
    if (state.kind == JudgementKind::None)
        return state;

    char const* const debuffName = state.kind == JudgementKind::Wisdom ? "judgement of wisdom" :
        state.kind == JudgementKind::Light ? "judgement of light" : "judgement of the crusader";
    char const* const sealName = state.kind == JudgementKind::Wisdom ? "seal of wisdom" :
        state.kind == JudgementKind::Light ? "seal of light" : "seal of the crusader";
    // The debuff counts whoever applied it: a player paladin's still-fresh
    // Judgement is left alone and refreshed only once it is about to lapse.
    Aura* debuff = ai->GetAura(debuffName, target);
    state.needsRefresh = JudgementNeedsRefresh(debuff != nullptr, debuff ? debuff->GetAuraDuration() : 0);
    state.anySealUp = ai->HasAnyAuraOf(bot, "seal of justice", "seal of command", "seal of righteousness", "seal of light", "seal of wisdom",
        "seal of the crusader", NULL);
    state.wantedSealUp = ai->HasAura(sealName, bot);
    uint32 const judgementId = AI_VALUE2(uint32, "spell id", "judgement");
    state.judgementReady = judgementId && !bot->HasSpellCooldown(judgementId);
    return state;
}
} // namespace

bool JudgementUpkeepTrigger::IsActive()
{
    using namespace TortoiseBots;
    JudgementUpkeepState const state = ReadJudgementUpkeep(ai, bot, step == Step::SealWisdom, step == Step::SealLight,
        step == Step::SealCrusader);

    if (step == Step::Judge)
        return ShouldCastUpkeepJudgement(state.kind, state.wantedSealUp, state.needsRefresh);

    // A Seal step fires only for the owner of its own debuff.
    JudgementKind const mine = step == Step::SealWisdom ? JudgementKind::Wisdom :
        step == Step::SealLight ? JudgementKind::Light : JudgementKind::Crusader;
    bool const refillEmptySlot = UpkeepRefillsEmptySlot(ai->IsTank(bot), mine);
    return state.kind == mine &&
        ShouldCastUpkeepSeal(state.kind, state.anySealUp, state.wantedSealUp, state.needsRefresh, state.judgementReady, refillEmptySlot);
}

bool ProtPaladinSealTrigger::BalancedIsActive()
{
    using namespace TortoiseBots;
    uint32 const now = WorldTimer::getMSTime();
    if (!AI_VALUE2(bool, "combat", "self target"))
    {
        combatStartMs = 0;
        return false;
    }
    // A combat trigger is not evaluated out of combat, so a gap since the last evaluation marks a new fight (wow's
    // review of ac8243ccd: the first fight's start stayed, and every later fight skipped the opening).
    if (!combatStartMs || !lastEvalMs || WorldTimer::getMSTimeDiff(lastEvalMs, now) >= 3000)
        combatStartMs = now;
    lastEvalMs = now;
    ProtPaladinSeal current = ProtPaladinSeal::None;
    if (ai->HasAura("seal of wisdom", bot))
        current = ProtPaladinSeal::Wisdom;
    else if (ai->HasAura("seal of light", bot))
        current = ProtPaladinSeal::Light;
    else if (ai->HasAura("seal of righteousness", bot))
        current = ProtPaladinSeal::Righteousness;
    if (uint8(current) != lastSeal)
    {
        lastSeal = uint8(current);
        sealChangeMs = now;
    }
    // Threat secured: past the opening, every mob within 30 yd fighting the party is on the tank, and nobody is at
    // 90% of the tank's threat on its target.
    bool secured = WorldTimer::getMSTimeDiff(combatStartMs, now) >= kProtSealOpeningMs;
    if (secured)
    {
        for (ObjectGuid const& guid : AI_VALUE(std::list<ObjectGuid>, "attackers"))
        {
            Unit* const unit = ai->GetUnit(guid);
            if (!unit || !sServerFacade.IsAlive(unit) || !sServerFacade.IsDistanceLessThan(sServerFacade.GetDistance2d(bot, unit), 30.0f))
                continue;
            if (unit->GetVictim() && unit->GetVictim() != bot)
            {
                secured = false;
                break;
            }
        }
    }
    Unit* const target = AI_VALUE(Unit*, "current target");
    if (secured && target && target->CanHaveThreatList())
    {
        float const mine = target->GetThreatManager().getThreat(bot);
        float other = 0.0f;
        for (HostileReference* ref : target->GetThreatManager().getThreatList())
            if (ref && ref->getTarget() && ref->getTarget() != bot)
                other = std::max(other, ref->getThreat());
        secured = mine > 0.0f && other < mine * 0.9f;
    }
    ProtSealInput in;
    in.knowsWisdom = ai->HasSpell("seal of wisdom");
    in.knowsLight = ai->HasSpell("seal of light");
    in.manaPct = AI_VALUE2(uint8, "mana", "self target");
    in.healthPct = AI_VALUE2(uint8, "health", "self target");
    in.threatSecured = secured;
    in.current = current;
    RunTuning const tuning = RunTuningFor(bot->GetObjectGuid().GetRawValue()); // the run's genome, else the config
    in.wisdomManaPct = uint8(tuning.protSealWisdomManaPct);
    in.wisdomEmergencyPct = uint8(tuning.protSealWisdomEmergencyPct);
    in.lightHealthPct = uint8(tuning.protSealLightHealthPct);
    ProtPaladinSeal const wanted = ProtPaladinBalancedSeal(in);
    ProtPaladinSeal const mine = wisdom ? ProtPaladinSeal::Wisdom : light ? ProtPaladinSeal::Light : ProtPaladinSeal::Righteousness;
    if (wanted != mine)
        return false;
    bool const otherSealUp = current == ProtPaladinSeal::None &&
        ai->HasAnyAuraOf(bot, "seal of justice", "seal of command", "seal of the crusader", NULL);
    // An empty slot (a Judgement spent the seal): the refill row casts at once, whatever the reseal pacing.
    if (refill)
        return current == ProtPaladinSeal::None && !otherSealUp;
    if (current == ProtPaladinSeal::None && !otherSealUp)
        return false; // the refill row's
    // Seal of Justice or Command up: the slot is not empty, so the reseal waits like any swap.
    uint32 const sinceChange = WorldTimer::getMSTimeDiff(sealChangeMs, now);
    if (otherSealUp)
        return sinceChange >= kProtSealResealMs;
    return ProtPaladinResealNow(wanted, current, sinceChange);
}

bool ProtPaladinSealTrigger::IsActive()
{
    using namespace TortoiseBots;
    if (RunTuningFor(bot->GetObjectGuid().GetRawValue()).protSealBalance)
        return BalancedIsActive();
    if (light || refill)
        return false;
    if (!AI_VALUE2(bool, "combat", "self target"))
        return false;

    Unit* const target = AI_VALUE(Unit*, "current target");
    Creature* const creature = target && target->IsCreature() ? static_cast<Creature*>(target) : nullptr;
    bool const targetIsBoss = creature &&
        (creature->IsWorldBoss() || ai::GetDungeonPlans().IsBossEntry(creature->GetMapId(), creature->GetEntry()));
    bool const inFiveMan = bot->IsInWorld() && bot->FindMap() && bot->GetMap()->IsDungeon() && !bot->GetMap()->IsRaid();
    bool const lowMana = AI_VALUE2(uint8, "mana", "self target") < sPlayerbotAIConfig.mediumMana;
    bool const knowsWisdom = ai->HasSpell("seal of wisdom");

    ProtPaladinSeal const wanted = ProtPaladinWantedSeal(
        sPlayerbotAIConfig.protPaladinDungeonWisdom, inFiveMan, targetIsBoss, lowMana, knowsWisdom);

    if (wisdom)
    {
        if (wanted != ProtPaladinSeal::Wisdom)
            return false;
        if (lowMana)
            return !ai->HasAura("seal of wisdom", bot);
    }
    else
    {
        if (wanted != ProtPaladinSeal::Righteousness)
            return false;
    }

    return !ai->HasAnyAuraOf(bot, "seal of justice", "seal of command", "seal of righteousness", "seal of light", "seal of wisdom", NULL);
}

bool BlessingTrigger::IsActive()
{
    Unit* target = GetTarget();
    if (target)
    {
        std::vector<std::string> altBlessings;
        std::vector<std::string> haveBlessings;
        altBlessings.push_back("blessing of might");
        altBlessings.push_back("blessing of wisdom");
        altBlessings.push_back("blessing of kings");
        altBlessings.push_back("blessing of sanctuary");
        altBlessings.push_back("blessing of salvation");
        altBlessings.push_back("blessing of light");

        for (auto blessing : altBlessings)
        {
            if (AI_VALUE2(uint32, "spell id", blessing))
            {
                haveBlessings.push_back(blessing);

                const std::string greaterBlessing = "greater " + blessing;
                if (AI_VALUE2(uint32, "spell id", greaterBlessing))
                {
                    haveBlessings.push_back(greaterBlessing);
                }
            }
        }

        if (haveBlessings.empty())
        {
            return false;
        }

        bool noBlessings = true;
        for (auto blessing : haveBlessings)
        {
            if (ai->HasMyAura(blessing, bot))
            {
                noBlessings = false;
            }
        }

        return noBlessings;
    }

    return false;
}

bool GreaterBlessingTrigger::IsActive()
{
    Unit* target = GetTarget();
    if (target)
    {
        if (!bot->GetMap()->IsDungeon() && !bot->GetMap()->IsBattleGround())
            return false;

        std::vector<std::string> altBlessings;
        std::vector<std::string> haveBlessings;
        altBlessings.push_back("blessing of might");
        altBlessings.push_back("blessing of wisdom");
        altBlessings.push_back("blessing of kings");
        altBlessings.push_back("blessing of sanctuary");
        altBlessings.push_back("blessing of salvation");
        altBlessings.push_back("blessing of light");

        for (auto blessing : altBlessings)
        {
            const std::string greaterBlessing = "greater " + blessing;
            if (AI_VALUE2(uint32, "spell id", greaterBlessing))
            {
                haveBlessings.push_back(greaterBlessing);
            }
        }

        if (haveBlessings.empty())
        {
            return false;
        }

        bool noBlessings = true;
        for (auto blessing : haveBlessings)
        {
            if (ai->HasMyAura(blessing, bot))
            {
                noBlessings = false;
            }
        }

        return noBlessings;
    }

    return false;
}

// A group member (or the bot itself) this bot could still bless: it holds
// no blessing FROM THIS BOT and at least one role-priority pick is
// uncovered by any caster. Mirrors CastBlessingOnPartyAction::GetTarget so
// the trigger and the action always resolve the same member. Core aura rule
// (one blessing per target per caster): own live aura blocks (a second cast
// would evict it); another paladin's aura never blocks (different casters
// stack — each member converges to one blessing from EACH paladin).
Unit* FindBlessingCandidate(PlayerbotAI* ai, Player* bot, bool greaterOnly)
{
    static char const* const kBlessings[] =
    {
        "blessing of might", "blessing of wisdom", "blessing of kings",
        "blessing of sanctuary", "blessing of salvation", "blessing of light",
    };

    bool knowsAny = false;
    for (char const* blessing : kBlessings)
    {
        std::string const base(blessing);
        std::string const greaterBlessing = "greater " + base;
        bool const known = greaterOnly
            ? ai->GetAiObjectContext()->GetValue<uint32>("spell id", greaterBlessing)->Get() != 0
            : ai->GetAiObjectContext()->GetValue<uint32>("spell id", base)->Get() != 0;
        if (known)
        {
            knowsAny = true;
            break;
        }
    }

    if (!knowsAny)
        return nullptr;

    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return nullptr;

    std::list<Player*> healers, tanks, others;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member->GetMapId() != bot->GetMapId())
            continue;
        // Hidden GM masters can never land a spell (see the action-side
        // scan): skip them so they never wedge the trigger either.
        if (member != bot && member->GetVisibility() == VISIBILITY_OFF)
            continue;
        if (member == bot)
        {
            others.push_back(member);
            continue;
        }
        if (ai->IsHeal(member))
            healers.push_back(member);
        else if (ai->IsTank(member))
            tanks.push_back(member);
        else
            others.push_back(member);
    }

    // Visit rule: own live blessing blocks; any same-family cover from any
    // caster blocks that family only. (The action's full role-priority pick
    // runs at cast time; the trigger only needs "something could land".)
    auto CouldBless = [&](Player* member)
    {
        std::string const ordered = OrderedBlessingFor(ai, member);
        if (!ordered.empty())
            return !ai->HasAura(ordered, member) && !ai->HasAura("greater " + ordered, member);
        for (char const* blessing : kBlessings)
        {
            std::string const base(blessing);
            if (ai->HasMyAura(base, member) || ai->HasMyAura("greater " + base, member))
                return false;
        }
        return true;
    };

    for (std::list<Player*>* bucket : { &healers, &tanks, &others })
    {
        for (Player* member : *bucket)
        {
            if (sServerFacade.getDistance2d(member, bot) > 30.0f)
                continue;
            if (CouldBless(member) && sServerFacade.IsWithinLOSInMap(bot, member))
                return member;
        }
    }

    // Pets after every player, single blessings only (same as the action).
    if (greaterOnly)
        return nullptr;
    auto CouldBlessPet = [&](Pet* pet)
    {
        for (char const* blessing : kBlessings)
        {
            std::string const base(blessing);
            if (ai->HasMyAura(base, pet) || ai->HasMyAura("greater " + base, pet))
                return false;
        }
        for (char const* blessing : { "blessing of might", "blessing of kings" })
        {
            std::string const base(blessing);
            if (ai->GetAiObjectContext()->GetValue<uint32>("spell id", base)->Get() &&
                !ai->HasAura(base, pet) && !ai->HasAura("greater " + base, pet))
                return true;
        }
        return false;
    };
    for (std::list<Player*>* bucket : { &healers, &tanks, &others })
    {
        for (Player* member : *bucket)
        {
            Pet* pet = member->GetPet();
            if (!pet || !pet->IsInWorld() || !pet->IsAlive())
                continue;
            if (sServerFacade.getDistance2d(pet, bot) > 30.0f)
                continue;
            if (CouldBlessPet(pet) && sServerFacade.IsWithinLOSInMap(bot, pet))
                return pet;
        }
    }

    return nullptr;
}

bool BlessingOnPartyTrigger::IsActive()
{
    return FindBlessingCandidate(ai, bot, false) != nullptr;
}

bool GreaterBlessingOnPartyTrigger::IsActive()
{
    if (!bot->GetMap()->IsDungeon() && !bot->GetMap()->IsBattleGround())
        return false;

    Unit* target = FindBlessingCandidate(ai, bot, true);
    Player* targetPlayer = dynamic_cast<Player*>(target);
    return targetPlayer && IsInGroup_Helper(bot, targetPlayer);
}

bool NoPaladinAuraTrigger::IsActive()
{
    std::vector<std::string> altAuras;
    std::vector<std::string> haveAuras;
    altAuras.push_back("devotion aura");
    altAuras.push_back("retribution aura");
    altAuras.push_back("concentration aura");
    altAuras.push_back("sanctity aura");
    altAuras.push_back("shadow resistance aura");
    altAuras.push_back("fire resistance aura");
    altAuras.push_back("frost resistance aura");
    altAuras.push_back("crusader aura");

    for (auto aura : altAuras)
    {
        if (AI_VALUE2(uint32, "spell id", aura))
        {
            haveAuras.push_back(aura);
        }
    }

    if (haveAuras.empty())
    {
        return false;
    }

    bool hasAura = false;
    for (auto aura : haveAuras)
    {
        if (ai->HasMyAura(aura, bot))
        {
            hasAura = true;
            break;
        }
    }

    if (hasAura)
    {
        return false;
    }

    bool needAura = false;
    for (auto aura : haveAuras)
    {
        if (!ai->HasAura(aura, bot))
        {
            needAura = true;
            break;
        }
    }

    return needAura;
}

bool ChoiceAuraTrigger::IsActive()
{
    std::string const ordered = ai::OrderedAuraFor(ai);
    if (ordered.empty() || !ai->HasSpell(ordered))
        return false;
    Unit* target = GetTarget();
    return target && !ai->HasMyAura(ordered, bot);
}

bool HammerOfJusticeOnEnemyTrigger::IsActive()
{
    Unit* target = GetTarget();
    if (!target)
        return false;

    uint8 targetHP = AI_VALUE2(uint8, "health", GetTargetName());
    uint8 selfHP = AI_VALUE2(uint8, "health", "self target");
    uint8 selfMP = AI_VALUE2(uint8, "mana", "self target");
    bool isMoving = AI_VALUE2(bool, "moving", GetTargetName());

    if (isMoving && target->IsPlayer())
        return true;

    if (targetHP < 10)
        return true;

    if (selfHP < sPlayerbotAIConfig.lowHealth && selfMP > 10)
        return true;

    return false;
}

bool ConsecrationTrigger::IsActive()
{
    if (!ai->HasSpell("consecration"))
        return false;
    if (SpellNoCooldownTrigger::IsActive())
    {
        return AI_VALUE2(uint8, "mana", "self target") > sPlayerbotAIConfig.mediumMana;
    }

    return false;
}

bool ExorcismTrigger::IsActive()
{
    if (SpellNoCooldownTrigger::IsActive())
    {
        if (AI_VALUE2(uint8, "mana", "self target") > sPlayerbotAIConfig.mediumMana)
        {
            // Art of War makes Exorcism instant: always worth casting.
            // Otherwise Exorcism only affects undead/demon targets; core
            // rejects other types, so firing there wastes mana and the GCD.
            if (ai->HasAura("the art of war", bot))
                return true;

            if (Creature* target = dynamic_cast<Creature*>(GetTarget()))
            {
                uint32 type = target->GetCreatureType();
                return type == CREATURE_TYPE_UNDEAD || type == CREATURE_TYPE_DEMON;
            }
        }
    }

    return false;
}

namespace
{
bool ReadHolyMeleeWeaveAllowed(PlayerbotAI* ai, Player* bot, Unit* target)
{
    using namespace TortoiseBots;
    HolyMeleeWeaveInput in;
    in.enabled = sPlayerbotAIConfig.holyPaladinMeleeWeave;
    in.isHolyPaladin = bot->GetClass() == CLASS_PALADIN && ai->IsHeal(bot);
    Group* group = bot->GetGroup();
    in.inGroup = group && group->GetMembersCount() >= 2;
    in.hasTarget = target != nullptr;
    if (target)
    {
        in.targetAlive = sServerFacade.IsAlive(target);
        in.targetIsPlayer = target->IsPlayer();
        if (Creature* creature = ai->GetCreature(target->getObjectGuid()))
            in.targetIsRaidBoss = creature->IsWorldBoss();
        in.targetEngaged = target->IsInCombat();
    }
    AiObjectContext* context = ai->GetAiObjectContext();
    in.selfHealthPct = AI_VALUE2(uint8, "health", "self target");
    in.partyMemberToHealPct = AI_VALUE2(uint8, "health", "party member to heal");
    in.mediumHealthPct = static_cast<uint8_t>(sPlayerbotAIConfig.mediumHealth);
    return HolyMeleeWeaveAllowed(in);
}
} // namespace

bool CrusaderStrikeWithoutHolyStrikeTrigger::IsActive()
{
    if (TortoiseBots::PickHolyMeleeStrike(
            sPlayerbotAIConfig.holyPaladinMeleeWeave,
            ai->HasSpell("holy strike"),
            true) != TortoiseBots::HolyMeleeStrikePick::CrusaderStrikeFallback)
        return false;
    return CrusaderStrikeTrigger::IsActive();
}

bool HolyMeleeWeaveReachTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!ReadHolyMeleeWeaveAllowed(ai, bot, target))
        return false;
    return !bot->CanReachWithMeleeAutoAttack(target) || !bot->IsWithinLOSInMap(target, true);
}

bool HolyMeleeWeaveAttackTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!ReadHolyMeleeWeaveAllowed(ai, bot, target))
        return false;
    if (!bot->CanReachWithMeleeAutoAttack(target))
        return false;
    return bot->GetVictim() != target || !bot->HasUnitState(UNIT_STAT_MELEE_ATTACKING);
}
