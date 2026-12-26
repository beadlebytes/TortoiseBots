#pragma once
// Pool bots that help at a timed event (AiPlayerbot.EventHelpers, 0 = off). The event modules ask through the help request
// in the core's WorldEventShared.h; this service picks the bots and answers how many come and how many are there. The rules
// are in EventHelpPolicy.h. Parked ones land out of sight and walk in; those who are there make a party, the tank leads,
// and they wait for the event and a player. A helper has the same claim as a bot of a quest pair (BotActivity::OpenGroup), but its own crew,
// caps and end: the quest pairs do not count it. Without that core file the service does nothing.
// World thread only (the request list has its own lock).

#include "EventHelpPolicy.h"

#include <cstdint>
#include <string>
#include <vector>

class Map;
class Player;
class PlayerbotAI;
class Unit;

namespace TortoiseBots
{

class EventHelpService
{
public:
    static EventHelpService& Instance();

    void Update(uint32_t diff); // from BotManager::OnWorldUpdate; works once a second

private:
    struct Helper
    {
        uint32_t guid = 0;
        std::string name;
        uint32_t level = 0;
        EventHelp::Role role = EventHelp::Role::Damage;
        bool parked = false;  // still on paper
        bool claimed = false; // by us; then what is below holds
        bool trip = false;    // our walk to the gather point is its trip
        bool travelOnce = false; // we added "travel once"
        bool arrived = false; // has been at the gather point
        bool held = false;    // its turns are held while it waits
        std::vector<std::string> strategies; // before the claim
        uint32_t goneMs = 0, farMs = 0, landMs = 0;
        uint32_t landTries = 0;
        size_t place = 0; // EventHelp::ArriveYards
        uint32_t cls = 0;
        bool fromPaper = false; // it was parked when it was picked
        uint32_t pickedMs = 0;  // server time
        int seconds = -1;       // from the pick to the arrival
        uint32_t deaths = 0;
        bool dead = false;
        bool leaves = false;    // as soon as nobody of the party is between two maps (WaitsForMate)
        uint64_t target = 0;    // ordered last ...
        uint32_t orderMs = 0;   // ... at this server time
    };
    struct Crew
    {
        EventHelp::Request request; // as last read
        std::vector<Helper> helpers;
        uint32_t pickMs = 0; // of the last look for helpers
        bool looked = false;
        uint32_t looks = 0; // that found nobody
        EventHelp::Refuse refused = EventHelp::Refuse::None; // said in the log already
        uint32_t there = 0;
        uint32_t groupId = 0; // the party we made; 0: none
        uint32_t noLandMs = 0; // no parked ones are picked for so long
        size_t places = 0;
        bool joinFailed = false; // said in the log already
        bool fighting = false;
        bool fought = false;
        bool won = false;        // EventHelp::IsWon
        int thereAtStart = -1;   // -1: it has not started
        uint32_t deaths = 0;
        EventHelp::End ending = EventHelp::End::None; // it is over; who is still in its fight finishes that
        uint32_t endedMs = 0;
    };

    void ReadSwitch(uint32_t nowMs);
    void KeepHelpers(Crew& crew, uint32_t passedMs, uint32_t nowMs);
    static bool WaitsForMate(Crew const& crew, size_t self);
    void Look(Crew& crew, int64_t now);
    void Bring(uint32_t passedMs, uint32_t nowMs); // one parked helper at a time, over all crews
    void Move(Crew& crew, Helper& helper, int64_t now, uint32_t nowMs);
    bool Walk(Crew const& crew, Helper& helper, ::Player* bot, int64_t now, uint32_t nowMs);
    void EndWalk(Helper& helper, ::PlayerbotAI* ai, uint32_t nowMs);
    static void EndStrike(Helper& helper, ::PlayerbotAI* ai);
    void Gather(Crew& crew, int64_t now);
    bool IsHere(Crew const& crew, ::Unit* enemy) const;
    bool EnemyHere(Crew const& crew) const; // one of them, alive
    std::vector<EventHelp::Enemy> LookAtEnemies(Crew& crew, ::Map* map, ::Player const* healer) const;
    void Fight(Crew& crew, uint32_t nowMs);
    void Row(Crew const& crew, Helper const& helper, char const* what, char const* end) const;
    bool Finish(Crew& crew, uint32_t passedMs, uint32_t nowMs); // true: nobody is left
    bool Claim(Helper& helper) const; // or renews it
    void LetGo(Crew const& crew, Helper& helper, char const* why, uint32_t nowMs);
    uint32_t CountThere(Crew const& crew) const;
    uint32_t Used() const;
    bool IsHelper(uint32_t guid) const;

    EventHelp::Settings m_settings;
    std::string m_settingsText;
    std::vector<Crew> m_crews;
    uint32_t m_sinceMs = 0;
    uint32_t m_readMs = 0;
    bool m_read = false;
};

} // namespace TortoiseBots
