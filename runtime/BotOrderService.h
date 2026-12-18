#pragma once

// `.bot make`: runs one order of pool bots made to order (BotOrderPolicy.h has
// the grammar and the draw). One bot after another, on the world thread:
//   create the character on a managed pool account (as a hire's is made),
//   log it in as a pool bot, kit it once it is in the world (level, the
//   spec's premade talents, spells, skills, gear), put it where the order
//   says, and in create mode log it out again so it waits in the pool.
// Bounded: one creation every kCreateEveryMs, each bot given up after
// kStepTimeoutMs in a step. One order at a time; `.bot make status|stop`.

#include "BotOrderPolicy.h"

#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "ObjectGuid.h"

namespace ai
{
class WorldPosition;
}

namespace TortoiseBots
{

class BotOrderService
{
public:
    static BotOrderService& Instance();

    static constexpr uint32_t kCreateEveryMs = 500;
    static constexpr uint32_t kStepTimeoutMs = 90000;

    bool Running() const { return m_running; }
    // Starts the order (the picks are drawn already). Empty error: started.
    std::string Start(BotOrder::Request const& request, std::vector<BotOrder::Pick> const& picks, uint32_t seed);
    void Stop();
    std::string Status() const;
    void Update(uint32_t diff);

private:
    enum class Step : uint8_t { Queued, WaitWorld, WaitPlace, WaitFinish, Done, Failed };
    struct Entry
    {
        BotOrder::Pick pick;
        Step step = Step::Queued;
        uint32_t accountId = 0;
        ObjectGuid guid;
        std::string name;
        uint32_t stepMs = 0;      // time in the current step
        uint32_t placeMap = 0;    // map the bot is put on (WaitPlace)
        std::string why;          // Failed: the reason
    };

    void CreateNext();
    // kitBudget: kits left this tick (kitting is the heavy part, one a tick).
    void StepEntry(Entry& e, uint32_t diff, uint32_t& kitBudget);
    void Kit(Entry& e, class Player* bot);
    // Starts the move to the order's place; false: none (stays where it is).
    bool Place(Entry& e, class Player* bot);
    // timedOut: log out now even without played time (create mode).
    void Finish(Entry& e, class Player* bot, bool timedOut = false);
    void Fail(Entry& e, std::string const& why);
    void Report() const;

    BotOrder::Request m_request;
    std::vector<Entry> m_entries;
    std::vector<ai::WorldPosition*> m_zonePoints; // zone= : the zone's travel points, found on the first kit
    bool m_zonePointsLoaded = false;
    std::mt19937 m_rng;
    uint32_t m_seed = 0;
    uint32_t m_createMs = 0;
    size_t m_nextCreate = 0;
    bool m_running = false;
};

} // namespace TortoiseBots
