#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/strategy/ItemVisitors.h"

namespace ai
{
    // T4r (planner pick a): a cached Item* outlives the item. Using or destroying the last of a stack deletes the Item
    // at once (core Item.cpp), and a read of the cached value later in the same second returned the freed pointer.
    // Each item's guid is kept beside it; a cached read checks the list against the bot's items in one pass over its
    // slots (pointer and guid both, no dereference of a cached pointer) and drops what is gone, with a count and an
    // "item cache stale:" line (telemetry register row 43, temporary).
    namespace itemcache
    {
        void Capture(Item* item, std::vector<ObjectGuid>& guids);
        void Capture(std::list<Item*> const& items, std::vector<ObjectGuid>& guids);
        void DropStale(PlayerbotAI* ai, std::string const& value, Item*& item, std::vector<ObjectGuid>& guids);
        void DropStale(PlayerbotAI* ai, std::string const& value, std::list<Item*>& items,
            std::vector<ObjectGuid>& guids);
    }

    template <class T>
    class ItemCalculatedValue : public CalculatedValue<T>
    {
    public:
        ItemCalculatedValue(PlayerbotAI* ai, std::string name = "value", int checkInterval = 1)
            : CalculatedValue<T>(ai, name, checkInterval) {}

        T Get() override { this->Refresh(); Check(); return this->value; }
        typename Value<T>::RefType GetRef() override { this->Refresh(); Check(); return this->value; }
        T LazyGet() override
        {
            if (!this->lastCheckTime)
                return Get();
            Check();
            return this->value;
        }
        void Set(T v) override { this->value = v; itemcache::Capture(this->value, m_guids); m_fresh = true; }

    protected:
        virtual T CalculateItems() = 0;
        T Calculate() final
        {
            T v = CalculateItems();
            itemcache::Capture(v, m_guids);
            m_fresh = true;
            return v;
        }

    private:
        void Check()
        {
            if (m_fresh)
            {
                m_fresh = false; // calculated in this read: every pointer is live
                return;
            }
            itemcache::DropStale(this->ai, this->getName(), this->value, m_guids);
        }
        std::vector<ObjectGuid> m_guids;
        bool m_fresh = false;
    };

    class ItemCountValue : public Uint32CalculatedValue, public Qualified
	{
	public:
        ItemCountValue(PlayerbotAI* ai, std::string name = "item count") : Uint32CalculatedValue(ai, name), Qualified() {}
        virtual uint32 Calculate() override;
	};

    class InventoryItemValue : public ItemCalculatedValue<std::list<Item*> >, public Qualified
    {
    public:
        InventoryItemValue(PlayerbotAI* ai, std::string name = "inventory items") : ItemCalculatedValue<std::list<Item*> >(ai, name), Qualified() {}
        virtual std::list<Item*> CalculateItems() override;
    };

    class InventoryItemIdValue : public CalculatedValue<std::list<uint32> >, public Qualified
    {
    public:
        InventoryItemIdValue(PlayerbotAI* ai, std::string name = "inventory item ids") : CalculatedValue<std::list<uint32> >(ai, name), Qualified() {}
        virtual std::list<uint32> Calculate() override { std::list<uint32> retVal;  for (auto& item : AI_VALUE2(std::list<Item*>, "inventory items", getQualifier())) { ItemPrototype const* proto = item->GetProto();  retVal.push_back(proto->ItemId);} return retVal;};
    };

    class EquipedUsableTrinketValue : public ItemCalculatedValue<std::list<Item*> >, public Qualified
    {
    public:
        EquipedUsableTrinketValue(PlayerbotAI* ai) : ItemCalculatedValue<std::list<Item*> >(ai), Qualified() {}
        virtual std::list<Item*> CalculateItems() override;
    };
}
