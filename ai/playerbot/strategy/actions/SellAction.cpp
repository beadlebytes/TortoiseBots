
#include "playerbot/playerbot.h"
#include "SellAction.h"
#include "ServiceNpcsInReach.h"
#include "playerbot/strategy/ItemVisitors.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/strategy/values/MaintenanceValues.h"
#include "playerbot/policy/gear/SellRefusalPolicy.h"
#include "playerbot/policy/gear/VendorStockPolicy.h"
#include "../../../runtime/ClaimLifecycle.h"
#include "../../../runtime/policy/hire/ClaimedBotPolicy.h"
#include "../../../../runtime/AltBotService.h"
#include "../../../../runtime/AltBotPolicy.h"
#include "../../../../runtime/RunGivenItemRegistry.h"
#include "../../../../runtime/GuildOrderStore.h"
#include "../../../../runtime/GuildOrderProtectedItems.h"
#include "playerbot/GuildOrderCraft.h"

using namespace ai;

// An item that stays after all: its stacks of one sale together.
struct SellAction::StoppedStock
{
    std::string qualifier;
    ItemPrototype const* proto;
    ItemUsage before; // the answer the list went by
    ItemUsage now;
    uint32 stacks;
};

namespace
{
    // Only the interaction window matters. Reading the creatures from the map
    // instead of the cached "nearest npcs" value keeps a summoned repair bot
    // (a temporary summon or a player's companion) sellable like a merchant.
    Creature* FindSellVendor(Player* bot)
    {
        if (!bot)
            return nullptr;

        for (Creature* candidate : ServiceCreaturesInReach(bot))
            if (Creature* vendor = bot->GetNPCIfCanInteractWith(candidate->GetObjectGuid(), UNIT_NPC_FLAG_VENDOR))
                return vendor;

        return nullptr;
    }
}

class SellItemsVisitor : public IterateItemsVisitor
{
public:
    SellItemsVisitor(SellAction* action) : IterateItemsVisitor()
    {
        this->action = action;
    }

    virtual bool Visit(Item* item)
    {
        action->Sell(nullptr, item);
        return true;
    }

private:
    SellAction* action;
};

bool SellAction::Execute(Event& event)
{
    static uint32 minAutoSellItems = 5;
    static uint8 minAutoSellPercentageOfBag = 20;
    static uint8 maxAutoSellPercentageOfBag = 80;


    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();

    std::string text = event.GetParam();

    if (text == "*" || text.empty())
        text = "gray";

    //An errand sale starts from the list the trip need counted (VendorSaleStock),
    //so "should I walk to a vendor" and "what does the vendor buy" cannot drift
    //apart; what the bot has come to need since stays (StillVendorStock). The
    //occasional AH-stock top-up on full bags stays as it was.
    std::list<Item*> items;
    bool const errandSale = event.GetSource() == "rpg action" && text == "vendor";
    if (errandSale)
        items = VendorSaleStock(ai, AI_VALUE(uint8, "bag space") > 80 && !urand(0, 10));
    else
        items = ai->InventoryParseItems(text, IterateItemsMask::ITERATE_ITEMS_IN_BAGS);

    if (event.GetSource() == "rpg action")
    {
        items.sort([](Item* i, Item* j) {return i->GetProto()->SellPrice * i->GetCount() < j->GetProto()->SellPrice * j->GetCount(); }); //Sell cheapest items first.
    }

    uint32 soldItems = 0;
    uint32 refusedItems = 0;
    std::vector<StoppedStock> stopped;
    uint32 shouldSell = std::max(minAutoSellItems, uint32(items.size() * urand(minAutoSellPercentageOfBag, maxAutoSellPercentageOfBag) / 100));

    //The random cap exists so a bag-pressure top-up keeps some stock. A trip
    //made to fund a spell rank is pointless if it leaves the stock that still
    //covers the deficit behind: the bot would sell half, walk home and be sent
    //straight back. Liquidation is then all or nothing.
    bool const allOrNothing = event.GetSource() == "rpg action" && ShouldSellValue::CantAffordNextSpell(ai);

    bool const isClaimed = TortoiseBots::ClaimLifecycle::Instance().IsClaimed(bot->GetGUIDLow());
    // A player's character selling on its own (an autonomous alt, or an
    // always-online alt outside the alt service) vendors only greys and
    // unneeded whites, never soulbound, equipped or trade goods. Commanded
    // sales keep their own filter.
    bool const isAltBot = TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetObjectGuid()) ||
        (!sRandomBotFacade.IsRandomBot(bot) && event.GetSource() == "rpg action");

    //One reach scan for the whole batch: the vendor does not change during the
    //sale, and a bot that is at no vendor would sell nothing anyway.
    Creature* const vendor = FindSellVendor(bot);

    for (std::list<Item*>::iterator i = items.begin(); vendor && i != items.end(); ++i)
    {
        // Issue #489: Claimed bots never auto-vendor gear at level 60, and never vendor blue/epic items while leveling
        if (isClaimed && event.GetSource() == "rpg action")
        {
            ItemPrototype const* proto = (*i)->GetProto();
            uint32 quality = proto ? proto->Quality : 0;
            if (!TortoiseBots::MayClaimedBotAutoVendor(bot->GetLevel(), quality, true))
                continue;
        }
        if (isAltBot)
        {
            Item* item = *i;
            ItemPrototype const* proto = item ? item->GetProto() : nullptr;
            uint32 quality = proto ? proto->Quality : 0;
            bool equipped = false;
            for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
                if (bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot) == item)
                {
                    equipped = true;
                    break;
                }
            if (!TortoiseBots::AltBotMayVendorItem(quality, item && item->IsSoulBound(), equipped,
                    proto && proto->Class == ITEM_CLASS_TRADE_GOODS))
                continue;
        }

        if (errandSale && !StillVendorStock(*i, stopped))
            continue;

        if (Sell(requester, *i, vendor))
            soldItems++;
        else
            refusedItems++;

        if (!allOrNothing && event.GetSource() == "rpg action" && soldItems >= shouldSell)
            break;
    }

    uint32 stoppedStacks = 0;
    for (StoppedStock const& stock : stopped)
    {
        stoppedStacks += stock.stacks;
        sPlayerbotAIConfig.logEvent(ai, "SellStopped", stock.proto->Name1,
            std::to_string(stock.proto->ItemId) + ":" + std::to_string(uint32(stock.before)) + ":" +
            std::to_string(uint32(stock.now)) + ":" + std::to_string(stock.stacks));
    }

    //An errand sale that sold nothing used to be invisible: 90 minutes of a live
    //pool produced 0 SellAction rows and no reason for them, so "no vendor wants
    //this stock" and "no vendor in reach" could not be told apart. One line per
    //five minutes per bot keeps a bot that cannot sell visible without flooding
    //bot_events.csv.
    if (!soldItems && event.GetSource() == "rpg action")
    {
        uint32 sellable = 0;
        uint32 vendorUsage = 0;
        for (Item* item : items)
        {
            if (item->GetProto()->SellPrice)
                sellable++;
            if (AI_VALUE2_LAZY(ItemUsage, "item usage", ItemQualifier(item).GetQualifier()) == ItemUsage::ITEM_USAGE_VENDOR)
                vendorUsage++;
        }

        //Nothing a vendor buys: standing at a vendor cannot finish this errand,
        //so stop asking for the Vendor travel target (and the near-service walk)
        //for a while instead of re-trying every tick.
        if (!sellable)
            ParkVendorErrand(ai, 10);

        if (AI_VALUE2(time_t, "manual time", "sell errand failed log") <= time(0))
        {
            SET_AI_VALUE2(time_t, "manual time", "sell errand failed log", time(0) + 5 * MINUTE);

            // The usage breakdown tells "usage said VENDOR but SellPrice is 0"
            // (issue #408) apart from "nothing was even classified VENDOR".
            // Last number: the stacks the second look kept; their new usage is no longer VENDOR.
            std::string const reason = SellErrandFailReason(stoppedStacks, refusedItems, sellable, vendorUsage);
            sPlayerbotAIConfig.logEvent(ai, "SellErrandFailed", reason,
                std::to_string(items.size()) + ":" + std::to_string(vendorUsage) + ":" + std::to_string(stoppedStacks));
        }
    }

    // A sale pays off the vendor trip that brought the bot here: clear the
    // "one vendor journey at a time" window (issue #399) so the need - which
    // is false now anyway, the stock just sold - re-arms honestly on the next
    // pickup instead of waiting out the ten minutes.
    //
    //The need values cache for a few seconds; left alone they still say "stock
    //to sell" right after the bags were emptied, and the rpg sell trigger or the
    //nearby-service verb ran the sale again on the next tick with nothing left
    //(a SellErrandFailed row and a ten-minute park for a trip that worked).
    if (soldItems)
    {
        RESET_AI_VALUE2(time_t, "manual time", "vendor trip since");
    }
    //A stopped item is no stock either: the same need values counted it.
    if (soldItems || stoppedStacks)
    {
        RESET_AI_VALUE(bool, "can sell");
        RESET_AI_VALUE(bool, "should sell");
        RESET_AI_VALUE(bool, "vendor trip needed");
    }

    return soldItems;
}

bool SellAction::Sell(Player* requester, FindItemVisitor* visitor)
{
    bool didSell = false;
    ai->InventoryIterateItems(visitor, IterateItemsMask::ITERATE_ITEMS_IN_BAGS);
    std::list<Item*> items = visitor->GetResult();
    Creature* const vendor = FindSellVendor(bot);
    for (std::list<Item*>::iterator i = items.begin(); vendor && i != items.end(); ++i)
    {
        didSell |= Sell(requester, *i, vendor);
    }

    return didSell;
}

bool SellAction::HasVendorStock(Creature* vendor)
{
    if (!vendor)
        return false;
    VendorItemData const* items = vendor->GetVendorItems();
    VendorItemData const* templateItems = vendor->GetVendorTemplateItems();
    return (items && !items->Empty()) || (templateItems && !templateItems->Empty());
}

std::string SellAction::RefusalReason(PlayerbotAI* botAI)
{
    Player* player = botAI->GetBot();
    std::string const greyFilter = "gray";
    std::size_t const greyItems = botAI->InventoryParseItems(greyFilter, IterateItemsMask::ITERATE_ITEMS_IN_BAGS).size();
    // A stockless vendor-flagged npc still buys (the sell opcode needs no
    // stock), so only the interaction check decides "in reach".
    bool const vendorInReach = FindSellVendor(player) != nullptr;
    return SellRefusalReason(greyItems, vendorInReach);
}

// The sale list reads the kept "item usage", which can be older than a quest the bot
// took or the other stack it just sold, and a sale can't be undone. So the errand asks
// anew for each item right before it goes, by the rule of the list.
bool SellAction::StillVendorStock(Item* item, std::vector<StoppedStock>& stopped)
{
    std::string const qualifier = ItemQualifier(item).GetQualifier();
    ItemUsage const before = AI_VALUE2_LAZY(ItemUsage, "item usage", qualifier);
    ItemUsage const now = AI_VALUE2(ItemUsage, "item usage", qualifier);
    if (IsVendorStock(now, item->GetProto()->SellPrice != 0, true))
        return true;

    // A further stack finds the new answer already kept, so only the first one gives "before".
    for (StoppedStock& stock : stopped)
        if (stock.qualifier == qualifier)
        {
            stock.stacks++;
            return false;
        }
    stopped.push_back({qualifier, item->GetProto(), before, now, 1});
    return false;
}

std::list<Item*> SellAction::VendorSaleStock(PlayerbotAI* ai, bool includeAH)
{
    Player* bot = ai->GetBot();

    FindVendorItemsVisitor visitor(bot, includeAH);
    ai->InventoryIterateItems(&visitor, IterateItemsMask::ITERATE_ITEMS_IN_BAGS);
    std::list<Item*> stock = visitor.GetResult();

    // Sell() skips an item without a sell price, and an autonomous sale skips
    // what a claimed bot may not vendor: neither is stock.
    bool const isClaimed = TortoiseBots::ClaimLifecycle::Instance().IsClaimed(bot->GetGUIDLow());
    stock.remove_if([&](Item* item)
    {
        ItemPrototype const* proto = item ? item->GetProto() : nullptr;
        if (!proto || !proto->SellPrice)
            return true;
        if (!TortoiseBots::MayClaimedBotAutoVendor(bot->GetLevel(), proto->Quality, isClaimed))
            return true;
        // A player's character sells only what AltBotMayVendorItem allows:
        // the rest is not stock either.
        return !TortoiseBots::AltBotItemCountsForVendorNeed(
            TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetObjectGuid()) || !sRandomBotFacade.IsRandomBot(bot),
            proto->Quality, item->IsSoulBound(), item->IsEquipped(), proto->Class == ITEM_CLASS_TRADE_GOODS);
    });

    return stock;
}

bool SellAction::Sell(Player* requester, Item* item)
{
    return Sell(requester, item, FindSellVendor(bot));
}

bool SellAction::Sell(Player* requester, Item* item, Creature* vendor)
{
    // A dungeon run's given item is never sold: the run takes it back.
    if (item && TortoiseBots::RunGivenItems::Has(item->GetGUIDLow()))
        return false;
    // A guild order's protected items are never sold: quality and vendor
    // filters bypass usage, so the check repeats the keep set here (order
    // item, supply item, whole known-recipe reagent tree).
    if (item && ai->GetBot()->GetGuildId() && GuildOrderConsumesItem(ai->GetBot(), item->GetProto()->ItemId))
        return false;
    // Same set computed fresh on this map thread: a sale cannot be undone,
    // so a stale or not yet computed stored set must not let one through.
    if (item && ai->GetBot()->GetGuildId())
    {
        uint32 const itemId = item->GetProto()->ItemId;
        std::optional<TortoiseBots::GuildOrders::OrderRecord> order =
            TortoiseBots::GuildOrders::Find(ai->GetBot()->GetGUIDLow());
        if (order && !order->cancelled && order->state == TortoiseBots::GuildOrders::OrderState::Working)
        {
            Player* owner = ai->GetBot();
            std::unordered_set<uint32_t> kept;
            TortoiseBots::GuildOrders::CollectOrderProtectedItems(order->itemId, false,
                order->type == TortoiseBots::GuildOrders::OrderType::Craft ||
                    order->type == TortoiseBots::GuildOrders::OrderType::Enchant, order->supplyItemId,
                [owner](uint32_t parent) { return ai::KnownReagentsFor(owner, parent); },
                [](uint32_t vendorItemId)
                {
                    ItemPrototype const* vendorProto = sObjectMgr.GetItemPrototype(vendorItemId);
                    return vendorProto && ItemUsageValue::IsItemSoldByAnyVendor(vendorProto) &&
                        !ItemUsageValue::IsItemSoldByAnyVendorButHasLimitedMaxCount(vendorProto);
                }, kept);
            if (kept.count(itemId))
            {
                sPlayerbotAIConfig.logEvent(ai, "OrderKeepMiss", item->GetProto()->Name1, std::to_string(itemId));
                return false;
            }
        }
    }

    if (!vendor)
        return false;

    std::ostringstream out;

    // Terry Palin (entry 1650) carries the vendor flag but no npc_vendor
    // rows, so listing his inventory prints a core outErrorDb line. A sale
    // needs no stock (HandleSellItemOpcode only checks the flag), and a
    // field repair bot may carry none, so stock is only a requirement for
    // the errand and buy paths that list an inventory.
    if (!item->GetProto()->SellPrice)
        return false;

    ObjectGuid vendorguid = vendor->GetObjectGuid();
    ObjectGuid itemguid = item->getObjectGuid();
    uint32 count = item->GetCount();

    uint32 botMoney = bot->GetMoney();

    WorldPacket p;
    p << vendorguid << itemguid << count;
    bot->GetSession()->HandleSellItemOpcode(p);

    if (ai->HasCheat(BotCheatMask::gold))
    {
        bot->SetMoney(botMoney);
    }

    // A refused sale only reaches the client as an error packet, and a bot
    // session drops it: the bags are the proof. A sold stack leaves them for
    // the buyback slot (GetItemByGuid covers neither), a refused one stays.
    Item* remaining = bot->GetItemByGuid(itemguid);
    if (remaining && remaining->GetCount() >= count)
        return false;

    sPlayerbotAIConfig.logEvent(ai, "SellAction", item->GetProto()->Name1, std::to_string(item->GetProto()->ItemId));

    out << "Selling " << chat->formatItem(item);
    if (sPlayerbotAIConfig.globalSoundEffects)
        bot->PlayDistanceSound(120);

    // A vendor run is autonomous AI; the per-item "Selling X" whisper
    // reaches /say or party chat when the requester is another pool bot.
    // Keep the confirmation for a live player; else stay silent.
    if (requester && isRealPlayer_Helper(requester))
        ai->TellPlayer(requester, out, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);

    return true;
}