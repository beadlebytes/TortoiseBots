#include "playerbot/playerbot.h"
#include "ItemCountValue.h"
#include "playerbot/TurnProfile.h"
#include "Objects/Item.h"
#include "Objects/ItemPrototype.h"
#include "Objects/Player.h"
#include "Objects/Bag.h"
#include <atomic>
#include <vector>
#include <unordered_map>
#include <ctime>

using namespace ai;

// T4r: the guid beside each cached Item* (ItemCountValue.h, ItemCalculatedValue).
void ai::itemcache::Capture(Item* item, std::vector<ObjectGuid>& guids)
{
    guids.clear();
    if (item)
        guids.push_back(item->GetObjectGuid());
}

void ai::itemcache::Capture(std::list<Item*> const& items, std::vector<ObjectGuid>& guids)
{
    guids.clear();
    guids.reserve(items.size());
    for (Item* item : items)
        guids.push_back(item ? item->GetObjectGuid() : ObjectGuid());
}

namespace
{
// Every item the bot holds now, as Player::GetItemByGuid walks them (equipment, backpack, keyring, bags, bank, bank
// bags): pointer and guid, read from the live slots only.
void LiveItems(Player* bot, std::vector<std::pair<Item const*, ObjectGuid>>& out)
{
    out.clear();
    auto add = [&out](Item const* item) { if (item) out.emplace_back(item, item->GetObjectGuid()); };
    for (int i = EQUIPMENT_SLOT_START; i < INVENTORY_SLOT_ITEM_END; ++i)
        add(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i));
    for (int i = KEYRING_SLOT_START; i < KEYRING_SLOT_END; ++i)
        add(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i));
    for (int i = BANK_SLOT_ITEM_START; i < BANK_SLOT_ITEM_END; ++i)
        add(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i));
    for (int i = INVENTORY_SLOT_BAG_START; i < INVENTORY_SLOT_BAG_END; ++i)
        if (Bag const* bag = dynamic_cast<Bag const*>(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i)))
            for (uint32 j = 0; j < bag->GetBagSize(); ++j)
                add(bag->GetItemByPos(j));
    for (int i = BANK_SLOT_BAG_START; i < BANK_SLOT_BAG_END; ++i)
        if (Bag const* bag = dynamic_cast<Bag const*>(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i)))
            for (uint32 j = 0; j < bag->GetBagSize(); ++j)
                add(bag->GetItemByPos(j));
}

bool Live(std::vector<std::pair<Item const*, ObjectGuid>> const& live, Item const* item, ObjectGuid const& guid)
{
    for (auto const& entry : live)
        if (entry.first == item)
            return entry.second == guid; // a new item at a freed one's address is not the cached item
    return false;
}

std::atomic<uint64> s_itemCacheStale{0};

void NoteStale(PlayerbotAI* ai, std::string const& value, uint32 dropped)
{
    uint64 const before = s_itemCacheStale.fetch_add(dropped, std::memory_order_relaxed);
    uint64 const all = before + dropped;
    // One line per drop for the first 1000, then at each power of two (temporary, register row 43).
    bool const log = all <= 1000 || (before ^ all) > before; // the top bit moved: a power of two was passed
    if (log)
        sLog.outString("TortoiseBots: item cache stale: %s bot=%s (%u dropped, %llu in all)", value.c_str(),
            ai->GetBot() ? ai->GetBot()->GetName() : "?", dropped, static_cast<unsigned long long>(all));
}
} // namespace

void ai::itemcache::DropStale(PlayerbotAI* ai, std::string const& value, Item*& item, std::vector<ObjectGuid>& guids)
{
    if (!item || guids.empty())
        return;
    Player* const bot = ai->GetBot();
    if (!bot)
        return;
    std::vector<std::pair<Item const*, ObjectGuid>> live;
    LiveItems(bot, live);
    if (Live(live, item, guids.front()))
        return;
    item = nullptr;
    guids.clear();
    NoteStale(ai, value, 1);
}

void ai::itemcache::DropStale(PlayerbotAI* ai, std::string const& value, std::list<Item*>& items,
    std::vector<ObjectGuid>& guids)
{
    if (items.empty() || guids.size() != items.size())
        return;
    Player* const bot = ai->GetBot();
    if (!bot)
        return;
    std::vector<std::pair<Item const*, ObjectGuid>> live;
    LiveItems(bot, live);
    uint32 dropped = 0;
    auto guid = guids.begin();
    for (auto it = items.begin(); it != items.end();)
    {
        if (*it && !Live(live, *it, *guid))
        {
            it = items.erase(it);
            guid = guids.erase(guid);
            ++dropped;
            continue;
        }
        ++it;
        ++guid;
    }
    if (dropped)
        NoteStale(ai, value, dropped);
}

static std::list<Item*> Find(PlayerbotAI* ai, std::string qualifier)
{
    std::list<Item*> result;
    Player* bot = ai->GetBot();
	IterateItemsMask mask = IterateItemsMask((uint8)IterateItemsMask::ITERATE_ITEMS_IN_EQUIP | (uint8)IterateItemsMask::ITERATE_ITEMS_IN_BAGS);
    result = ai->InventoryParseItems(qualifier, mask);
    return result;
}

uint32 ItemCountValue::Calculate()
{
    uint32 count = 0;
    std::list<Item*> items = Find(ai, qualifier);
    for (Item* item : items)
        count += item->GetCount();

    return count;
}

std::list<Item*> InventoryItemValue::CalculateItems()
{
    // Turn profile: which question is asked. One line per qualifier (item links, which carry an
    // item id, share one line), so the report shows who scans the bags 750 times a second
    // (run of 2026-12-14 07:11: 3% of bot time).
    uint16_t profSlot = 0;
    if (ai::turnprof::Active())
    {
        profSlot = ai::turnprof::Resolve(ai::turnprof::KIND_SECTION,
            qualifier.find("Hitem:") != std::string::npos ? std::string("inventory items by item link")
                : "inventory items '" + qualifier.substr(0, 24) + "'");
    }
    ai::turnprof::SectionScope profSection(profSlot, "inventory items other");
    return Find(ai, qualifier);
}

std::list<Item*> EquipedUsableTrinketValue::CalculateItems()
{
	std::list<Item*> trinkets;
	std::list<Item*> result;

	Player* bot = ai->GetBot();

	if (Item* trinket1 = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_TRINKET1))
		trinkets.push_back(trinket1);

	if (Item* trinket2 = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_TRINKET2))
		trinkets.push_back(trinket2);

	if (trinkets.empty())
		return result;

	for (Item * item : trinkets)
	{
		ItemPrototype const* proto = item->GetProto();

		for (uint8 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
		{
			if (proto->Spells[i].SpellTrigger == ITEM_SPELLTRIGGER_ON_USE &&
				proto->Spells[i].SpellId > 0 &&
                sServerFacade.IsSpellReady(bot, proto->Spells[i].SpellId))
			{
				result.push_back(item);
			}
		}
	}

	return result;
}
