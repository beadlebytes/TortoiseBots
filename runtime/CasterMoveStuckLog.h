#pragma once
// TEMPORARY, log only: the calls of AiPlayerbot.CasterMoveStuckLog (ai/playerbot/policy/combat/CasterMoveStuckPolicy.h
// says what is counted and when it goes). Every call returns at once with the setting 0. Any thread: a bot's turn may run
// beside other bots' turns, so the state is kept here behind locks, by the bot's guid.
#include <cstdint>
#include <string>

class Player;
class PlayerbotAI;
class Spell;
class WorldPacket;

namespace TortoiseBots {
namespace CasterMoveStuckLog {

// The end of a bot's turn, after its engine ran.
void Turn(PlayerbotAI* ai);
// The module gave the bot a core chase (MotionMaster::MoveChase); action: who did.
void NoteChase(Player* bot, std::string const& action);
void NoteJump(Player* bot);
void NoteKnockback(Player* bot);
// The bot began to flee to a group member. Other flee steps leave their time in "last movement".
void NoteFlee(Player* bot);
// A spell with a cast time was refused because the bot moves. A wish may ask several times.
void NoteRefused(Player* bot);
// The core accepted this cast.
void NoteCast(Player* bot, Spell* spell);
// SMSG_CAST_RESULT: the core ended, cancelled or refused a cast.
void NoteCastResult(Player* bot, WorldPacket const& packet);
// The module cancelled the bot's spell.
void NoteCut(Player* bot, std::uint32_t spellId);
// World thread, every five minutes: the totals of the bots with even or odd ids; empty with the setting 0.
std::string TakeLine(std::uint32_t sec, bool odd);

} // namespace CasterMoveStuckLog
} // namespace TortoiseBots
