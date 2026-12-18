#pragma once

// T4.1: the spell list's two lookups (spell -> skill line, vendor-stocked items), built once and read-only after.
// They were ListSpellsAction's and SetCraftAction's lazy static members: filled on the first turn that listed spells (the
// vendor read a synchronous world-DB query, the T4.0 audit's "db ListSpellsAction.cpp:66") and written on every read
// (operator[] on a spell with no skill line inserted a null). Now one function-local const static (C++11 init is
// thread-safe), warmed at load by WarmSpellListCaches(), so no turn builds it or writes it.

#include <cstdint>

struct SkillLineAbilityEntry;

namespace ai
{
// The skill line of a spell, or null. Never inserts.
SkillLineAbilityEntry const* SkillLineForSpell(std::uint32_t spellId);
// A vendor sells the item with no stock limit (npc_vendor maxcount = 0).
bool IsVendorStockItem(std::uint32_t itemId);
// Builds both at load (BotHostAdapter::OnStartup) and logs their sizes.
void WarmSpellListCaches();
}
