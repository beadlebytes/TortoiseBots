
#include "playerbot/playerbot.h"
#include "PriestActions.h"
#include "playerbot/strategy/values/HealerCoverage.h"
#include "playerbot/WandPolicy.h"
#include "playerbot/policy/heal/SoloShieldLinePolicy.h"
#include "host/ModuleLog.h"
#include "../../../../runtime/MapNoAssert.h"
#include <atomic>

using namespace ai;

// AiPlayerbot.PriestShieldSoloLog (default 0; SoloShieldLinePolicy.h). Read at most every 10 s, like
// MinimalMoveHopCutOn: FindConfigEntries, then mangosd.conf; no PlayerbotAIConfig member.
static bool PriestShieldSoloLogOn()
{
    // T4: atomics; a parallel bot turn may read and re-read them (a doubled re-read is harmless).
    static std::atomic<uint32> readAt{ 0 };
    static std::atomic<bool> on{ false };
    uint32 const now = WorldTimer::getMSTime();
    uint32 const last = readAt.load();
    if (last && WorldTimer::getMSTimeDiff(last, now) < 10000)
        return on.load();
    readAt.store(now ? now : 1);
    std::string value;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("PriestShieldSoloLog"))
        if (entry.first == "AiPlayerbot.PriestShieldSoloLog")
            value = entry.second;
    if (value.empty())
        value = sConfig.GetStringDefault("AiPlayerbot.PriestShieldSoloLog", "0");
    bool const next = !value.empty() && value != "0";
    if (next != on.exchange(next) || !last)
        TB_LOG_BASIC("TortoiseBots: run switch AiPlayerbot.PriestShieldSoloLog: %s", next ? "on" : "off");
    return next;
}

bool CastPowerWordShieldAction::Execute(Event& event)
{
    Player* const bot = ai->GetBot();
    bool const write = SoloShieldLine::ShouldWrite(PriestShieldSoloLogOn(), bot->GetGroup() != nullptr, bot->IsInCombat());
    bool const shieldUp = write && ai->HasAura("power word: shield", bot);
    bool const cast = CastBuffSpellAction::Execute(event);
    if (!write || !cast)
        return cast;

    SoloShieldLine::Line line;
    line.bot = bot->GetName();
    line.level = bot->GetLevel();
    line.hpPct = bot->GetHealthPercent();
    line.manaPct = bot->GetPowerPercent(POWER_MANA);
    line.mana = bot->GetPower(POWER_MANA);
    Unit::AttackerSet const& attackers = bot->GetAttackers();
    line.attackers = static_cast<uint32>(attackers.size());
    Unit* nearest = nullptr;
    float nearestYd = 0.0f;
    for (Unit* attacker : attackers)
    {
        if (!attacker || !attacker->IsInWorld() || !SameMapNoAssert(bot, attacker))
            continue;
        float const yd = bot->GetDistance(attacker);
        if (!nearest || yd < nearestYd)
        {
            nearest = attacker;
            nearestYd = yd;
        }
    }
    if (nearest)
    {
        line.attacker = std::string(nearest->GetName()) + "/" +
            (nearest->IsPlayer() ? std::string("player") : std::to_string(nearest->GetEntry()));
        line.attackerLevel = nearest->GetLevel();
        line.attackerYd = nearestYd;
    }
    Unit* const target = AI_VALUE(Unit*, "current target");
    if (target && target->IsInWorld())
        line.target = target->GetName();
    line.moving = bot->IsMoving();
    line.shieldUp = shieldUp;
    uint32 const now = WorldTimer::getMSTime();
    line.since = SoloShieldLine::SinceSeconds(soloLineMs, now);
    soloLineMs = now ? now : 1;
    line.actions = ai->LastActionNames();
    TB_LOG_BASIC("TortoiseBots: %s", SoloShieldLine::Format(line).c_str());
    return cast;
}

bool ai::PriestShadowformHealGateOpen(PlayerbotAI* ai, std::string const& spell, Unit* target)
{
    Player* bot = ai->GetBot();
    if (!ai->HasAura("shadowform", bot))
        return true;
    if (!target)
        return false;

    uint32 spellId = ai->GetAiObjectContext()->GetValue<uint32>("spell id", spell)->Get();
    SpellEntry const* spellInfo = spellId ? sServerFacade.LookupSpellInfo(spellId) : nullptr;
    if (!spellInfo)
        return false;

    SpellCastResult result = SPELL_CAST_OK;
    bool const castable = ai->CanCastSpell(spell, target, 0, nullptr, true, false, false, &result);
    SpellCastResult const formError = spellInfo->GetErrorAtShapeshiftedCast(bot->GetShapeshiftForm());
    bool const formOnly = !castable && result == formError && formError != SPELL_CAST_OK;
    FormHealProbe const probe = ClassifyFormHealProbe(castable, formOnly);

    bool blocked = false;
    if (spellInfo->PreventionType == SPELL_PREVENTION_TYPE_SILENCE &&
        (bot->GetUInt32Value(UNIT_FIELD_FLAGS) & UNIT_FLAG_SILENCED) != 0)
        blocked = true;
    if (ai->SpellGlobalCooldownRemainingMs() > 0)
        blocked = true;
    Spell* autoRepeat = bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL);
    if (autoRepeat && autoRepeat->m_spellInfo && autoRepeat->m_spellInfo->Category == WAND_SHOOT_CATEGORY &&
        bot->GetAttackTimer(RANGED_ATTACK) > 0)
        blocked = true;

    return ShadowformHealGateOpen(true, probe, blocked);
}

bool CastRenewOnPartyAction::isUseful()
{
    Unit* target = GetTarget();
    if (target && ShadowformOffhealYields(ai->HasAura("shadowform", ai->GetBot()),
        ai->ContainsStrategy(STRATEGY_TYPE_HEAL),
        target->GetHealthPercent() < sPlayerbotAIConfig.lowHealth,
        AnotherHealerCoversAlly(ai, target, HealReachLimit(ai))))
        return false;
    return PriestFormGatedHeal<CastRenewOnPartyActionBase>::isUseful();
}
