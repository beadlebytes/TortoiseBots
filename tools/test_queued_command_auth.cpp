// S1: a queued chat command's tier is checked again when it runs (ai/playerbot/policy/QueuedCommandAuthPolicy.h).
#include "../ai/playerbot/policy/QueuedCommandAuthPolicy.h"

#include <cstdlib>
#include <iostream>
#include <string>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai::QueuedCommandAuth;

static int checks = 0;
#define CHECKC(x) do { CHECK(x); ++checks; } while (0)

int main()
{
    Facts own; // the bot's own command (no sender)
    CHECKC(VerdictOf(own) == Verdict::Run && !NeedsAuth(own));

    Facts gone;
    gone.hasSender = true;
    CHECKC(VerdictOf(gone) == Verdict::SenderGone && !NeedsAuth(gone));

    // The bug: a non-owner's "/p queue sell <item>": "sell" is owner-or-GM, the sender is not authorized.
    Facts stranger;
    stranger.hasSender = stranger.senderFound = stranger.senderHuman = true;
    CHECKC(NeedsAuth(stranger));
    CHECKC(VerdictOf(stranger) == Verdict::Refused);

    // The owner's queued owner-only command still runs.
    Facts owner = stranger;
    owner.authorized = true;
    CHECKC(VerdictOf(owner) == Verdict::Run);

    // A stranger's tactical command runs without asking (no refusal message for a follow / attack).
    Facts tactical = stranger;
    tactical.tactical = true;
    CHECKC(!NeedsAuth(tactical) && VerdictOf(tactical) == Verdict::Run);

    // A bot sender (a run leader's order, a headless session) is not gated here.
    Facts bot;
    bot.hasSender = bot.senderFound = true;
    CHECKC(!NeedsAuth(bot) && VerdictOf(bot) == Verdict::Run);

    CHECKC(std::string(TierName(1)) == "owner or GM" && std::string(TierName(2)) == "GM only");
    std::cout << "test_queued_command_auth: " << checks << " checks passed\n";
    return 0;
}
