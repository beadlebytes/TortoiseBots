#include "MountValues.h"
#include "runtime/T4ParallelAudit.h"
#include "MountManager.hpp"
#include "playerbot/ChatHelper.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "BudgetValues.h"
#include "SharedValueContext.h"
#include "playerbot/policy/travel/MountShopPolicy.h"
#include "playerbot/policy/travel/LowLevelMountPolicy.h"
#include "playerbot/policy/travel/LowLevelMountKeys.h"
#include "Config/Config.h"
#include "Spells/SpellMgr.h"
#include "host/ModuleLog.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "Database/SQLStorages.h"
#include "SharedDefines.h"
#include "playerbot/RandomBotFacade.h"
#include "../../../runtime/PlayerbotAIStorage.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

using namespace ai;

uint32 MountValue::GetSpeed(uint32 spellId)
{
    const SpellEntry* const spellInfo = sSpellTemplate.LookupEntry<SpellEntry>(spellId);

    if (!spellInfo)
        return 0;

    switch (spellInfo->Id) //Aura's hard coded in spell.cpp
    {
    case 783:  // travel form
    case 2645: // ghost wolf
        return 39;
    case 26656: //Black AQ mount
        return 99;
    }

    bool isMount = false;
    for (int i = 0; i < 3; i++)
    {
        if (spellInfo->EffectApplyAuraName[i] == SPELL_AURA_MOUNTED)
        {
            isMount = true;
            break;
        }
    }

    if(!isMount)
        return 0;


    uint32 effect = SPELL_AURA_MOD_INCREASE_MOUNTED_SPEED;

    if (isMount)
    {
        for (int i = 0; i < 3; i++)
        {
            if (spellInfo->EffectApplyAuraName[i] == effect)
            {
                return spellInfo->EffectBasePoints[i];
            }
        }
    }

    return 0;
}

// Mirror of the core dynamic-speed rule for mount auras
// (HandleAuraModIncreaseMountedSpeed): SPELL_CUSTOM_MOUNT_SPEED_100 -> 100,
// SPELL_CUSTOM_IGNORE_RIDING_SKILL_MOUNT_SPEED -> static DBC speed, else the
// rider ladder below. Uses the bot's live skill/level; called on the world
// thread from selection/speed values only.
uint32 MountValue::GetDynamicMountSpeed(uint32 spellId, Player* bot)
{
    if (!bot)
        return 0;
    return GetDynamicMountSpeed(spellId, GetRiderMountSpeed(bot));
}

uint32 MountValue::GetRiderMountSpeed(Player* bot)
{
    if (!bot)
        return 0;
    switch (bot->GetSkillValue(SKILL_RIDING))
    {
    case 75:
        return 60;
    case 150:
        return 100;
    case 0:
        // Core applies ceil(level/2) on the uint level: integer division
        // truncates first, so ceil is a no-op (19 -> 9, 39 -> 19).
        return bot->GetLevel() / 2;
    default:
        // Core unmounts here (default branch); report unusable so selection
        // skips the mount instead of looping cast->unmount.
        return 0;
    }
}

uint32 MountValue::GetDynamicMountSpeed(uint32 spellId, uint32 riderSpeed)
{
    SpellEntry const* spellInfo = sSpellTemplate.LookupEntry<SpellEntry>(spellId);
    if (!spellInfo)
        return 0;
    if (spellInfo->Custom & SPELL_CUSTOM_MOUNT_SPEED_100)
        return 100;
    if (spellInfo->Custom & SPELL_CUSTOM_IGNORE_RIDING_SKILL_MOUNT_SPEED)
        return GetSpeed(spellId);
    return riderSpeed;
}

bool MountValue::IsMountSpell(uint32 spellId)
{
    // Travel form and ghost wolf are not mount auras but bots use them as
    // their mount before riding (GetSpeed hardcodes their 39%).
    if (spellId == 783 || spellId == 2645)
        return true;
    SpellEntry const* spellInfo = sSpellTemplate.LookupEntry<SpellEntry>(spellId);
    if (!spellInfo)
        return false;
    // Core definition (HandleAuraModIncreaseMountedSpeed ~3895): the mount
    // aura sits in effect 0. Static speed is never consulted, so 0-speed
    // mounts (30174 Swift Riding Turtle) still count.
    if (spellInfo->EffectApplyAuraName[0] == SPELL_AURA_MOUNTED)
        return true;
    // Legacy fallback: mounts GetSpeed already recognised before the
    // aura-based check (Black Qiraji Battle Tank 26656, whose effect 0 is a
    // dummy dispatching to 25863/26655 via the SpellEffects script, or a
    // mount aura outside effect 0). Keeps them in the mount list and out of
    // vendor/trash logic.
    return GetSpeed(spellId) != 0;
}

uint32 MountValue::GetSpeedFor(Player* bot) const
{
    if (!bot)
        return GetSpeed(spellId);
    return GetSpeedFor(bot, GetRiderMountSpeed(bot));
}

uint32 MountValue::GetSpeedFor(Player* bot, uint32 riderSpeed) const
{
    if (!bot)
        return GetSpeed(spellId);
    SpellEntry const* spellInfo = sSpellTemplate.LookupEntry<SpellEntry>(spellId);
    if (!spellInfo)
        return 0;
    // Hardcoded non-mount forms keep their static speeds (travel form,
    // ghost wolf, AQ mount above); only real mount-aura spells scale.
    bool isMountAura = false;
    for (int i = 0; i < 3; i++)
        if (spellInfo->EffectApplyAuraName[i] == SPELL_AURA_MOUNTED)
            isMountAura = true;
    if (!isMountAura)
        return GetSpeed(spellId);
    return GetDynamicMountSpeed(spellId, riderSpeed);
}

uint32 MountValue::GetMountSpell(uint32 itemId)
{
    // Tortoise collection mounts use a generic item spell (46499) and keep the
    // actual mount spell in the core-owned collection_mount table. Consult
    // that authoritative mapping before falling back to classic item spells.
    if (std::optional<uint32> collectionSpell = sMountMgr.GetMountSpellId(itemId))
        return *collectionSpell;

    const ItemPrototype* proto = sObjectMgr.GetItemPrototype(itemId);

    if (!proto)
        return 0;

    for (int j = 0; j < MAX_ITEM_PROTO_SPELLS; j++)
    {
        if (IsMountSpell(proto->Spells[j].SpellId))
            return proto->Spells[j].SpellId;
    }

    return 0;
}

std::vector<std::pair<uint32, uint32>> const& ai::CollectionMounts()
{
    T4_STATIC_INIT("static MountValues.cpp:181");
    static std::vector<std::pair<uint32, uint32>> mounts;
    static bool loaded = false;
    if (loaded)
        return mounts;

    loaded = true;
    T4_GUARD("db MountValues.cpp:187");
    std::unique_ptr<QueryResult> result(WorldDatabase.Query("SELECT itemId, spellId FROM collection_mount"));
    if (!result)
        return mounts;

    do
    {
        Field* fields = result->Fetch();
        mounts.emplace_back(fields[0].GetUInt32(), fields[1].GetUInt32());
    } while (result->NextRow());

    return mounts;
}

namespace
{
    // spellId -> itemId for the collection mounts, built once. A learned
    // shop mount is only a spell, so this is how it is recognised.
    std::unordered_map<uint32, uint32> const& CollectionItemBySpell()
    {
        T4_STATIC_INIT("static MountValues.cpp:206");
        static std::unordered_map<uint32, uint32> itemBySpell;
        static bool built = false;
        if (!built)
        {
            built = true;
            for (auto const& [itemId, spellId] : CollectionMounts())
                itemBySpell.emplace(spellId, itemId);
        }
        return itemBySpell;
    }

    // Collection mounts that drop from loot (raid and dungeon bosses, rare
    // drops), read once. Pool bots never raid, so a Naxxramas spider on a
    // level 45 pool bot looks wrong (RandomBotShopMounts = 1 allows them).
    std::unordered_set<uint32> const& LootMountItems()
    {
        T4_STATIC_INIT("static MountValues.cpp:222");
        static std::unordered_set<uint32> items;
        static bool built = false;
        if (!built)
        {
            built = true;
            // One pass over each loot table. The first form of this query asked, for every
            // collection mount, whether a loot row with that item exists; the loot tables are
            // keyed by entry, not item, so each of those questions read a whole table. It ran
            // on the world thread in the first bot turn that needed a mount: one 23-second
            // freeze about 80 s after every server start (profile of 2026-12-14). Same result
            // set: the collection mounts that appear in any of the three loot tables.
            T4_GUARD("db MountValues.cpp:233");
            std::unique_ptr<QueryResult> result(WorldDatabase.Query(
                "SELECT l.item FROM creature_loot_template l JOIN collection_mount c ON c.itemId = l.item "
                "UNION "
                "SELECT l.item FROM gameobject_loot_template l JOIN collection_mount c ON c.itemId = l.item "
                "UNION "
                "SELECT l.item FROM reference_loot_template l JOIN collection_mount c ON c.itemId = l.item"));
            if (result)
            {
                do
                    items.insert(result->Fetch()[0].GetUInt32());
                while (result->NextRow());
            }
        }
        return items;
    }

    // Random pool bots and hired companions are gated. Player alts
    // (record.random = false) are never gated.
    bool IsRacialMountGated(Player* bot)
    {
        PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
        return ai && sRandomBotFacade.IsRandomBot(bot);
    }

    // Written by ReloadLowLevelMountKeys (world thread), read by bot turns on any thread. Share 0 costs one atomic
    // read and no lock.
    std::atomic<uint32> s_lowLevelMountShare{0};
    std::mutex s_lowLevelMountLock;
    std::vector<LowLevelMountPolicy::Entry> s_lowLevelMounts; // T4: locked (s_lowLevelMountLock)
    std::string s_lowLevelMountText;                          // T4: locked (s_lowLevelMountLock)
    bool s_lowLevelMountRead = false;                         // T4: locked (s_lowLevelMountLock)

    // aiplayerbot.conf first, then mangosd.conf.
    std::string ReadMountSetting(char const* shortKey, std::string const& defaultValue)
    {
        std::string const fullKey = std::string("AiPlayerbot.") + shortKey;
        std::string value;
        bool found = false;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(shortKey))
        {
            if (entry.first == fullKey)
            {
                value = entry.second;
                found = true;
            }
        }
        return found ? value : sConfig.GetStringDefault(fullKey.c_str(), defaultValue.c_str());
    }

    // Why a listed item can not be used, or null. Below 40 a mount must be as slow as the turtle: one with its own
    // speed ignores the rider's skill.
    char const* LowLevelMountRefusal(uint32 itemId, uint32 spellId)
    {
        if (!spellId || !MountValue::IsMountSpell(spellId) ||
            !SpellMgr::IsSpellValid(sSpellTemplate.LookupEntry<SpellEntry>(spellId), nullptr, false))
            return "no mount";
        if (LootMountItems().count(itemId))
            return "loot drop";
        constexpr uint32 probeSpeed = 9;
        if (MountValue::GetDynamicMountSpeed(spellId, probeSpeed) != probeSpeed)
            return "own speed";
        return nullptr;
    }
}

void ai::LoadMountData()
{
    CollectionItemBySpell();
    LootMountItems();
}

void ai::ReloadLowLevelMountKeys()
{
    long const parsed = std::atol(ReadMountSetting("LowLevelMountShare",
        std::to_string(LowLevelMountPolicy::DefaultShare)).c_str());
    uint32 const share = uint32(std::clamp<long>(parsed, 0, 100));
    std::string const text = ReadMountSetting("LowLevelMountList", LowLevelMountPolicy::DefaultList);

    std::lock_guard<std::mutex> guard(s_lowLevelMountLock);
    if (s_lowLevelMountRead && share == s_lowLevelMountShare.load(std::memory_order_relaxed) &&
        text == s_lowLevelMountText)
        return;

    uint32 bad = 0;
    std::string dropped;
    std::vector<LowLevelMountPolicy::Entry> valid;
    for (LowLevelMountPolicy::Entry entry : LowLevelMountPolicy::ParseList(text, &bad))
    {
        entry.spellId = MountValue::GetMountSpell(entry.itemId);
        if (char const* reason = LowLevelMountRefusal(entry.itemId, entry.spellId))
        {
            dropped += (dropped.empty() ? "" : ", ") + std::to_string(entry.itemId) + " (" + reason + ")";
            continue;
        }
        valid.push_back(entry);
    }
    s_lowLevelMountRead = true;
    s_lowLevelMountText = text;
    s_lowLevelMounts.swap(valid);
    s_lowLevelMountShare.store(share, std::memory_order_release);
    TB_LOG_BASIC("TortoiseBots: LOWLEVELMOUNT settings share=%u mounts=%u unreadable=%u dropped=%s", share,
        uint32(s_lowLevelMounts.size()), bad, dropped.empty() ? "-" : dropped.c_str());
}

uint32 MountValue::GetLowLevelMountSpell(Player* bot)
{
    uint32 const share = s_lowLevelMountShare.load(std::memory_order_acquire);
    if (!share || !bot || bot->GetLevel() >= LowLevelMountPolicy::EndLevel || !IsRacialMountGated(bot))
        return 0;
    std::lock_guard<std::mutex> guard(s_lowLevelMountLock);
    LowLevelMountPolicy::Entry const* entry =
        LowLevelMountPolicy::PickFor(s_lowLevelMounts, bot->GetGUIDLow(), bot->GetLevel(), share);
    return entry ? entry->spellId : 0;
}

bool MountValue::LogsMounting(Player* bot)
{
    return s_lowLevelMountShare.load(std::memory_order_relaxed) && bot && IsRacialMountGated(bot);
}

uint32 MountValue::GetMountItem(uint32 spellId)
{
    auto itr = CollectionItemBySpell().find(spellId);
    if (itr != CollectionItemBySpell().end())
        return itr->second;
    return 0;
}

uint32 MountValue::GetItemId() const
{
    if (proto)
        return proto->ItemId;
    return GetMountItem(spellId);
}

bool MountValue::IsAllowedFor(Player* bot) const
{
    // Player alts and non-gated bots keep every mount.
    if (!IsRacialMountGated(bot) || sPlayerbotAIConfig.randomBotShopMounts)
        return true;

    // Swift Riding Turtle (spell 30174) stays for 18-39 and as fallback.
    if (spellId == MountShopPolicy::TurtleMountSpell)
        return true;

    // LowLevelMountShare: this bot's own listed mount, below 40 only. Share 0 = never.
    if (spellId && spellId == GetLowLevelMountSpell(bot))
        return true;

    ItemPrototype const* itemProto = proto;
    if (!itemProto)
    {
        auto itr = CollectionItemBySpell().find(spellId);
        if (itr != CollectionItemBySpell().end())
            itemProto = sObjectMgr.GetItemPrototype(itr->second);
    }

    // Spell-only mounts (class mounts, forms, donor spells) have no item to classify.
    if (!itemProto)
        return true;

    if (LootMountItems().count(itemProto->ItemId))
        return false;

    // Strict own-race racial vendor mount check
    return MountShopPolicy::IsRacialMountAllowed(bot->GetRace(), bot->GetLevel(), itemProto->ItemId);
}

bool MountValue::IsValidLocation(Player* bot)
{
    const SpellEntry* const spellInfo = sSpellTemplate.LookupEntry<SpellEntry>(spellId);

    if (!spellInfo)
        return false;

    bool isAQ40Mounted = false;

    switch (spellInfo->Id)
    {
    case 25863:    // spell used by ingame item for Black Qiraji mount (legendary reward)
    case 26655:    // spells also related to Black Qiraji mount but use/trigger unknown
    case 26656:
    case 31700:
        if (bot->GetMapId() == 531)
            isAQ40Mounted = true;
        break;
    case 25953:    // spells of the 4 regular AQ40 mounts
    case 26054:
    case 26055:
    case 26056:
        if (bot->GetMapId() == 531)
        {
            isAQ40Mounted = true;
            break;
        }
        else
            return false; //SPELL_FAILED_NOT_HERE;
    default:
        break;
    }

    // Ignore map check if spell have AreaId. AreaId already checked and this prevent special mount spells
    MapEntry const* mapEntry = sMapStorage.LookupEntry<MapEntry>(bot->GetMapId());
    if (bot->GetTypeId() == TYPEID_PLAYER &&
        !isAQ40Mounted &&   // [-ZERO] && !m_spellInfo->AreaId)
        (!mapEntry || !mapEntry->IsMountAllowed()))
    {
        return false;  //SPELL_FAILED_NO_MOUNTS_ALLOWED;
    }

    if (bot->GetAreaId() == 35)
        return false; //SPELL_FAILED_NO_MOUNTS_ALLOWED;

    return true;
}

uint32 CurrentMountSpeedValue::Calculate()
{
    Unit* unit = AI_VALUE(Unit*, getQualifier());

    if (!unit)
        return 0;

    uint32 mountSpeed = 0;
    // Mount, mounted-speed, and shapeshift auras: travel form 783 / ghost
    // wolf 2645 ride on SPELL_AURA_MOD_SHAPESHIFT, not SPELL_AURA_MOUNTED.
    // Without this the value reports 0 while shifted and Mount() cancels
    // the form, stops, and recasts it every tick.
    static const AuraType kMountAuraTypes[] = { SPELL_AURA_MOUNTED, SPELL_AURA_MOD_INCREASE_MOUNTED_SPEED, SPELL_AURA_MOD_SHAPESHIFT };
    Player* speedBot = (unit->GetTypeId() == TYPEID_PLAYER) ? static_cast<Player*>(unit) : nullptr;
    uint32 riderSpeed = speedBot ? MountValue::GetRiderMountSpeed(speedBot) : 0;
    for (uint32 t = 0; t < sizeof(kMountAuraTypes) / sizeof(kMountAuraTypes[0]); ++t)
    {
        Unit::AuraList const& auras = unit->GetAurasByType(kMountAuraTypes[t]);

        if (auras.empty())
            continue;

        for (Unit::AuraList::const_iterator i = auras.begin(); i != auras.end(); i++)
        {
            Aura* aura = *i;
            if (!aura)
                continue;

            SpellEntry const* auraSpell = aura->GetSpellProto();
            if (!auraSpell)
                continue;
            // Only known mounts/forms report speed; any other buff sharing
            // these types falls back to cheap static speed (0 for non-mounts).
            uint32 auraSpeed = (speedBot && MountValue::IsMountSpell(auraSpell->Id))
                ? MountValue(auraSpell->Id).GetSpeedFor(speedBot, riderSpeed)
                : MountValue::GetSpeed(auraSpell->Id);

            if (auraSpeed < mountSpeed)
                continue;

            mountSpeed = auraSpeed;
        }
    }

    return mountSpeed;
}

std::vector<MountValue> FullMountListValue::Calculate()
{
    std::vector<MountValue> mounts;

    for (uint32 id = 0; id < sItemStorage.GetMaxEntry(); ++id)
    {
        ItemPrototype const* pProto = sItemStorage.LookupEntry<ItemPrototype>(id);
        if (!pProto)
            continue;

        if (!MountValue::GetMountSpell(pProto->ItemId))
            continue;

        mounts.push_back(MountValue(pProto));

        GAI_VALUE2(std::list<int32>, "item vendor list", pProto->ItemId);
    }

    for (uint32 id = 0; id < sSpellTemplate.GetMaxEntry(); ++id)
    {
        SpellEntry const* spellInfo = sSpellTemplate.LookupEntry<SpellEntry>(id);
        if (!spellInfo)
            continue;

        if (!MountValue::IsMountSpell(spellInfo->Id))
            continue;

        mounts.push_back(MountValue(spellInfo->Id));
    }

    return mounts;
}

std::vector<MountValue> MountListValue::Calculate()
{
    std::vector<MountValue> mounts;

    for (auto& mount : AI_VALUE2(std::list<Item*>, "inventory items", "mount"))
    {
        MountValue value(mount);
        if (value.IsAllowedFor(bot))
            mounts.push_back(value);
    }

    for (PlayerSpellMap::iterator itr = bot->GetSpellMap().begin(); itr != bot->GetSpellMap().end(); ++itr)
        if (itr->second.state != PLAYERSPELL_REMOVED && !itr->second.disabled && !IsPassiveSpell(itr->first))
            if (MountValue::IsMountSpell(itr->first))
            {
                MountValue value(itr->first);
                if (value.IsAllowedFor(bot))
                    mounts.push_back(value);
            }

    return mounts;
}

uint32 MaxMountSpeedValue::Calculate()
{
    std::vector<MountValue> mounts = AI_VALUE(std::vector<MountValue>, "mount list");

    uint32 maxSpeed = 0;
    uint32 riderSpeed = MountValue::GetRiderMountSpeed(bot);

    for (auto& mount : mounts)
        maxSpeed = std::max(maxSpeed, mount.GetSpeedFor(bot, riderSpeed));

    return maxSpeed;
}

std::string MountListValue::Format()
{
    std::ostringstream out; out << "{";
    uint32 riderSpeed = MountValue::GetRiderMountSpeed(bot);
    for (auto& mount : this->Calculate())
    {
        std::string speed = std::to_string(mount.GetSpeedFor(bot, riderSpeed) + 1) + "%";
        out << (mount.IsItem() ? "(item)" : "(spell)") << chat->formatSpell(mount.GetSpellId()) << "(" << speed << "),";
    }
    out << "}";
    return out.str();
}

uint32 MountSkillTypeValue::Calculate()
{
    switch (bot->GetRace())
    {
    case RACE_HUMAN:
        return SKILL_RIDING_HORSE;
    case RACE_ORC:
        return SKILL_RIDING_WOLF;
        break;
    case RACE_NIGHTELF:
        return SKILL_RIDING_TIGER;
        break;
    case RACE_DWARF:
        return SKILL_RIDING_RAM;
        break;
    case RACE_TROLL:
        return SKILL_RIDING_RAPTOR;
        break;
    case RACE_GNOME:
        return SKILL_RIDING_MECHANOSTRIDER;
        break;
    case RACE_UNDEAD:
        return SKILL_RIDING_UNDEAD_HORSE;
        break;
    case RACE_TAUREN:
        return SKILL_RIDING_KODO;
        break;
    default:
        return SKILL_RIDING;
        break;
    }
}

std::vector<int32> AvailableMountVendors::Calculate()
{
    std::vector<int32> mountVendors;
    std::vector<MountValue> const& mountList = GAI_VALUE_REF(std::vector<MountValue>, "full mount list");

    for (auto const& mount : mountList)
    {
        if (!mount.IsItem())
            continue;

        uint32 itemId = mount.GetItemProto()->ItemId;

        ItemUsage usage = AI_VALUE2_LAZY(ItemUsage, "item usage", itemId);

        if (usage != ItemUsage::ITEM_USAGE_EQUIP)
            continue;

        for (auto& vendor : GAI_VALUE2(std::list<int32>, "item vendor list", itemId))
            if(std::find(mountVendors.begin(), mountVendors.end(), vendor) == mountVendors.end())
                mountVendors.push_back(vendor);
    }

    return mountVendors;
}

bool CanTrainMountValue::Calculate()
{
    if (bot->GetSkill(AI_VALUE(uint32, "mount skilltype"), true, true) >= bot->GetSkill(AI_VALUE(uint32, "mount skilltype"), true, true, true))
        return false;

    if (AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::mount) < AI_VALUE2(uint32, "total money needed for", (uint32)NeedMoneyFor::mount))
        return false;

    return true;
}

bool CanBuyMountValue::Calculate()
{
    uint8 minRidingLevel = 40;
    if (bot->GetLevel() < minRidingLevel)
        return false;

    if (!AI_VALUE(bool, "can buy"))
        return false;

    if (AI_VALUE2(uint32, "money needed for", (uint32)NeedMoneyFor::mount) == 0)
        return false;

    if (AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::mount) < AI_VALUE2(uint32, "total money needed for", (uint32)NeedMoneyFor::mount))
        return false;

    return true;
}
