// H0b: the death recap (DeathRecapPolicy.h). Temporary: telemetry register row 28 says when it goes.

#include "DeathRecapGlue.h"

#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../host/ModuleLog.h"

#include "Config/Config.h"
#include "Creature.h"
#include "Log.h"
#include "Map.h"
#include "ObjectMgr.h"
#include "Opcodes.h"
#include "Player.h"
#include "Timer.h"
#include "Unit.h"
#include "WorldPacket.h"
#include "WorldSession.h"

#include <atomic>
#include <cstdlib>
#include <memory>
#include <string>

namespace TortoiseBots
{
namespace DeathRecap
{
namespace
{
Store& Logs()
{
    static Store store;
    return store;
}

// Run marks by character guid low (written on the world thread, read by the packet hook): 1 held by a dungeon run.
constexpr std::size_t kMarkSlots = std::size_t(1) << 20;

std::atomic<std::uint8_t>* Marks()
{
    static std::unique_ptr<std::atomic<std::uint8_t>[]> marks{new std::atomic<std::uint8_t>[kMarkSlots]()};
    return marks.get();
}

bool Marked(std::uint32_t guidLow)
{
    return guidLow < kMarkSlots && Marks()[guidLow].load(std::memory_order_relaxed) != 0;
}
} // namespace

bool On()
{
    static bool const on = []
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("DeathRecap"))
            if (entry.first == "AiPlayerbot.DeathRecap")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.DeathRecap", "0");
        bool const v = !value.empty() && std::atoi(value.c_str()) != 0;
        sLog.outString("TortoiseBots: run switch AiPlayerbot.DeathRecap: %s (temporary, read at load: what hit a "
            "dungeon-run bot in its last 10 s, one \"death recap:\" line per death, deaths and top sources on the "
            "\"run wipe:\" line)", v ? "on" : "off");
        return v;
    }();
    return on;
}

void MarkMember(Player* bot, bool heldByRun)
{
    if (!On() || !bot)
        return;
    std::uint32_t const low = bot->GetGUIDLow();
    if (low >= kMarkSlots)
        return;
    std::uint8_t const was = Marks()[low].exchange(heldByRun ? 1 : 0, std::memory_order_relaxed);
    if (was && !heldByRun)
        Logs().Drop(low); // out of the run: its counts go
}

void OnPacket(WorldSession* session, WorldPacket const& packet)
{
    std::uint16_t const opcode = packet.GetOpcode();
    if (opcode != SMSG_SPELLNONMELEEDAMAGELOG && opcode != SMSG_ATTACKERSTATEUPDATE &&
        opcode != SMSG_PERIODICAURALOG && opcode != SMSG_SPELLHEALLOG)
        return;
    if (!On() || !session)
        return;
    // Sent synchronously by the combat code on the sender's map thread (RaidBossDiagnostics::ObservePacket's note):
    // the recipient is a bot in that map, whose guid is that thread's to read.
    Player* const me = session->GetPlayer();
    if (!me || !Marked(me->GetGUIDLow()))
        return;
    std::uint8_t const* const data = packet.contents();
    std::size_t const size = packet.size();
    Event const e = opcode == SMSG_SPELLNONMELEEDAMAGELOG ? ParseSpellDamage(data, size)
        : opcode == SMSG_ATTACKERSTATEUPDATE              ? ParseMelee(data, size)
        : opcode == SMSG_PERIODICAURALOG                  ? ParsePeriodic(data, size)
                                                          : ParseHeal(data, size);
    // Only the victim's own copy (the broadcast reaches every bot near the fight).
    if (e.kind == Event::None || e.victim != me->GetObjectGuid().GetRawValue())
        return;
    Logs().Add(me->GetGUIDLow(), e, WorldTimer::getMSTime());
}

std::string RecapLine(Player* bot, char const* role, std::uint32_t step, DeathNote* note)
{
    if (!On() || !bot)
        return std::string();
    Recap const r = Logs().Take(bot->GetGUIDLow());
    Map* const map = bot->FindMap();
    auto const nameOf = [&](std::uint64_t raw) -> SourceName
    {
        SourceName n;
        n.name = "?";
        n.targetAtDeath = "dead";
        ObjectGuid const guid(raw);
        Unit* unit = nullptr;
        if (map)
        {
            if (guid.IsPlayer())
                unit = map->GetPlayer(guid);
            else
                unit = map->GetAnyTypeCreature(guid);
        }
        if (unit)
            n.name = unit->GetName();
        if (guid.IsCreatureOrPet())
        {
            n.entry = guid.GetEntry();
            if (!unit)
                if (CreatureInfo const* info = sObjectMgr.GetCreatureTemplate(n.entry))
                    n.name = info->name;
        }
        if (unit && unit->IsAlive())
        {
            Unit* const victim = unit->GetVictim();
            n.targetAtDeath = victim ? victim->GetName() : "none";
        }
        return n;
    };
    if (note)
    {
        note->bot = bot->GetName();
        note->atMs = WorldTimer::getMSTime();
        note->sources.clear();
        for (Hit const& h : r.top)
        {
            SourceName const n = nameOf(h.source);
            note->sources.emplace_back(n.name + " " + std::to_string(n.entry) + " " + SpellText(h.spell), h.total);
        }
    }
    return "TortoiseBots: death recap: " + std::string(bot->GetName()) + " " + role + " step " + std::to_string(step) +
        ": " + RecapText(r, nameOf);
}

} // namespace DeathRecap
} // namespace TortoiseBots
