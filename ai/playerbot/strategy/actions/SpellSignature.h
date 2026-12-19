#pragma once
// C1, the per-bot spell epoch (planner 2026-12-18; symptom of: per-bot facts frozen at action creation). Action
// objects live as long as the bot (NamedObjectContext keeps them), and Qualify runs once per qualified name, so a
// spell id or range read at creation stayed whatever it was then: a rank learned since never cast, a spell unknown
// then (id 0) never possible, a pet spell read before the pet knew it never used, a ranged weapon swap never seen.
// Instead of hooking every event that changes them, an action keeps this signature of the bot's spell facts and reads
// its spell again when it differs: the bot's level, its spellbook's size, its free talent points, its ranged weapon,
// and its pet and the pet's spellbook. A few loads a use; no timer, no event hook, no PlayerbotAI member.
#include <cstdint>

class Player;

namespace ai
{
std::uint64_t BotSpellSignature(Player* bot);
}
