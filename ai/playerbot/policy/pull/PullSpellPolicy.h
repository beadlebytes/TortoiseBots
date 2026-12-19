#pragma once
// The pull spell's own fixes from the R122 PullCastProbe read (the analyst, 2026-12-18): pure decisions, no core types
// (tools/test_pull_spell_policy.cpp). PullStrategy and PullAction call them.
#include <cstdint>

namespace ai
{
    // (a) AiPlayerbot.PullFeralFormFaerieFire: a druid in bear or cat form cannot cast the plain Faerie Fire
    // (SPELL_FAILED_NOT_SHAPESHIFT, 61: x40 in R122, at 19-23 yd in sight), and the old swap to the feral one read the
    // druid's strategies, not its form. In form: Faerie Fire (Feral) when the druid has it, else walk in (reach pull).
    // Out of form, or off: the old choice.
    enum class FormPullSpell : std::uint8_t
    {
        Keep,  // the old choice stands
        Feral, // faerie fire (feral)
        Body,  // reach pull: no feral faerie fire to cast in form
    };

    inline FormPullSpell DruidFormPullSpell(bool on, bool plainFaerieFire, bool inBearOrCatForm, bool hasFeral)
    {
        if (!on || !plainFaerieFire || !inBearOrCatForm)
            return FormPullSpell::Keep;
        return hasFeral ? FormPullSpell::Feral : FormPullSpell::Body;
    }

    // P-dr, AiPlayerbot.PullDruidCasterFaerieFire: an engage-ladder rung (pull tactics §9, rung 1 for a druid). A
    // druid whose pull spell is Faerie Fire but who has no Faerie Fire (Feral) pulls in caster form: shift out of bear
    // or cat at the pull's start, cast the plain one from range, then the combat strategy's bear trigger shifts back.
    // Facts (turtle_world.spell_template, character_spell counts, 2026-12-18): 16857 Faerie Fire (Feral) spellLevel 25,
    // rangeIndex 4, known by 0 of 517 level-23 druids; 770 Faerie Fire spellLevel 18, rangeIndex 4, known by 517 of 517;
    // 770 has stance bit 0x40000000 and is refused in bear (SPELL_FAILED_NOT_SHAPESHIFT, 61); Bear Form 5487 level 10.
    // Gate first (a rung's skip reason), then the act.
    enum class DruidCasterPullGate : std::uint8_t
    {
        Pass,
        Off,           // switch off
        NotFaerieFire, // the druid's pull spell is something else (or a body order)
        HasFeral,      // knows Faerie Fire (Feral): the feral rung pulls
        NoPlain,       // does not know the plain Faerie Fire either
    };

    inline DruidCasterPullGate DruidCasterPullRung(bool on, bool plainFaerieFirePull, bool hasFeral, bool hasPlain)
    {
        if (!on)
            return DruidCasterPullGate::Off;
        if (!plainFaerieFirePull)
            return DruidCasterPullGate::NotFaerieFire;
        if (hasFeral)
            return DruidCasterPullGate::HasFeral;
        if (!hasPlain)
            return DruidCasterPullGate::NoPlain;
        return DruidCasterPullGate::Pass;
    }

    inline char const* DruidCasterPullGateName(DruidCasterPullGate gate)
    {
        switch (gate)
        {
            case DruidCasterPullGate::Pass: return "pass";
            case DruidCasterPullGate::Off: return "off";
            case DruidCasterPullGate::NotFaerieFire: return "not a faerie fire pull";
            case DruidCasterPullGate::HasFeral: return "knows faerie fire (feral)";
            case DruidCasterPullGate::NoPlain: return "no faerie fire";
        }
        return "?";
    }

    // (b) AiPlayerbot.PullCastProbe: the pull spell's check not run yet reads 255 (0 is SPELL_FAILED_AFFECTING_COMBAT,
    // so 70% of R122's lines read "check 0" when nothing was checked).
    constexpr std::uint32_t kPullCheckNone = 255;
    // ... and a pull's "no fight" line waits kPullProbeSettleMs: ~80% of R122's lines were followed by a fight within
    // seconds (the run leader's next pull), so a fight in that time drops the line.
    constexpr std::uint32_t kPullProbeSettleMs = 10000;

    enum class ProbeLineFate : std::uint8_t
    {
        Wait,
        Emit,
        Drop,
    };

    // targetLive: the pulled unit is still in the bot's map and alive (dead or gone: a fight came, or it left).
    inline ProbeLineFate PullProbeLineFate(std::uint32_t ageMs, bool botInCombat, bool targetLive, bool targetInCombat)
    {
        if (botInCombat || !targetLive || targetInCombat)
            return ProbeLineFate::Drop;
        return ageMs >= kPullProbeSettleMs ? ProbeLineFate::Emit : ProbeLineFate::Wait;
    }

    // (c) AiPlayerbot.PullSpellRetry: a paladin's pull casts its seal (the pre-action) and checks Judgement on the same
    // tick; the seal's instant cast is still open until the next spell update, so the check reads
    // SPELL_FAILED_SPELL_IN_PROGRESS (97: x39 in R122) and the pull waited out its 15 s window. Judgement (20271) is off
    // the global cooldown in Turtle's spell data; the seals are on it (1.5 s). A refusal that only says "not yet" (in
    // progress, not ready), or a seal pre-action whose aura is not up yet, holds the pull and checks again next tick, up
    // to kPullSpellRetryMs from the first such hold; then the pull goes on as before.
    constexpr std::uint32_t kPullSpellRetryMs = 1500;

    inline bool PullSpellRetryHold(bool on, bool notYet, std::uint32_t heldMs)
    {
        return on && notYet && heldMs < kPullSpellRetryMs;
    }
}
