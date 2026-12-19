#pragma once

#include <cstdint>

// T4 rule E (DB), the owner cache (planner-approved 2026-12-18): BotManager::GetOwnedCharacter answers a bot turn
// (IsBotOwnerOrGm: trade, guild, a queued command's auth) from rows the world thread cached (a bot's login, each
// RegisterOwnedCharacter, an off-phase lookup); in the parallel phase it never reads tortoise_bots_owned_character.
// One "owner cache" line a minute while the phase read it (BotManager::OnWorldUpdate).
namespace TortoiseBots
{
namespace OwnerCache
{
// True in the parallel phase when the character's owner row is not cached: an auth that needs it would read the DB.
// Asks a serial turn for the turn's bot and counts a miss. False off the phase (the lookup runs as before).
bool LookupWouldDefer(std::uint32_t characterGuidLow);
// The character's row is gone or stale (deleted, logged out): the next lookup off the phase reads it again.
void Forget(std::uint32_t characterGuidLow);
} // namespace OwnerCache
} // namespace TortoiseBots
