#pragma once

// TEMPORARY: the melee flank probe's core-facing calls (MeleeFlankProbe.h says what it counts and when it goes:
// remove once 2 rounds show the share, telemetry register row 15). Every call returns at once with
// AiPlayerbot.MeleeFlankProbe 0.

#include <cstdint>

class Player;
class Unit;
class SpellEntry;
class WorldSession;
class WorldPacket;

namespace TortoiseBots
{
namespace MeleeFlankProbe
{

// AiPlayerbot.MeleeFlankProbe, read once at load.
bool On();

// World thread, a pool bot's due turn: what it is this turn (a dungeon-run melee non-tank, tank, or neither).
void MarkMember(Player* bot, bool heldByRun, bool tank, bool melee);

// The packet hook (any thread; the map thread that sends the swing): SMSG_ATTACKERSTATEUPDATE to a bot's session.
void OnAttackState(WorldSession* session, WorldPacket const& packet);

// PlayerbotAI::CastSpell: a cast the core accepted, or refused as not behind.
void NoteCast(Player* bot, Unit* target, SpellEntry const* spell, bool castOk, bool refusedNotBehind);

// PlayerbotAI::CanCastSpell: a from-behind spell the probe refused as not behind.
void NoteBehindProbeRefused(Player* bot, SpellEntry const* spell);

// RearFlankAction::Execute: the bot stepped to the flank.
void NoteRearFlank(Player* bot);

// World thread, each bot update pass: one "melee flank:" line per class every 10 min.
void MaybeLogSummary(std::uint32_t nowMs);

} // namespace MeleeFlankProbe
} // namespace TortoiseBots
