#pragma once
// S1 (roadmap "Security before multiplayer"; symptom of: authorization checked at queue time only). HandleCommand's
// tier check reads a chat line's first word, so "/p queue <owner-only command>" passed as "queue" (tactical) and the
// queued command ran later unchecked. A queued command is checked again when it runs (PlayerbotAI::HandleCommands),
// against its sender looked up again by guid.
#include <cstdint>

namespace ai {
namespace QueuedCommandAuth {

enum class Verdict : uint8_t
{
    Run,        // no sender (the bot's own), a bot sender, a tactical command, or an authorized sender
    SenderGone, // the sender logged out before it ran ("chat command dropped: sender gone")
    Refused     // the sender lacks the command's tier ("chat command refused: <tier>")
};

struct Facts
{
    bool hasSender = false;   // the command was queued with a sender
    bool senderFound = false; // ... who is still online
    bool senderHuman = false; // ... a real player (not the bot itself, not a headless bot session)
    bool tactical = false;    // the command's tier is Tactical
    bool authorized = false;  // CheckBotCommandAuth for the sender (asked only when it matters)
};

inline Verdict VerdictOf(Facts const& f)
{
    if (!f.hasSender)
        return Verdict::Run;
    if (!f.senderFound)
        return Verdict::SenderGone;
    if (!f.senderHuman || f.tactical || f.authorized)
        return Verdict::Run;
    return Verdict::Refused;
}

// Whether CheckBotCommandAuth has to be asked (it tells the sender on a refusal, so ask only when it decides).
inline bool NeedsAuth(Facts const& f)
{
    return f.hasSender && f.senderFound && f.senderHuman && !f.tactical;
}

// PlayerbotAI::BotCommandAuthTier's names, for the refusal line.
inline char const* TierName(uint8_t tier)
{
    switch (tier)
    {
        case 0: return "tactical";
        case 1: return "owner or GM";
        case 2: return "GM only";
        default: return "?";
    }
}

} // namespace QueuedCommandAuth
} // namespace ai
