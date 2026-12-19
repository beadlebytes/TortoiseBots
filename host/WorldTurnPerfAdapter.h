#pragma once
// T5.0's zone sample (runtime/WorldTurnPerf.h, AiPlayerbot.BotPerfWorld): the core seams for the events inside a world
// bot turn. Header only (no new .cpp for the build to find); Module.cpp registers both. Every hook returns at once
// unless the calling thread is inside a world bot turn (WorldTurnPerf::InWorldTurn: the world thread, switch on).
#include "ScriptObjects.h"
#include "Player.h"
#include "Creature.h"
#include "Spell.h"
#include "Map.h"
#include "WorldSession.h"
#include "../runtime/WorldTurnPerf.h"
#include "../runtime/BotManager.h"
#include "../runtime/T5Audit.h"

#include <atomic>

namespace TortoiseBots {

// The window's event counts, written by the hooks inside world bot turns; BotManager reads and resets them with the
// line (world thread, outside the phase). T5-W W2 (race-hunt 11): atomics, as the turns run on several runners at
// ParallelWorldTurns 2.
struct WorldTurnEvents
{
    std::atomic<uint32_t> addCreature{0};
    std::atomic<uint32_t> addObject{0};
    std::atomic<uint32_t> tpFar{0};
    std::atomic<uint32_t> tpNearFar{0};
    void Reset()
    {
        addCreature.store(0, std::memory_order_relaxed);
        addObject.store(0, std::memory_order_relaxed);
        tpFar.store(0, std::memory_order_relaxed);
        tpNearFar.store(0, std::memory_order_relaxed);
    }
};

inline WorldTurnEvents& WorldTurnEventCounts()
{
    static WorldTurnEvents events;
    return events;
}

// Creature deaths on a continent whose killer is a bot (or a bot's pet). Not gated on InWorldTurn: a melee swing or a
// spell's damage lands in the Map update (map 0 and 1 on their own threads), never inside the bot's turn, so the
// gated count read 0 (R136: kills=0 with 726 loots and 173 deaths in the window, analyst 2026-12-19). Hence an atomic,
// and a bot is a player whose session is headless (WorldSession::IsHeadless: no registry read off the world thread).
inline std::atomic<uint32_t>& WorldBotKillCount()
{
    static std::atomic<uint32_t> kills{0};
    return kills;
}

class WorldTurnKillAdapter final : public UnitScript
{
public:
    WorldTurnKillAdapter() : UnitScript("tortoisebots_world_turn_kills", { UNITHOOK_ON_UNIT_DEATH }) {}

    void OnUnitDeath(Unit* unit, Unit* killer) override
    {
        if (!unit || !killer || !unit->ToCreature())
            return;
        Map* const map = unit->FindMap();
        if (!map || !map->IsContinent())
            return;
        Player* const owner = killer->GetCharmerOrOwnerPlayerOrPlayerItself();
        WorldSession const* const session = owner ? owner->GetSession() : nullptr;
        if (session && session->IsHeadless())
            WorldBotKillCount().fetch_add(1, std::memory_order_relaxed);
    }
};

// Casts executed inside a world bot turn that add a creature or a game object to the Map (Map::Add's proxy), and
// teleports started inside one: to another map, or on the same map past 533 yd.
class WorldTurnCastAdapter final : public PlayerScript
{
public:
    WorldTurnCastAdapter()
        : PlayerScript("tortoisebots_world_turn_casts", { PLAYERHOOK_ON_SPELL_CAST, PLAYERHOOK_ON_BEFORE_TELEPORT }) {}

    void OnSpellCast(Player* player, Spell* spell, bool /*skipCheck*/) override
    {
        if (!WorldTurnPerf::InWorldTurn() || !player || !spell || !spell->m_spellInfo)
            return;
        for (uint32 i = 0; i < MAX_EFFECT_INDEX; ++i)
        {
            uint32_t const add = WorldTurnPerf::MapAddOfEffect(spell->m_spellInfo->Effect[i]);
            if (add == 1)
                ++WorldTurnEventCounts().addCreature;
            else if (add == 2)
                ++WorldTurnEventCounts().addObject;
        }
    }

    void OnBeforeTeleport(Player* player, uint32 mapId, float x, float y, float /*z*/, float /*orientation*/) override
    {
        if (!WorldTurnPerf::InWorldTurn() || !player)
            return;
        if (mapId != player->GetMapId())
            ++WorldTurnEventCounts().tpFar;
        else
        {
            float const dx = x - player->GetPositionX();
            float const dy = y - player->GetPositionY();
            if (dx * dx + dy * dy > WorldTurnPerf::kInteriorFarYd * WorldTurnPerf::kInteriorFarYd)
                ++WorldTurnEventCounts().tpNearFar;
        }
    }
};

#ifdef TORTOISE_HOOK_TELEPORT_REQUEST
// T5-W W2 (race-hunt 2): the core asks before a teleport or a taxi flight starts; in a world turn of a parallel phase the
// turn's bot's far teleport, near teleport past R or into an unloaded grid, and taxi wait for its next (serial) turn
// (T5::AllowTeleport). Off a world turn every request goes ahead.
class WorldTurnTeleportGate final : public PlayerScript
{
public:
    WorldTurnTeleportGate()
        : PlayerScript("tortoisebots_world_turn_teleport_gate", { PLAYERHOOK_ON_TELEPORT_REQUEST, PLAYERHOOK_ON_TAXI_REQUEST }) {}

    bool OnTeleportRequest(Player* player, uint32 mapId, float x, float y, float /*z*/) override
    {
        return T5::AllowTeleport(player, mapId, x, y);
    }

    bool OnTaxiRequest(Player* player) override
    {
        return T5::AllowTaxi(player);
    }
};
#endif

} // namespace TortoiseBots
