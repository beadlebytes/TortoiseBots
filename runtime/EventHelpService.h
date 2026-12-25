#pragma once
// Pool bots that help at a timed event (AiPlayerbot.EventHelpers, 0 = off). The event modules ask through the help request
// in the core's WorldEventShared.h; this service picks the bots and answers how many come and how many are there. The rules
// are in EventHelpPolicy.h. A helper has the same claim as a bot of a quest pair (BotActivity::OpenGroup), but its own crew,
// caps and end: the quest pairs do not count it. Without that core file the service does nothing.
// World thread only (the request list has its own lock).

#include "EventHelpPolicy.h"

#include <cstdint>
#include <string>
#include <vector>

class Player;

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
        bool parked = false; // still on paper
        uint32_t goneMs = 0;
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
    };

    void ReadSwitch(uint32_t nowMs);
    void KeepHelpers(Crew& crew, uint32_t passedMs);
    void Look(Crew& crew, int64_t now);
    bool Claim(Helper const& helper) const;
    void Release(Helper const& helper) const;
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
