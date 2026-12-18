
#include "playerbot/playerbot.h"
#include "runtime/T4ParallelAudit.h"
#include "LootRollAction.h"
#include "../../policy/loot/LootHistoryPolicy.h"
#include "../../policy/loot/LootRollPolicy.h"
#include "../../policy/loot/LootSpecPriorityPolicy.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/RandomItemMgr.h"
#include "playerbot/strategy/values/LootValues.h"
#include "playerbot/strategy/ItemVisitors.h"
#include "playerbot/LootObjectStack.h"
#include "playerbot/policy/quest/QuestLogPolicy.h"
#include "../../../runtime/policy/provision/GatherToolPolicy.h"
#include "../../../runtime/HireLifecycle.h"
#include "../../../runtime/policy/hire/HireLootPolicy.h"
#include "../../../../runtime/AltBotService.h"
#include "../../../../runtime/AltBotPolicy.h"
#include "playerbot/GroupMembers.h"
#include "Group/Group.h"
#include "Maps/Map.h"
#include "Objects/Item.h"
using namespace ai;

static_assert(static_cast<uint8>(ItemUsage::ITEM_USAGE_NONE) == 0, "ItemUsage::ITEM_USAGE_NONE drifted from LootRollPolicy");
static_assert(static_cast<uint8>(ItemUsage::ITEM_USAGE_AH) == 9, "ItemUsage::ITEM_USAGE_AH drifted from LootRollPolicy");
static_assert(static_cast<uint8>(ItemUsage::ITEM_USAGE_BROKEN_AH) == 10, "ItemUsage::ITEM_USAGE_BROKEN_AH drifted from LootRollPolicy");
static_assert(static_cast<uint8>(ItemUsage::ITEM_USAGE_VENDOR) == 12, "ItemUsage::ITEM_USAGE_VENDOR drifted from LootRollPolicy");

namespace
{
    std::string RollVoteName(RollVote vote)
    {
        switch (vote)
        {
        case ROLL_NEED:
            return "need";
        case ROLL_GREED:
            return "greed";
        case ROLL_DISENCHANT:
            return "disenchant";
        default:
            return "pass";
        }
    }

    void LogLootRoll(PlayerbotAI* ai, ItemQualifier& itemQualifier, RollVote vote, std::string const& reason)
    {
        ItemPrototype const* proto = itemQualifier.GetProto();
        std::string itemName = proto ? proto->Name1 : "unknown item";
        std::string info2 = RollVoteName(vote) + ":" + std::to_string(itemQualifier.GetId()) + ":" + reason;
        if (sPlayerbotAIConfig.hasLog("bot_events.csv"))
            sPlayerbotAIConfig.logEvent(ai, "LootRoll", itemName, info2);

        Player* bot = ai->GetBot();
        Group* group = bot ? bot->GetGroup() : nullptr;
        if (!group)
            return;

        std::string timestamp = sPlayerbotAIConfig.GetTimestampStr() + "+00";
        std::string botName = bot->GetName();
        auto sanitize = [](std::string& field)
        {
            for (char& c : field)
                if (c == '|' || c == '\r' || c == '\n')
                    c = ' ';
        };
        sanitize(botName);
        sanitize(itemName);
        sanitize(info2);
        size_t fixedBytes = 9 + timestamp.size() + 1 + botName.size() + 1 + 8 + 1 + 1 + 3;
        ai::LootHistoryPolicy::FitLootRollWireLine(info2, itemName, fixedBytes);
        std::string wireLine = "TBM:LOOT|" + timestamp + "|" + botName + "|LootRoll|" + info2 + "|" + itemName + "|||";

        for (Group::MemberSlot const& slot : group->GetMemberSlots())
        {
            Player* member = ObjectAccessor::FindPlayer(slot.guid);
            T4_GUARD_PLAYER("player LootRollAction.cpp:76", member);
            if (!member || member == bot || !member->IsInWorld() || !ai->IsRealPlayer(member))
                continue;
            member->SendAddonMessage("TBM", wireLine);
        }
    }

    ai::ItemStatSummary SummarizeItemStats(ItemPrototype const* proto, int32 randomPropertyId)
    {
        ai::ItemStatSummary summary;
        if (!proto)
            return summary;

        for (uint32 j = 0; j < MAX_ITEM_PROTO_STATS; ++j)
        {
            uint32 statType = proto->ItemStat[j].ItemStatType;
            int32 val = proto->ItemStat[j].ItemStatValue;
            if (val <= 0)
                continue;

            switch (statType)
            {
            case ITEM_MOD_AGILITY:
                summary.agility += val;
                break;
            case ITEM_MOD_STRENGTH:
                summary.strength += val;
                break;
            case ITEM_MOD_INTELLECT:
            case ITEM_MOD_SPIRIT:
                summary.spell += val;
                break;
            case ITEM_MOD_STAMINA:
                summary.stamina += val;
                break;
            default:
                break;
            }
        }

        if (proto->Block > 0)
            summary.tank += proto->Block;

        for (const auto& spellData : proto->Spells)
        {
            if (!spellData.SpellId)
                continue;
            if (!(spellData.SpellTrigger == ITEM_SPELLTRIGGER_ON_EQUIP ||
                  (!proto->IsWeapon() && proto->InventoryType != INVTYPE_HOLDABLE &&
                   (spellData.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE || spellData.SpellTrigger == ITEM_SPELLTRIGGER_CHANCE_ON_HIT))))
                continue;

            SpellEntry const* spellproto = sSpellTemplate.LookupEntry<SpellEntry>(spellData.SpellId);
            if (!spellproto)
                continue;

            for (uint8 j = 0; j < MAX_EFFECT_INDEX; ++j)
            {
                if (spellproto->Effect[j] != SPELL_EFFECT_APPLY_AURA || spellproto->EffectBasePoints[j] < 0)
                    continue;

                uint32 points = spellproto->EffectBasePoints[j] + 1;
                uint32 auraName = spellproto->EffectApplyAuraName[j];

                if (auraName == SPELL_AURA_MOD_DAMAGE_DONE ||
                    auraName == SPELL_AURA_MOD_HEALING_DONE ||
                    auraName == SPELL_AURA_MOD_SPELL_HIT_CHANCE ||
                    auraName == SPELL_AURA_MOD_SPELL_CRIT_CHANCE ||
                    auraName == SPELL_AURA_MOD_SPELL_CRIT_CHANCE_SCHOOL ||
                    auraName == SPELL_AURA_MOD_TARGET_RESISTANCE)
                {
                    summary.spell += points;
                }
                else if (auraName == SPELL_AURA_MOD_SHIELD_BLOCKVALUE ||
                         auraName == SPELL_AURA_MOD_PARRY_PERCENT ||
                         auraName == SPELL_AURA_MOD_DODGE_PERCENT ||
                         auraName == SPELL_AURA_MOD_BLOCK_PERCENT)
                {
                    summary.tank += points;
                }
            }
        }

        if (randomPropertyId)
        {
            if (ItemRandomPropertiesEntry const* randProp = sItemRandomPropertiesStore.LookupEntry(abs(randomPropertyId)))
            {
                for (uint32 i = PROP_ENCHANTMENT_SLOT_0; i < PROP_ENCHANTMENT_SLOT_0 + 3; ++i)
                {
                    uint32 enchantId = randProp->enchant_id[i - PROP_ENCHANTMENT_SLOT_0];
                    if (!enchantId)
                        continue;
                    if (SpellItemEnchantmentEntry const* pEnchant = sSpellItemEnchantmentStore.LookupEntry(enchantId))
                    {
                        for (int s = 0; s < 3; ++s)
                        {
                            if (pEnchant->type[s] == 5) // Stat
                            {
                                uint32 statMod = pEnchant->spellid[s];
                                int32 amount = pEnchant->amount[s];
                                if (statMod == ITEM_MOD_AGILITY) summary.agility += amount;
                                else if (statMod == ITEM_MOD_STRENGTH) summary.strength += amount;
                                else if (statMod == ITEM_MOD_INTELLECT || statMod == ITEM_MOD_SPIRIT) summary.spell += amount;
                                else if (statMod == ITEM_MOD_STAMINA) summary.stamina += amount;
                            }
                        }
                    }
                }
            }
        }

        return summary;
    }
}

bool LootStartRollAction::Execute(Event& event)
{
    WorldPacket p(event.GetPacket()); //WorldPacket packet for CMSG_LOOT_ROLL, (8+4+1)
    ObjectGuid creatureGuid;
    uint32 itemSlot;
    uint32 itemId;
    uint32 randomSuffix;
    int32 randomPropertyId;
    uint32 timeout;

    p.rpos(0); //reset packet pointer
    p >> creatureGuid; //creature guid what we're looting
    p >> itemSlot; // the itemEntryId for the item that shall be rolled for
    p >> itemId; // the itemEntryId for the item that shall be rolled for
    p >> randomSuffix; // randomSuffix
    p >> randomPropertyId; // item random property ID
    p >> timeout;  // the countdown time to choose "need" or "greed"

    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");

    if (!bot->GetGroup())
        return false;

    // One packet is sent per item, so remember exactly this slot. The old
    // code walked every loot slot through Loot::GetRollForSlot and found
    // nothing, and bailed out entirely once the creature was known - which
    // would have dropped the second item of any corpse anyway.
    bool known = false;
    auto range = lootRolls.equal_range(creatureGuid);
    for (auto itr = range.first; itr != range.second; ++itr)
    {
        if (itr->second == itemSlot)
        {
            known = true;
            break;
        }
    }

    // Prune vote sightings for rolls that already resolved (#967): match the
    // exact (guid, slot) pair against the pre-insert state, so a stale entry
    // for this same pair (same mob respawned, same slot rolling again) can
    // never demote the fresh roll. Runs BEFORE the insert for that reason.
    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
    for (auto itr = seenVotes.begin(); itr != seenVotes.end();)
    {
        bool alive = false;
        auto range = lootRolls.equal_range(std::get<0>(itr->first));
        for (auto roll = range.first; roll != range.second; ++roll)
        {
            if (roll->second == std::get<1>(itr->first))
            {
                alive = true;
                break;
            }
        }
        if (!alive)
            itr = seenVotes.erase(itr);
        else
            ++itr;
    }
    SET_AI_VALUE(LootVoteMap, "seen need rolls", seenVotes);

    if (!known)
        lootRolls.insert({ creatureGuid, itemSlot });

    ActiveRolls::CleanUp(bot, lootRolls);

    SET_AI_VALUE(LootRollMap, "active rolls", lootRolls);

    return false;
}

bool LootVoteAction::Execute(Event& event)
{
    WorldPacket p(event.GetPacket()); //WorldPacket packet for SMSG_LOOT_ROLL, (8+4+8+4+4+4+1+1)
    ObjectGuid lootGuid;
    uint32 itemSlot;
    ObjectGuid voterGuid;
    uint32 itemId;
    p.rpos(0); //reset packet pointer
    p >> lootGuid; //creature guid what we're looting
    p >> itemSlot; // the loot slot rolled for
    p >> voterGuid; // who voted
    p >> itemId; // the itemEntryId voted on
    p.read_skip<uint32>(); // randomSuffix, unused
    uint32 randomPropertyId = 0;
    p >> randomPropertyId;
    uint8 rollNumber = 0;
    p >> rollNumber;
    uint8 rollType = ROLL_PASS;
    p >> rollType;

    // Core wire format (Group::CountRollVote): a live vote is (number 0,
    // type 0) for NEED, (128, 2) for GREED, (128, 128) for PASS. Anything
    // else carries a real roll number and is a post-resolution echo
    // (CountTheRoll) - the roll is already decided, ignore it.
    if (ai::LootVoteIsEcho(rollNumber, rollType))
        return false;
    ai::LootRollVote liveVote = ai::LootWireVote(rollNumber, rollType);

    if (voterGuid == bot->getObjectGuid())
        return false;

    Player* voter = sObjectMgr.GetPlayer(voterGuid);
    if (!voter || !ai->IsRealPlayer(voter))
        return false;

    // Only while the bot is still holding this roll: late duplicates and
    // echoes for an already-voted slot never land.
    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");
    bool active = false;
    auto range = lootRolls.equal_range(lootGuid);
    for (auto roll = range.first; roll != range.second; ++roll)
    {
        if (roll->second == itemSlot)
        {
            active = true;
            break;
        }
    }
    if (!active)
        return false;

    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
    seenVotes[{ lootGuid, itemSlot, voterGuid }] = (uint8)liveVote;
    SET_AI_VALUE(LootVoteMap, "seen need rolls", seenVotes);

    return true;
}

bool RollAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    std::string text = event.GetParam();

    if (text.empty())
    {
        ai->TellPlayerNoFacing(requester, "Please give a roll type or item. See " + ChatHelper::formatValue("help", "action:roll", "roll help") + " for more information.");
        return false;
    }

    ItemIds ids = ChatHelper::parseItems(text);

    std::string type = "auto";
    if (ids.empty())
        type = text;
    else
        type = text.substr(0, text.find(" "));

    if (type == "emote")
    {
        std::vector<std::string> args = ChatHelper::splitString(text, " ");

        if (args.size() == 2)
            args = { args[0], "1", args[1] };
        if (args.size() == 1)
            args = { args[0], "1", "100" };

        for (char& d : args[1]) //Check if itemId contains only numbers
            if (!isdigit(d))
                return false;

        for (char& d : args[2]) //Check if itemId contains only numbers
            if (!isdigit(d))
                return false;

        WorldPacket data(MSG_RANDOM_ROLL);
        data << stoi(args[1]);
        data << stoi(args[2]);
        bot->GetSession()->HandleRandomRollOpcode(data);

        return true;
    }

    bool rollFeedback = AI_VALUE2(bool, "manual bool", "roll feedback");

    if (type == "feedback")
    {
        rollFeedback = !rollFeedback;

        if (!rollFeedback)
            ai->TellPlayerNoFacing(requester, "Roll feedback disabled.");
        else
            ai->TellPlayerNoFacing(requester, "Roll feedback enabled.");

        SET_AI_VALUE2(bool, "manual bool", "roll feedback", rollFeedback);

        return true;
    }

    if (!bot->GetGroup())
        return false;

    if (AI_VALUE(LootRollMap, "active rolls").empty())
        return false;

    if (AI_VALUE(uint8, "bag space") >= 100)
        return false;

    if (type != "need" && type != "greed" && type != "pass" && type != "auto")
    {
        ai->TellPlayerNoFacing(requester, "Please give a correct roll type. need, greed, pass or auto. See " + ChatHelper::formatValue("help", "action:roll", "roll help") + " for more information.");
        return false;
    }

    RollVote vote = ROLL_NOT_VALID;

    if (type.find("need") == 0)
        vote = ROLL_NEED;
    else if (type.find("greed") == 0)
        vote = ROLL_GREED;
    else if (type.find("pass") == 0)
        vote = ROLL_PASS;

    uint32 rolledItems = 0;

    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");

    for (auto roll : lootRolls)
    {
        ItemQualifier itemQualifier = GetRollItem(roll.first, roll.second);

        if (!itemQualifier.GetId())
            continue;

        if (!ids.empty() && ids.find(itemQualifier.GetId()) == ids.end())
            continue;

        RollVote doVote = vote;
        if (doVote == ROLL_NOT_VALID) //Auto
        {
            rolledItems += RollWithEtiquette(roll.first, roll.second);
            continue;
        }
        else
        {
            std::string orderReason = std::string("ordered by ") + (requester ? requester->GetName() : "?");
            if (!StoreLootAction::IsLootAllowed(itemQualifier, PlayerbotAIStorage::Instance().GetAI(bot)))
                orderReason += " (can not be looted)";
            LogLootRoll(ai, itemQualifier, doVote, orderReason);
        }

        rolledItems += RollOnItemInSlot(doVote, roll.first, roll.second);
    }

    return rolledItems;
}

ItemQualifier RollAction::GetRollItem(ObjectGuid lootGuid, uint32 slot)
{
    if (Loot* loot = sLootMgr.GetLoot(bot, lootGuid))
        if (LootItem* item = loot->LootItemInSlot(slot, bot->GetGUIDLow()))
            return ItemQualifier(item);

    // The core keeps active roll state private; do not infer an item or vote.
    return ItemQualifier();
}

RollVote RollAction::CalculateRollVote(ItemQualifier& itemQualifier, RollVote* finalVote, std::string* reasonOut, bool log)
{
    ItemUsage usage = AI_VALUE2(ItemUsage, "item usage", itemQualifier.GetQualifier());

    RollVote needVote = ROLL_PASS;
    switch (usage)
    {
    case ItemUsage::ITEM_USAGE_EQUIP:
    case ItemUsage::ITEM_USAGE_GUILD_TASK:
    case ItemUsage::ITEM_USAGE_FORCE_NEED:
        needVote = ROLL_NEED;
        break;
    case ItemUsage::ITEM_USAGE_SKILL:
    case ItemUsage::ITEM_USAGE_USE:
    case ItemUsage::ITEM_USAGE_AH:
    case ItemUsage::ITEM_USAGE_BROKEN_AH:
    case ItemUsage::ITEM_USAGE_VENDOR:
    case ItemUsage::ITEM_USAGE_FORCE_GREED:
        needVote = ROLL_GREED;
        break;
    case ItemUsage::ITEM_USAGE_DISENCHANT:
        needVote = ROLL_GREED;
        break;
    }

    // Gear the bot will wear once it levels up is still an upgrade for it.
    bool const futureUpgrade = needVote != ROLL_NEED && usage != ItemUsage::ITEM_USAGE_FORCE_GREED &&
        ItemUsageValue::IsFutureUpgrade(itemQualifier, bot, ai);
    if (futureUpgrade)
        needVote = ROLL_NEED;

    // special case for bad equip
    if (usage == ItemUsage::ITEM_USAGE_BAD_EQUIP)
    {
        bool shouldEquipBadItems = sPlayerbotAIConfig.rollBadItemsWithPlayer || !ai->HasRealPlayerMaster();
        if (shouldEquipBadItems)
            needVote = ROLL_NEED;
        else
            needVote = ROLL_GREED;
    }
    Group* group = bot->GetGroup();
    Map* map = bot->GetMap();
    const ItemPrototype* itemProto = itemQualifier.GetProto();
    bool sharedLoot = group && (group->GetLootMethod() == GROUP_LOOT || group->GetLootMethod() == NEED_BEFORE_GREED);
    bool groupLootContext = sharedLoot || (map && (map->IsDungeon() || map->IsRaid()));
    uint32 specId = sRandomItemMgr.GetPlayerSpecId(bot, ai);
    if (!specId)
        specId = sRandomItemMgr.GetFallbackSpecId(bot->GetClass());

    if (usage != ItemUsage::ITEM_USAGE_FORCE_NEED &&
        itemProto && itemProto->Class == ITEM_CLASS_ARMOR &&
        groupLootContext &&
        !sRandomItemMgr.ShouldEquipArmorForSpec(bot->GetClass(), specId, itemProto))
    {
        needVote = ROLL_GREED;
    }
    // Issue #189 Phase 2: roll weapons the same way the bot would wear them.
    if (usage != ItemUsage::ITEM_USAGE_FORCE_NEED &&
        itemProto && itemProto->Class == ITEM_CLASS_WEAPON &&
        groupLootContext &&
        !sRandomItemMgr.ShouldEquipWeaponForSpec(bot, bot->GetClass(), specId, itemProto, bot->CanDualWield()))
    {
        needVote = ROLL_GREED;
    }

    // Donor-parity vote gates (mod-playerbots LootRollAction::Execute,
    // CanBotUseToken, RollUniqueCheck; E08). All three apply only to the
    // plain auto vote: an explicit FORCE_NEED / FORCE_GREED from the
    // player (or the bad-equip rule above) is a direct order and wins.
    // Pool bots only for recipe/token (no competing player rolls against
    // them); the duplicate-unique demotion applies to every bot because
    // the core refuses a second unique copy anyway.
    bool poolRoll = !ai->HasRealPlayerMaster();
    if (itemProto && usage != ItemUsage::ITEM_USAGE_FORCE_NEED &&
        usage != ItemUsage::ITEM_USAGE_FORCE_GREED)
    {
        Group* rollGroup = bot->GetGroup();
        if (rollGroup && !ai::LootMethodTakesRolls((int)rollGroup->GetLootMethod()))
        {
            std::string lootMethodReason = "because the group's loot method takes no rolls.";
            if (finalVote)
                *finalVote = ROLL_PASS;
            if (reasonOut)
                *reasonOut = lootMethodReason;
            if (log)
                LogLootRoll(ai, itemQualifier, ROLL_PASS, lootMethodReason);
            return ROLL_PASS;
        }

        // Recipe gate: SKILL usage on a recipe is already the learned-state
        // verdict (ItemUsageValue: known recipes fall to KEEP/NONE, unknown
        // + usable ones read SKILL) - NEED it when learnable, PASS a
        // soulbound one it cannot use, GREED a tradeable one for the AH.
        if (poolRoll && itemProto->Class == ITEM_CLASS_RECIPE)
        {
            bool canLearn = usage == ItemUsage::ITEM_USAGE_SKILL;
            if (usage == ItemUsage::ITEM_USAGE_SKILL || usage == ItemUsage::ITEM_USAGE_KEEP ||
                usage == ItemUsage::ITEM_USAGE_NONE)
            {
                ai::LootRollVote recipeVote = ai::RecipeRollVote(canLearn,
                    itemProto->Bonding == BIND_WHEN_PICKED_UP);
                needVote = recipeVote == ai::LootRollVote::Need ? ROLL_NEED :
                    recipeVote == ai::LootRollVote::Greed ? ROLL_GREED : ROLL_PASS;
            }
        }
        // Class-token gate: epic junk-class tokens are NEEDed only by a
        // class in their AllowableClass mask (donor CanBotUseToken; empty
        // mask is unrestricted).
        else if (poolRoll && itemProto->Class == ITEM_CLASS_JUNK &&
            itemProto->Quality == ITEM_QUALITY_EPIC)
        {
            needVote = ai::TokenUsableByClass(itemProto->AllowableClass, bot->GetClassMask()) ?
                ROLL_NEED : ROLL_GREED;
        }

        // Duplicate-unique gate (donor RollUniqueCheck at the default
        // NEED-becomes-GREED level): a UNIQUE_EQUIPPED item already worn,
        // or a stack already at MaxCount, cannot be looted again.
        if (needVote == ROLL_NEED && itemProto->MaxCount > 0 &&
            bot->GetItemCount(itemProto->ItemId, false) >= itemProto->MaxCount)
            needVote = ROLL_GREED;
        if (needVote == ROLL_NEED && (itemProto->Flags & ITEM_FLAG_UNIQUE_EQUIPPED))
        {
            bool equipped = false;
            for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
                if (Item* worn = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                    if (worn->GetProto()->ItemId == itemProto->ItemId)
                    {
                        equipped = true;
                        break;
                    }
            if (equipped && ai::UniqueCopyOwned(true, true, 1, 1))
                needVote = ROLL_GREED;
        }
    }


    bool canLoot = StoreLootAction::IsLootAllowed(itemQualifier, PlayerbotAIStorage::Instance().GetAI(bot));

    std::string reason = "because it can not be looted.";
    if (canLoot)
        reason = futureUpgrade && itemQualifier.GetProto() ?
            "as a future upgrade (requires level " + std::to_string(itemQualifier.GetProto()->RequiredLevel) + ")." :
            ItemUsageValue::ReasonForNeed(usage, itemQualifier, 1, bot);

    if (AI_VALUE2(bool, "manual bool", "roll feedback"))
    {
        std::string voteName = "Passing";
        if (needVote == ROLL_GREED)
            voteName = "Rolling greed";
        else if (needVote == ROLL_NEED)
            voteName = "Rolling need";
        else if (needVote == ROLL_DISENCHANT)
            voteName = "Rolling disenchant";

        ai->TellPlayerNoFacing(ai->GetMaster(), voteName + " on " + ChatHelper::formatItem(itemQualifier) + " " + reason);
    }

    // Issue #872: an autonomous alt rolls Greed or Pass, never Need (C).
    if (needVote == ROLL_NEED &&
        TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetObjectGuid()))
        needVote = ROLL_GREED;

    RollVote decision = canLoot ? needVote : ROLL_PASS;
    if (finalVote)
        *finalVote = decision;
    if (reasonOut)
        *reasonOut = reason;
    if (log)
        LogLootRoll(ai, itemQualifier, decision, reason);

    return decision;
}

bool RollAction::RollOnItemInSlot(RollVote vote, ObjectGuid lootGuid, uint32 slot)
{
    Group* group = bot->GetGroup();
    if (!group)
        return false;

    if (vote != ROLL_NEED && vote != ROLL_GREED && vote != ROLL_PASS)
        vote = ROLL_PASS;

    // Same entry point the client uses via CMSG_LOOT_ROLL. The core checks
    // eligibility and resolves the roll once everyone has voted.
    if (!group->CountRollVote(bot, lootGuid, slot, vote))
        return false;

    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");

    ActiveRolls::CleanUp(bot, lootRolls, lootGuid, slot);

    SET_AI_VALUE(LootRollMap, "active rolls", lootRolls);

    // The bot voted: its decision for this slot is final, so drop the vote
    // sightings with it. A later roll on the same pair starts untainted.
    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
    for (auto itr = seenVotes.begin(); itr != seenVotes.end();)
    {
        if (std::get<0>(itr->first) == lootGuid && std::get<1>(itr->first) == slot)
            itr = seenVotes.erase(itr);
        else
            ++itr;
    }
    SET_AI_VALUE(LootVoteMap, "seen need rolls", seenVotes);

    return true;
}

// Would rolling need on this item take it from a real player? Every real
// player in the group who is in this roll counts (same map, inside the
// core's loot distance of the corpse). seenVoter/seenVote carry the one
// vote the bot knows: its owner's own CMSG_LOOT_ROLL that woke "delayed
// roll". The core keeps the other votes private, so an unseen player's bare
// "can use it" only competes for a hired companion grouped with its master
// (#967): alts wait like pool bots instead.
bool RollAction::RealPlayerMayNeed(ObjectGuid lootGuid, ItemQualifier& itemQualifier, ObjectGuid seenVoter, uint8 seenVote)
{
    const ItemPrototype* proto = itemQualifier.GetProto();
    if (!proto || !bot->GetGroup() || !bot->FindMap())
        return false;

    Creature* lootTarget = bot->GetMap()->GetCreature(lootGuid);

    bool const yieldUnseenUsable = TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) &&
        ai->HasRealPlayerMaster();
    for (Player* member : ai->GetPlayersInGroup())
    {
        if (member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;

        if (lootTarget && !member->IsWithinLootXPDist(lootTarget))
            continue;

        bool voteSeen = !seenVoter.IsEmpty() && member->GetObjectGuid() == seenVoter && seenVote < MAX_ROLL_FROM_CLIENT;
        ai::LootRollVote vote = voteSeen ? ai::LootRollVote(seenVote) : ai::LootRollVote::Pass;
        bool canUse = member->CanUseItem(proto) == EQUIP_ERR_OK;

        if (ai::RealPlayerCompetes(voteSeen, vote, canUse, yieldUnseenUsable))
            return true;
    }

    return false;
}

// True while this bot must hold its vote on this roll: a pool bot (or alt)
// in a group with real players waits so the humans get the whole window,
// voting ~15 s before it ends or as soon as every real roller has voted
// (#967). Hired companions grouped with their master never wait (they keep
// the old yield-on-usable behaviour); bot-only groups vote at once.
bool RollAction::ShouldWaitForPlayers(ObjectGuid lootGuid, uint32 slot)
{
    Group* group = bot->GetGroup();
    if (!group || !bot->FindMap())
        return false;

    if (TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) && ai->HasRealPlayerMaster())
        return false;

    bool anyRealPlayer = false;
    Creature* lootTarget = bot->GetMap()->GetCreature(lootGuid);
    for (Player* member : ai->GetPlayersInGroup())
    {
        if (member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;

        if (lootTarget && !member->IsWithinLootXPDist(lootTarget))
            continue;

        anyRealPlayer = true;
        break;
    }

    if (!anyRealPlayer)
        return false;

    // A NEED the bot already saw ends the wait on its own: the vote is
    // decided (step down to GREED), so cast it now.
    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
    bool seenNeed = false;
    for (auto const& entry : seenVotes)
    {
        if (std::get<0>(entry.first) == lootGuid && std::get<1>(entry.first) == slot &&
            (ai::LootRollVote)entry.second == ai::LootRollVote::Need)
        {
            seenNeed = true;
            break;
        }
    }
    if (seenNeed)
        return false;

    // The core counts down from LOOT_ROLL_TIMEOUT (60 s); a zero timer means
    // the window already resolved - vote now rather than hold forever.
    uint32 remainingMs = lootTarget ? lootTarget->GetGroupLootTimer() : 0;
    if (!remainingMs)
        return false;

    return !ai::RollWaitElapsed(remainingMs, AllRealRollersVoted(lootGuid, slot));
}
// True when every real player in this roll already voted: each eligible
// roller (same map, loot distance, CanUseItem OK, AllowedForPlayer) has a
// recorded live vote for this (guid, slot) - need, greed or pass. The
// recorder only stores packets for active rolls, so an entry here is fresh
// by construction. Cheap on purpose: one short member walk over the group
// (usually 5), no world scan, no DB.
bool RollAction::AllRealRollersVoted(ObjectGuid lootGuid, uint32 slot)
{
    ItemQualifier itemQualifier = GetRollItem(lootGuid, slot);
    const ItemPrototype* proto = itemQualifier.GetProto();
    if (!proto)
        return false;

    Loot* loot = sLootMgr.GetLoot(bot, lootGuid);
    LootItem* item = (loot && slot < loot->items.size()) ? &loot->items[slot] : nullptr;

    Creature* lootTarget = bot->FindMap() ? bot->GetMap()->GetCreature(lootGuid) : nullptr;
    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");

    for (Player* member : ai->GetPlayersInGroup())
    {
        if (member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;

        if (lootTarget && !member->IsWithinLootXPDist(lootTarget))
            continue;

        if (member->CanUseItem(proto) != EQUIP_ERR_OK)
            continue;

        if (item && !item->AllowedForPlayer(member, lootTarget))
            continue;

        if (seenVotes.find({ lootGuid, slot, member->GetObjectGuid() }) == seenVotes.end())
            return false;
    }

    return true;
}

// Find a group member whose spec fits the item better than this bot.
Player* RollAction::FindBetterFittingMember(ObjectGuid lootGuid, uint32 slot, ItemQualifier& itemQualifier, ObjectGuid seenVoter, uint8 seenVote)
{
    Group* group = bot->GetGroup();
    Map* map = bot->GetMap();
    const ItemPrototype* itemProto = itemQualifier.GetProto();
    if (!group || !map || !itemProto)
        return nullptr;

    bool sharedLoot = (group->GetLootMethod() == GROUP_LOOT || group->GetLootMethod() == NEED_BEFORE_GREED);
    bool groupLootContext = sharedLoot || map->IsDungeon() || map->IsRaid();
    if (!groupLootContext)
        return nullptr;

    ai::ItemStatSummary itemStats = SummarizeItemStats(itemProto, itemQualifier.GetRandomPropertyId());
    ai::ItemStatFamily itemFamily = ai::DeriveItemStatFamily(itemStats);
    if (itemFamily == ai::ItemStatFamily::None)
        return nullptr;

    uint32 botSpecId = sRandomItemMgr.GetPlayerSpecId(bot);
    if (!botSpecId)
        botSpecId = sRandomItemMgr.GetFallbackSpecId(bot->GetClass());
    std::string botSpecName = sRandomItemMgr.GetSpecName(botSpecId);
    ai::ItemStatFamily botFamily = sRandomItemMgr.GetSpecStatFamily(botSpecId);
    if (botFamily == ai::ItemStatFamily::None)
        botFamily = ai::GetFallbackClassStatFamily(bot->GetClass());

    Creature* lootTarget = map->GetCreature(lootGuid);
    bool isWeapon = itemProto->Class == ITEM_CLASS_WEAPON;
    bool isRangedWeapon = isWeapon && itemProto->IsRangedWeapon();

    Loot* loot = sLootMgr.GetLoot(bot, lootGuid);
    LootItem* item = (loot && slot < loot->items.size()) ? &loot->items[slot] : nullptr;

    bool const hiredYieldsToPlayers = TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetObjectGuid()) &&
        ai->HasRealPlayerMaster();

    // Every member, bots included: GetPlayersInGroup() lists real players only.
    for (Player* member : LiveGroupMembers(group))
    {
        if (member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;

        if (lootTarget && !member->IsWithinLootXPDist(lootTarget))
            continue;

        PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
        bool isMemberBot = memberAi && !memberAi->IsRealPlayer();

        // A bot that only lacks the level still counts: it wants it as a future upgrade.
        if (member->CanUseItem(itemProto) != EQUIP_ERR_OK &&
            !(isMemberBot && ItemUsageValue::IsFutureUpgrade(itemQualifier, member, memberAi)))
            continue;

        if (isMemberBot)
        {
            uint32 memberSpecId = sRandomItemMgr.GetPlayerSpecId(member, memberAi);
            if (!memberSpecId)
                memberSpecId = sRandomItemMgr.GetFallbackSpecId(member->GetClass());
            std::string memberSpecName = sRandomItemMgr.GetSpecName(memberSpecId);

            if (itemProto->Class == ITEM_CLASS_ARMOR &&
                !sRandomItemMgr.ShouldEquipArmorForSpec(member->GetClass(), memberSpecId, itemProto))
                continue;

            if (itemProto->Class == ITEM_CLASS_WEAPON &&
                !sRandomItemMgr.ShouldEquipWeaponForSpec(member, member->GetClass(), memberSpecId, itemProto, member->CanDualWield()))
                continue;

            ItemUsage memberUsage = memberAi->GetAiObjectContext()->GetValue<ItemUsage>("item usage", itemQualifier.GetQualifier())->Get();
            if (memberUsage != ItemUsage::ITEM_USAGE_EQUIP && !ItemUsageValue::IsFutureUpgrade(itemQualifier, member, memberAi))
                continue;

            // A member that cannot take it (unique already owned, loot rules) leaves it to the others.
            if (!StoreLootAction::IsLootAllowed(itemQualifier, memberAi))
                continue;

            ai::ItemStatFamily memberFamily = sRandomItemMgr.GetSpecStatFamily(memberSpecId);
            if (memberFamily == ai::ItemStatFamily::None)
                memberFamily = ai::GetFallbackClassStatFamily(member->GetClass());

            if (ai::MemberFitsBetter(botFamily, bot->GetClass(), botSpecName,
                                     memberFamily, member->GetClass(), memberSpecName,
                                     itemFamily, isWeapon, isRangedWeapon, false))
            {
                return member;
            }
        }
        else
        {
            // A real player gets the whole roll window (the bot waits for it)
            // and competes only by rolling need, which RealPlayerMayNeed sees.
            // Only a hired companion still yields to a player it guesses fits.
            if (!hiredYieldsToPlayers)
                continue;

            if (item && !item->AllowedForPlayer(member, lootTarget))
                continue;

            // A player who already greeded or passed leaves the item to the others.
            bool voteSeen = false;
            ai::LootRollVote knownVote = ai::LootRollVote::Pass;
            if (!seenVoter.IsEmpty() && member->GetObjectGuid() == seenVoter && seenVote < MAX_ROLL_FROM_CLIENT)
            {
                voteSeen = true;
                knownVote = (ai::LootRollVote)seenVote;
            }
            else
            {
                LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
                auto itr = seenVotes.find({ lootGuid, slot, member->GetObjectGuid() });
                if (itr != seenVotes.end())
                {
                    voteSeen = true;
                    knownVote = (ai::LootRollVote)itr->second;
                }
            }

            if (voteSeen && (knownVote == ai::LootRollVote::Greed || knownVote == ai::LootRollVote::Pass))
                continue;

            if (ai::MemberFitsBetter(botFamily, bot->GetClass(), botSpecName,
                                     ai::ItemStatFamily::None, member->GetClass(), "",
                                     itemFamily, isWeapon, isRangedWeapon, true))
            {
                return member;
            }
        }
    }

    return nullptr;
}

// Vote on one item the polite way: never roll need against a real player.
bool RollAction::RollWithEtiquette(ObjectGuid lootGuid, uint32 slot, ObjectGuid seenVoter, uint8 seenVote)
{
    ItemQualifier itemQualifier = GetRollItem(lootGuid, slot);
    if (!itemQualifier.GetId())
        return false;

    if (!TortoiseBots::HireMayLoot(TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetObjectGuid()),
            sPlayerbotAIConfig.hireLoot))
    {
        LogLootRoll(ai, itemQualifier, ROLL_PASS, "because hired companion loot is off.");
        return RollOnItemInSlot(ROLL_PASS, lootGuid, slot);
    }

    std::string reason;
    RollVote vote = CalculateRollVote(itemQualifier, nullptr, &reason, false);

    if (vote == ROLL_NEED)
    {
        // A FORCE_NEED usage is the player's own order and still needs.
        bool forcedNeed = AI_VALUE2(ItemUsage, "item usage", itemQualifier.GetQualifier()) == ItemUsage::ITEM_USAGE_FORCE_NEED;
        bool seenNeed = false;
        LootVoteMap seen = AI_VALUE(LootVoteMap, "seen need rolls");
        for (auto const& entry : seen)
        {
            if (std::get<0>(entry.first) == lootGuid && std::get<1>(entry.first) == slot &&
                (ai::LootRollVote)entry.second == ai::LootRollVote::Need)
            {
                seenNeed = true;
                break;
            }
        }
        bool competes = !forcedNeed && (RealPlayerMayNeed(lootGuid, itemQualifier, seenVoter, seenVote) || seenNeed);
        if (ai::PoliteRollVote(ai::LootRollVote::Need, competes, forcedNeed) == ai::LootRollVote::Greed)
        {
            vote = ROLL_GREED;

            if (AI_VALUE2(bool, "manual bool", "roll feedback"))
                ai->TellPlayerNoFacing(ai->GetMaster(), "Rolling greed on " + ChatHelper::formatItem(itemQualifier) + " instead: a player in the group may need it.");

            LogLootRoll(ai, itemQualifier, vote, reason + " Stepped down to greed: a player in the group may need it.");
            return RollOnItemInSlot(vote, lootGuid, slot);
        }

        // Another group member whose spec the item is made for goes first.
        if (!forcedNeed)
        {
            Player* betterMember = FindBetterFittingMember(lootGuid, slot, itemQualifier, seenVoter, seenVote);
            if (betterMember)
            {
                vote = ROLL_GREED;

                if (AI_VALUE2(bool, "manual bool", "roll feedback"))
                    ai->TellPlayerNoFacing(ai->GetMaster(), "Rolling greed on " + ChatHelper::formatItem(itemQualifier) + " instead: " + betterMember->GetName() + " fits it better.");

                LogLootRoll(ai, itemQualifier, vote, reason + " Stepped down to greed: " + betterMember->GetName() + " fits it better.");
                return RollOnItemInSlot(vote, lootGuid, slot);
            }
        }
    }

    LogLootRoll(ai, itemQualifier, vote, reason);

    return RollOnItemInSlot(vote, lootGuid, slot);
}

bool LootRollAction::Execute(Event& event)
{
    Player* bot = QueryItemUsageAction::ai->GetBot();

    WorldPacket p(event.GetPacket()); //WorldPacket packet for CMSG_LOOT_ROLL, (8+4+1)
    ObjectGuid guid;
    uint32 slot;
    uint8 rollType;
    p.rpos(0); //reset packet pointer
    p >> guid; //guid of the item rolled
    p >> slot; //number of players invited to roll
    p >> rollType; //need,greed or pass on roll

    // The packet is the owner's own vote: when they passed or greeded, the
    // bot may need without competing with them.
    Player* voter = GetMaster();
    return RollWithEtiquette(guid, slot, voter ? voter->GetObjectGuid() : ObjectGuid(), rollType);
}

bool AutoLootRollAction::Execute(Event& event)
{
    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");
    if (lootRolls.empty())
        return false;

    // Vote every roll whose wait elapsed in this tick: waiting synchronises
    // votes near the deadline, so one random roll per tick would drain N
    // simultaneous rolls over ~N ticks (#967 S1). Rolls still waiting stay
    // in "active rolls" for the next tick.
    uint32 voted = 0;
    for (auto const& roll : lootRolls)
    {
        if (ShouldWaitForPlayers(roll.first, roll.second))
            continue;

        if (RollWithEtiquette(roll.first, roll.second))
            ++voted;
    }

    return voted > 0;
}

bool AutoLootRollAction::isPossible()
{
    return bot->GetGroup() && !AI_VALUE(LootRollMap, "active rolls").empty() && AI_VALUE(uint8, "bag space") < 100;
}

namespace
{
    bool IsProfessionToolForRelief(PlayerbotAI* ai, ItemPrototype const* proto)
    {
        if (!proto)
            return false;

        uint32 const itemId = proto->ItemId;
        if (ItemUsageValue::IsCraftingTool(itemId))
            return true;

        if (proto->Class == ITEM_CLASS_WEAPON && proto->SubClass == ITEM_SUBCLASS_WEAPON_FISHING_POLE)
            return ai->HasSkill(SKILL_FISHING);

        if (TortoiseBots::HasAnyTool([itemId](uint32 id) { return id == itemId; }, TortoiseBots::kMiningPickIds) ||
            TortoiseBots::HasAnyTool([itemId](uint32 id) { return id == itemId; }, TortoiseBots::kSkinningKnifeIds))
            return true;

        switch (itemId)
        {
        case 2901:  // Mining Pick
        case 5956:  // Blacksmith Hammer
        case 6219:  // Arclight Spanner
        case 6218:  // Runed Copper Rod
        case 6339:  // Runed Silver Rod
        case 11130: // Runed Golden Rod
        case 11145: // Runed Truesilver Rod
        case 16207: // Runed Arcanite Rod
        case 7005:  // Skinning Knife
        case 4471:  // Flint and Tinder
        case 4470:  // Simple Wood
        case 6256:  // Fishing Pole
        case 5060:  // Thieves' Tools
        case 9149:  // Philosopher's Stone
            return true;
        default:
            return false;
        }
    }

    WonLootReliefCandidate BuildReliefCandidate(PlayerbotAI* ai, Player* bot, Item* item, bool bagFitsWonItem)
    {
        WonLootReliefCandidate c;
        ItemPrototype const* proto = item ? item->GetProto() : nullptr;
        if (!proto)
            return c;

        AiObjectContext* context = ai->GetAiObjectContext();
        ItemQualifier qualifier(item);
        ItemUsage const usage = AI_VALUE2(ItemUsage, "item usage", qualifier.GetQualifier());
        ForceItemUsage const forceUsage = AI_VALUE2_EXISTS(ForceItemUsage, "force item usage", proto->ItemId, ForceItemUsage::FORCE_USAGE_NONE);

        c.bag = item->GetBagSlot();
        c.slot = item->GetSlot();
        c.itemId = proto->ItemId;
        c.quality = proto->Quality;
        c.stackSellValue = proto->SellPrice * item->GetCount();
        c.usage = static_cast<uint8>(usage);
        c.bagFitsWonItem = bagFitsWonItem;
        c.hasForceUsage = HAS_AI_VALUE2("force item usage", proto->ItemId) && forceUsage != ForceItemUsage::FORCE_USAGE_NONE;
        c.isGuildOrderStock = bot->GetGuildId() != 0 && GuildOrderConsumesItem(bot, proto->ItemId);
        c.isQuestItem = proto->ItemId != ai::kBoneChewToyItemId &&
            (proto->Class == ITEM_CLASS_QUEST || proto->StartQuest != 0 ||
             proto->Bonding == BIND_QUEST_ITEM || proto->Bonding == BIND_QUEST_ITEM1 ||
             ItemUsageValue::IsNeededForQuest(bot, proto->ItemId, true) ||
             (ai->GetMaster() && sPlayerbotAIConfig.syncQuestWithPlayer &&
              ItemUsageValue::IsNeededForQuest(ai->GetMaster(), proto->ItemId, true)));
        c.isBag = proto->Class == ITEM_CLASS_CONTAINER || proto->Class == ITEM_CLASS_QUIVER;
        c.isAmmo = proto->Class == ITEM_CLASS_PROJECTILE ||
            (proto->Class == ITEM_CLASS_WEAPON && proto->SubClass == ITEM_SUBCLASS_WEAPON_THROWN);
        c.isKey = proto->Class == ITEM_CLASS_KEY || (proto->BagFamily & BAG_FAMILY_KEYS) != 0;
        c.isHearthstone = proto->ItemId == 6948;
        c.isProfessionTool = IsProfessionToolForRelief(ai, proto);
        c.isReagentOrConsumableUsed =
            usage == ItemUsage::ITEM_USAGE_USE ||
            usage == ItemUsage::ITEM_USAGE_KEEP ||
            usage == ItemUsage::ITEM_USAGE_SKILL ||
            (proto->Class == ITEM_CLASS_REAGENT && !ItemUsageValue::SpellsUsingItem(proto->ItemId, bot).empty());
        return c;
    }

    bool MakeRoomForWonLoot(PlayerbotAI* ai, Player* bot, uint32 wonItemId, uint32 wonCount, int32 wonRandomProp,
        bool allowAutonomousAlt = false, uint32 maxQuality = MAX_ITEM_QUALITY)
    {
        // A fresh dest each time: CanStoreNewItem appends to it, and a filled
        // dest makes the next check fail even after a slot was freed.
        auto canStore = [&]()
        {
            ItemPosCountVec dest;
            return bot->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, wonItemId, wonCount) == EQUIP_ERR_OK;
        };
        if (canStore())
            return true;

        bool const ownedAlt = TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetObjectGuid());
        bool const isAutonomousAlt = ownedAlt && !allowAutonomousAlt;
        if (isAutonomousAlt)
            return false;

        ItemPrototype const* wonProto = sItemStorage.LookupEntry<ItemPrototype>(wonItemId);
        ItemQualifier wonQualifier(wonItemId, wonRandomProp);
        AiObjectContext* context = ai->GetAiObjectContext();

        while (!canStore())
        {
            std::vector<WonLootReliefCandidate> candidates;
            for (int slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            {
                Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
                if (!item || !item->GetProto() || item->GetProto()->ItemId == wonItemId ||
                    item->GetProto()->Quality > maxQuality)
                    continue;
                candidates.push_back(BuildReliefCandidate(ai, bot, item, true));
            }

            for (int bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
            {
                Bag* bag = (Bag*)bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bagSlot);
                if (!bag || !bag->GetProto())
                    continue;
                bool const bagFits = !wonProto || ItemCanGoIntoBag(wonProto, bag->GetProto());
                for (uint32 slot = 0; slot < bag->GetBagSize(); ++slot)
                {
                    Item* item = bag->GetItemByPos(slot);
                    if (!item || !item->GetProto() || item->GetProto()->ItemId == wonItemId ||
                        item->GetProto()->Quality > maxQuality)
                        continue;
                    candidates.push_back(BuildReliefCandidate(ai, bot, item, bagFits));
                }
            }

            int const pick = SelectWonLootReliefIndex(candidates.data(), candidates.size(), isAutonomousAlt);
            if (pick < 0)
                break;

            WonLootReliefCandidate const& chosen = candidates[pick];
            Item* toDestroy = bot->GetItemByPos(chosen.bag, chosen.slot);
            if (!toDestroy)
                break;

            ItemQualifier destroyedQualifier(toDestroy);
            bot->DestroyItem(chosen.bag, chosen.slot, true);
            RESET_AI_VALUE(uint8, "bag space");

            std::string const note = "Destroyed " + ChatHelper::formatItem(destroyedQualifier) +
                " to make room for " + ChatHelper::formatItem(wonQualifier);
            if (ownedAlt)
                TortoiseBots::AltBotService::Instance().TellOwner(bot->GetGUIDLow(),
                    std::string(bot->GetName()) + ": " + note);
            else
                ai->TellPlayerNoFacing(ai->GetMaster() ? ai->GetMaster() : bot, note,
                    PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false, false);
        }

        return canStore();
    }

    bool FindPendingWonLootOnSource(Loot const* loot, ObjectGuid winnerGuid, uint32 itemId, uint32& countOut)
    {
        if (!loot)
            return false;

        for (LootItem const& item : loot->items)
        {
            if (!item.is_looted && !item.is_blocked && item.itemid == itemId && item.lootOwner == winnerGuid)
            {
                countOut = item.count ? item.count : 1;
                return true;
            }
        }
        return false;
    }
}

bool ai::MakeRoomForGuildOrderLoot(PlayerbotAI* ai, Player* bot, uint32 itemId, uint32 count)
{
    return ai && bot && itemId && MakeRoomForWonLoot(ai, bot, itemId, count ? count : 1, 0, true, ITEM_QUALITY_NORMAL);
}

bool ai::ServicePendingWonLoot(PlayerbotAI* ai, bool explicitPlayerOrder)
{
    if (!ai)
        return false;

    Player* bot = ai->GetBot();
    AiObjectContext* context = ai->GetAiObjectContext();
    if (!bot || !context)
        return false;

    PendingWonLootList pending = AI_VALUE(PendingWonLootList, "pending won loot");
    if (pending.empty())
        return false;

    time_t const now = time(nullptr);
    bool queuedAny = false;

    for (auto itr = pending.begin(); itr != pending.end();)
    {
        if (WonLootPendingExpired(itr->wonAt, now))
        {
            itr = pending.erase(itr);
            continue;
        }

        if (itr->lootGuid.IsCreature())
        {
            Creature* creature = ai->GetCreature(itr->lootGuid);
            if (!creature || sServerFacade.GetDeathState(creature) != CORPSE)
            {
                itr = pending.erase(itr);
                continue;
            }
        }
        else if (itr->lootGuid.IsGameObject())
        {
            GameObject* go = ai->GetGameObject(itr->lootGuid);
            if (!go || !sServerFacade.isSpawned(go))
            {
                itr = pending.erase(itr);
                continue;
            }
        }

        Loot* loot = sLootMgr.GetLoot(bot, itr->lootGuid);
        uint32 liveCount = itr->itemCount ? itr->itemCount : 1;
        if (!loot || !FindPendingWonLootOnSource(loot, bot->GetObjectGuid(), itr->itemId, liveCount))
        {
            itr = pending.erase(itr);
            continue;
        }
        itr->itemCount = liveCount;

        if (!MakeRoomForWonLoot(ai, bot, itr->itemId, itr->itemCount, itr->randomPropertyId))
        {
            if (!itr->announcedFullBags)
            {
                ItemQualifier wonQualifier(itr->itemId, itr->randomPropertyId);
                Player* recipient = ai->GetMaster() ? ai->GetMaster() : bot;
                ai->TellPlayerNoFacing(recipient,
                    "I won " + ChatHelper::formatItem(wonQualifier) + " but my bags are full - make room and tell me to loot",
                    PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false, false);
                itr->announcedFullBags = true;
            }
            ++itr;
            continue;
        }

        RESET_AI_VALUE(uint8, "bag space");
        RESET_AI_VALUE2(uint32, "stack space for item", std::to_string(itr->itemId));
        RESET_AI_VALUE2(bool, "should loot object", std::to_string(itr->lootGuid.GetRawValue()));

        LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");
        if (lootStack)
        {
            if (!itr->queuedForLoot || explicitPlayerOrder)
            {
                lootStack->NotePlayerOrder(itr->lootGuid);
                itr->queuedForLoot = true;
            }
            lootStack->Add(itr->lootGuid, true);
        }

        RESET_AI_VALUE(bool, "has available loot");
        RESET_AI_VALUE(bool, "can loot");
        queuedAny = true;
        ++itr;
    }

    SET_AI_VALUE(PendingWonLootList, "pending won loot", pending);
    return queuedAny;
}

bool RollWonLogAction::Execute(Event& event)
{
    // SMSG_LOOT_ROLL_WON layout (Group::SendLootRollWon): [looted guid][slot]
    // [item id][randomSuffix:0][randomPropertyId][winner guid][roll][type].
    // Group::CountTheRoll sends this packet before attempting to store the item
    // in the winner's bags; when the bags cannot hold it, the core leaves the
    // item on the corpse or chest with lootOwner set to the winner so the
    // winner can free a slot and loot it afterwards.
    WorldPacket p(event.GetPacket());
    p.rpos(0);
    ObjectGuid lootGuid;
    uint32 slot;
    uint32 itemId;
    p >> lootGuid;
    p >> slot;
    p >> itemId;
    p.read_skip<uint32>(); // randomSuffix, unused
    uint32 randomPropertyId = 0;
    p >> randomPropertyId;
    ObjectGuid winner;
    p >> winner;

    if (winner != bot->getObjectGuid())
        return false;

    ItemPrototype const* proto = sItemStorage.LookupEntry<ItemPrototype>(itemId);
    if (!proto)
        return false;

    ItemQualifier itemQualifier(itemId, (int32)randomPropertyId);
    sPlayerbotAIConfig.logEvent(ai, "RollWon", proto->Name1, std::to_string(itemId));

    Loot* loot = sLootMgr.GetLoot(bot, lootGuid);
    uint32 itemCount = 1;
    bool const sourceInspected = (loot != nullptr);
    bool stillOnSource = false;
    if (loot)
    {
        if (slot < loot->items.size())
        {
            LootItem const& slotItem = loot->items[slot];
            if (!slotItem.is_looted && !slotItem.is_blocked && slotItem.itemid == itemId &&
                slotItem.lootOwner == bot->GetObjectGuid())
            {
                stillOnSource = true;
                itemCount = slotItem.count ? slotItem.count : 1;
            }
        }
        if (!stillOnSource)
            stillOnSource = FindPendingWonLootOnSource(loot, bot->GetObjectGuid(), itemId, itemCount);
    }

    ItemPosCountVec dest;
    bool const canStoreNow = bot->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, itemCount) == EQUIP_ERR_OK;
    if (WonLootNeedsPendingPickup(true, sourceInspected, stillOnSource, canStoreNow))
    {
        PendingWonLootList pending = AI_VALUE(PendingWonLootList, "pending won loot");
        bool found = false;
        for (PendingWonLootEntry& entry : pending)
        {
            if (entry.lootGuid == lootGuid && entry.itemId == itemId)
            {
                entry.itemCount = itemCount;
                entry.randomPropertyId = static_cast<int32>(randomPropertyId);
                entry.wonAt = time(nullptr);
                entry.queuedForLoot = false;
                found = true;
                break;
            }
        }
        if (!found)
        {
            PendingWonLootEntry entry;
            entry.lootGuid = lootGuid;
            entry.itemId = itemId;
            entry.itemCount = itemCount;
            entry.randomPropertyId = static_cast<int32>(randomPropertyId);
            entry.wonAt = time(nullptr);
            pending.push_back(entry);
        }
        SET_AI_VALUE(PendingWonLootList, "pending won loot", pending);
        ServicePendingWonLoot(ai, false);
    }

    return true;
}
