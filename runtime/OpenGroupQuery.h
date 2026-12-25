#pragma once
// What the bot AI asks about the open-world pairs (AiPlayerbot.OpenGroupQuest, OpenGroupService.h). Any thread; one atomic
// read while there is no pair.

#include <cstdint>

class Player;

namespace TortoiseBots
{

// One of a real pair, from just before the party is made until just after it is gone, or a helper at an event
// (EventHelpService.h) as long as it is claimed.
bool InOpenGroup(uint32_t guidLow);

// While the count is not 0, InOpenGroup looks at the claims. For the services that make the parties.
void CountOpenGroup(int change);

// In a party that makes it stronger? A pair of free bots does not count: it stays away from elites like a bot alone.
bool HasStrongParty(::Player const* bot);

} // namespace TortoiseBots
