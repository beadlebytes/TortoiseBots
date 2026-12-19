#pragma once
#include "playerbot/strategy/AiObjectContext.h"
#include "runtime/T4ParallelAudit.h"
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <chrono>

#include "PvpValues.h"
#include "QuestValues.h"
#include "TrainerValues.h"
#include "VendorValues.h"
#include "TravelValues.h"
#include "LootValues.h"
#include "MountValues.h"
#include "playerbot/PlayerbotAI.h"

namespace ai
{
    class SharedValueContext : public NamedObjectContext<UntypedValue>
    {
    public:
        SharedValueContext() : NamedObjectContext(true)
        {
            creators["bg masters"] = [](PlayerbotAI* ai) { return new BgMastersValue(ai); };

            creators["item drop map"] = [](PlayerbotAI* ai) { return new ItemDropMapValue(ai); };
            creators["drop map"] = [](PlayerbotAI* ai) { return new DropMapValue(ai); };
            creators["item drop list"] = [](PlayerbotAI* ai) { return new ItemDropListValue(ai); };
            creators["entry loot list"] = [](PlayerbotAI* ai) { return new EntryLootListValue(ai); };
            creators["loot chance"] = [](PlayerbotAI* ai) { return new LootChanceValue(ai); };

            creators["vendor map"] = [](PlayerbotAI* ai) { return new VendorMapValue(ai); };
            creators["item vendor list"] = [](PlayerbotAI* ai) { return new ItemVendorListValue(ai); };

            creators["entry quest relation"] = [](PlayerbotAI* ai) { return new EntryQuestRelationMapValue(ai); };

            creators["quest guidp map"] = [](PlayerbotAI* ai) { return new QuestGuidpMapValue(ai); };
            creators["quest givers"] = [](PlayerbotAI* ai) { return new QuestGiversValue(ai); };

            creators["trainable spell map"] = [](PlayerbotAI* ai) { return new TrainableSpellMapValue(ai); };



            creators["entry travel purpose"] = [](PlayerbotAI* ai) { return new EntryTravelPurposeMapValue(ai); };
            creators["entry guidps"] = [](PlayerbotAI* ai) { return new EntryGuidpsValue(ai); };

            creators["full mount list"] = [](PlayerbotAI* ai) { return new FullMountListValue(ai); };

            creators["global string"] = [](PlayerbotAI* ai) { return new StringManualSetValue(ai); };
        }
    };


    class SharedObjectContext
    {
    public:
        SharedObjectContext() { valueContexts.Add(new SharedValueContext()); };

    public:
        virtual UntypedValue* GetUntypedValue(const std::string& name)
        {
            // The creators only need a PlayerbotAI to hand to the value they build (shared values are not
            // bound to a bot). Building and deleting a whole PlayerbotAI per lookup was pure churn, and the
            // values kept a dangling pointer to the deleted one. One never-freed placeholder instead, so the
            // pointer stays valid and nothing runs in a static destructor at shutdown.
            static PlayerbotAI* const placeholderAi = new PlayerbotAI();
            // T4.2 (WOW Desktop's scan): a new name inserts into the context's map (NamedObjectContext::Create).
            // The phase lock first (in the phase), then the miss lock always: a ThinkPool job (ChooseTravelTargetAction)
            // misses off the phase, on its own thread, at the same time as the world thread or a runner.
            T4_SERIAL();
            std::lock_guard<std::recursive_mutex> miss(m_missLock);
            return valueContexts.GetObject(name, placeholderAi);
        }

        // T4.2 (WOW Desktop's scan): one context for the process, read by every bot's turn, the parallel dungeon
        // turns too. Every shared value is a SingleCalculatedValue (calculated once, never again) but "global string"
        // (a manual set), and its Refresh marks it calculated before Calculate fills it. So a value is published
        // to `m_ready` only after its one calculation: a hit there (the usual case) takes a shared read lock and no
        // phase lock, and reads a finished value. A miss takes the phase lock (in the phase; outermost, recursive: a
        // shared value's Calculate may read another), then the miss lock (always: off-phase ThinkPool jobs miss too;
        // order phase -> miss, and a thread off the phase never takes the phase lock), inserts and calculates, then
        // publishes. A value of another type is not published (it would never be calculated); a value asked for again
        // inside its own calculation is returned as is, unpublished, so a half-built value is never published.
        // Rule: a shared value's Calculate takes no module lock (TravelMgr, RandomItemMgr, any mutex or T4_SERIAL) and
        // reads only core storages and other shared values. A module lock taken under the miss lock could deadlock
        // against a runner that holds it and misses (checked for all 15 shared values in 7176b5c39's review).
        template<class T>
        Value<T>* GetValue(const std::string& name)
        {
            {
                std::shared_lock<std::shared_mutex> read(m_readyLock);
                auto const it = m_ready.find(name);
                if (it != m_ready.end())
                    return dynamic_cast<Value<T>*>(it->second);
            }
            T4_SERIAL();
            std::unique_lock<std::recursive_mutex> miss(m_missLock, std::try_to_lock);
            if (!miss.owns_lock())
                LockMissTimed(miss, name);
            {
                std::shared_lock<std::shared_mutex> read(m_readyLock);
                auto const it = m_ready.find(name);
                if (it != m_ready.end())
                    return dynamic_cast<Value<T>*>(it->second);
            }
            UntypedValue* const untyped = GetUntypedValue(name);
            Value<T>* const value = dynamic_cast<Value<T>*>(untyped);
            if (!value)
                return nullptr;
            std::unordered_set<std::string>& calculating = Calculating();
            if (!calculating.insert(name).second)
                return value; // asked for again inside its own calculation: not published
            struct Done
            {
                std::unordered_set<std::string>& set;
                std::string const& name;
                ~Done() { set.erase(name); }
            } const done{ calculating, name };
            (void)value->GetRef(); // its one calculation, before it is published
            {
                std::unique_lock<std::shared_mutex> write(m_readyLock);
                m_ready.emplace(name, untyped);
            }
            return value;
        }

        template<class T>
        Value<T>* GetValue(const std::string& name, const std::string& param)
        {
            return GetValue<T>((std::string(name) + "::" + param));
        }

        template<class T>
        Value<T>* GetValue(const std::string& name, int32 param)
        {
            std::ostringstream out; out << param;
            return GetValue<T>(name, out.str());
        }
    protected:
        NamedObjectContextList<UntypedValue> valueContexts;
        // The miss lock was held by another thread (a first calculation, or a ThinkPool job's): wait, and log once per
        // name a wait over 50 ms (review of 9a5b23297: a cheap tripwire, not a measure).
        void LockMissTimed(std::unique_lock<std::recursive_mutex>& miss, std::string const& name)
        {
            auto const start = std::chrono::steady_clock::now();
            miss.lock();
            auto const waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (waitedMs > 50 && m_slowMissLogged.insert(name).second)
                sLog.outString("TortoiseBots: shared value miss waited %lld ms for the miss lock (%s)",
                    static_cast<long long>(waitedMs), name.c_str());
        }

        // The names this thread is calculating now (GetValue's re-entry guard).
        static std::unordered_set<std::string>& Calculating()
        {
            thread_local std::unordered_set<std::string> names;
            return names;
        }

        std::recursive_mutex m_missLock;
        std::unordered_set<std::string> m_slowMissLogged; // under m_missLock
        std::shared_mutex m_readyLock;
        std::unordered_map<std::string, UntypedValue*> m_ready; // calculated values by name (never erased)
    };
#define sSharedObjectContext MaNGOS::Singleton<SharedObjectContext>::Instance()
}