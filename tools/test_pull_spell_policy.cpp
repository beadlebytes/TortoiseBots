// The pull spell's fixes from the R122 PullCastProbe read (ai/playerbot/policy/pull/PullSpellPolicy.h).
#include "../ai/playerbot/policy/pull/PullSpellPolicy.h"

#include <cstdlib>
#include <iostream>
#include <string>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

static int checks = 0;
#define CHECKC(x) do { CHECK(x); ++checks; } while (0)

// (a) In bear or cat form: the feral one, or a body pull without it. Off, out of form, or another spell: unchanged.
static void TestDruidFormPullSpell()
{
    CHECKC(DruidFormPullSpell(true, true, true, true) == FormPullSpell::Feral);
    CHECKC(DruidFormPullSpell(true, true, true, false) == FormPullSpell::Body);
    CHECKC(DruidFormPullSpell(true, true, false, true) == FormPullSpell::Keep);
    CHECKC(DruidFormPullSpell(true, false, true, true) == FormPullSpell::Keep); // already the feral one, or not faerie fire
    CHECKC(DruidFormPullSpell(false, true, true, true) == FormPullSpell::Keep);
    CHECKC(DruidFormPullSpell(false, true, true, false) == FormPullSpell::Keep);
}

// P-dr: the caster Faerie Fire rung passes only for a faerie fire pull, without the feral one, with the plain one.
static void TestDruidCasterPullRung()
{
    CHECKC(DruidCasterPullRung(true, true, false, true, true) == DruidCasterPullGate::Pass);
    CHECKC(DruidCasterPullRung(false, true, false, true, true) == DruidCasterPullGate::Off);
    CHECKC(DruidCasterPullRung(true, false, false, true, true) == DruidCasterPullGate::NotFaerieFire);
    CHECKC(DruidCasterPullRung(true, true, true, true, true) == DruidCasterPullGate::HasFeral);
    CHECKC(DruidCasterPullRung(true, true, false, false, true) == DruidCasterPullGate::NoPlain);
    CHECKC(std::string(DruidCasterPullGateName(DruidCasterPullGate::HasFeral)) == "knows faerie fire (feral)");
    // Mana for the cast and the shift back, else a walk-in; the other gates come first.
    CHECKC(DruidCasterPullRung(true, true, false, true, false) == DruidCasterPullGate::LowMana);
    CHECKC(DruidCasterPullRung(true, true, true, true, false) == DruidCasterPullGate::HasFeral);
    CHECKC(std::string(DruidCasterPullGateName(DruidCasterPullGate::LowMana)) == "low mana: walking in");
}

// (b) "Not checked" is not a spell result; the line waits 10 s and any fight drops it.
static void TestProbeLine()
{
    CHECKC(kPullCheckNone != 0);
    CHECKC(PullProbeLineFate(0, false, true, false) == ProbeLineFate::Wait);
    CHECKC(PullProbeLineFate(kPullProbeSettleMs - 1, false, true, false) == ProbeLineFate::Wait);
    CHECKC(PullProbeLineFate(kPullProbeSettleMs, false, true, false) == ProbeLineFate::Emit);
    CHECKC(PullProbeLineFate(3000, true, true, false) == ProbeLineFate::Drop);  // the bot is fighting
    CHECKC(PullProbeLineFate(3000, false, true, true) == ProbeLineFate::Drop);  // the target is
    CHECKC(PullProbeLineFate(3000, false, false, false) == ProbeLineFate::Drop); // the target died or left
    CHECKC(PullProbeLineFate(20000, true, true, false) == ProbeLineFate::Drop);
}

// (c) A "not yet" refusal holds up to 1.5 s, then the pull goes on as before; anything else never holds.
static void TestRetryHold()
{
    CHECKC(PullSpellRetryHold(true, true, 0));
    CHECKC(PullSpellRetryHold(true, true, kPullSpellRetryMs - 1));
    CHECKC(!PullSpellRetryHold(true, true, kPullSpellRetryMs));
    CHECKC(!PullSpellRetryHold(true, false, 0));
    CHECKC(!PullSpellRetryHold(false, true, 0));
}

int main()
{
    TestDruidFormPullSpell();
    TestDruidCasterPullRung();
    TestProbeLine();
    TestRetryHold();
    std::cout << "test_pull_spell_policy: " << checks << " checks passed\n";
    return 0;
}
