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
    // `.bot make login` (T7): logs an offline pool bot back in by name, where it logged out (its party and instance
    // binds are the core's). Empty: the login started ("make login: <name> logged in" follows once it is in the
    // world); else the reason it was refused. `park`: parked once registered (BotManager::ParkBot).
    std::string Relogin(std::string const& name, bool park);
    // `.bot relog` (K3 canary hook): logs an online pool bot out, then back in by Relogin once it has left the world.
    // Empty: the logout started ("bot relog: <name> logged out, login started", then "bot relog: <name> back in the
    // world ..." follow); else the reason it was refused. A run's lead going out releases its binding (LeadLeft); the
    // driver binds again.
    std::string RelogBot(std::string const& name);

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

    // Logins `.bot make login` started, watched until the bot is in the world (kStepTimeoutMs at most).
    struct Relog
    {
        ObjectGuid guid;
        std::string name;
        uint32_t ms = 0;
        bool relog = false; // `.bot relog`: its own "bot relog:" lines
    };
    std::vector<Relog> m_relogs;
    void UpdateRelogs(uint32_t diff);

    // `.bot relog` logouts, watched until the bot has left the world (kStepTimeoutMs at most), then Relogin.
    struct RelogOut
    {
        ObjectGuid guid;
        std::string name;
        uint32_t ms = 0;
    };
    std::vector<RelogOut> m_relogOuts;
    void UpdateRelogOuts(uint32_t diff);

    BotOrder::Request m_request;
    std::vector<Entry> m_entries;
    std::vector<ai::WorldPosition*> m_zonePoints; // zone= : the zone's travel points, found on the first kit
    bool m_zonePointsLoaded = false;
    std::mt19937 m_rng;
    uint32_t m_seed = 0;
    uint32_t m_createMs = 0;
    size_t m_nextCreate = 0;
    bool m_running = false;

    // Where a `.bot make` world tick goes (WOW Desktop's BOTPERF host: botOrder max 245 ms). One "bot make cost:"
    // line a minute while an order runs, and one at its end. Log only.
    struct CostPart
    {
        uint32_t calls = 0;
        uint64_t totalUs = 0;
        uint64_t maxUs = 0;
        void Add(uint64_t us) { ++calls; totalUs += us; if (us > maxUs) maxUs = us; }
    };
    CostPart m_costCreate;      // CreateNext: the account pick, the character create, the login start
    CostPart m_costKit;         // Kit: provisioning, skills, tools, mounts, autogear, SaveToDB
    CostPart m_costPlace;       // Place
    uint32_t m_mintWaits = 0;   // creations put back while a fresh account is written (BotOrderNoWaitMint)
    uint32_t m_costLineMs = 0;
    void CostLine(char const* when);
};

} // namespace TortoiseBots
