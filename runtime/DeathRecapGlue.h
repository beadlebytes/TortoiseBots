#pragma once

// H0b: the death recap's core-facing calls (DeathRecapPolicy.h says what it counts and when it goes: telemetry
// register row 28). Every call returns at once with AiPlayerbot.DeathRecap 0.

#include "DeathRecapPolicy.h"

#include <cstdint>
#include <string>

class Player;
class WorldSession;
class WorldPacket;

namespace TortoiseBots
{
namespace DeathRecap
{

// AiPlayerbot.DeathRecap, read once at load.
bool On();

// World thread, a pool bot's due turn: whether a dungeon run holds it (only those bots are counted).
void MarkMember(Player* bot, bool heldByRun);

// The packet hook (any thread: the map thread that sends the combat log): the four combat-log opcodes to a bot.
void OnPacket(WorldSession* session, WorldPacket const& packet);

// World thread, the run's death line of `bot` (dead): "death recap: <bot> <role> step N: ..." ("" with the switch
// off); the log is used up. `note` (optional) gets the death for the wipe line.
std::string RecapLine(Player* bot, char const* role, std::uint32_t step, DeathNote* note);

} // namespace DeathRecap
} // namespace TortoiseBots
