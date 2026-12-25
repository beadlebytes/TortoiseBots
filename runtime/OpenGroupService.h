#pragma once
// Pairs of free bots with the same open kill or drop quest, near a player (AiPlayerbot.OpenGroupQuest; rules and rows:
// OpenGroupPolicy.h). World thread, once a second, and only while the switch is on or a pair is still open. A real pair's
// bots are in one party and hold a BotActivity::OpenGroup lease, so no other service picks them; whoever takes one anyway
// (a player's claim, a run) ends the pair. The leader's trip is ours, the other one follows. A watched pair is only looked
// at: no lease, no party, no trip.

#include "OpenGroupPolicy.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class Player;
class WorldPacket;

namespace ai
{
class TravelDestination;
class WorldPosition;
}

namespace TortoiseBots
{

class OpenGroupService
{
public:
    using Two = std::array<::Player*, 2>; // 0: the leader

    static OpenGroupService& Instance();

    // BotManager::OnWorldUpdate.
    void Update(uint32_t diff);

    // OpenGroupAdapter, from any map's thread. Watching() is false while no pair is open (an atomic count); the notes are
    // kept only for an open pair's bots, behind their own mutex.
    static bool Watching();
    static void NoteKill(uint32_t killer, bool elite);
    static void NoteDeath(uint32_t victim);

    // BotPacketAdapter, world thread, before the core handles a real player's group invite: a pair with the invited bot
    // ends here, so the invite goes through.
    void OnPlayerInvite(::Player* player, WorldPacket const& packet);

private:
    OpenGroupService() = default;

    struct Near // a player or a test anchor
    {
        uint64_t key = 0;
        uint32_t map = 0;
        float x = 0.0f, y = 0.0f;
    };
    struct Goal
    {
        ai::TravelDestination* destination = nullptr; // the travel table's own, there as long as the server runs
        ai::WorldPosition* point = nullptr;
        uint32_t objective = 0;
        float yards = 0.0f; // from the player, when it was picked
    };
    struct Bot
    {
        uint32_t guid = 0;
        OpenGroup::BotText text;
        uint32_t deadSinceMs = 0;
        bool dead = false;
        std::vector<uint32_t> elites; // the ones it fought, each once
        bool wander = false;      // we added "wander"
        std::vector<std::string> strategies; // before the party
    };
    struct Pair
    {
        uint32_t id = 0;
        bool real = false;
        uint64_t nearKey = 0; // the player it was made for
        uint32_t quest = 0;
        uint32_t groupId = 0;
        Bot bot[2]; // 0: the leader
        Goal goal;
        std::vector<ai::WorldPosition*> used;
        std::vector<uint32_t> elitesOn; // the elites after one of the two (or its pet) at the last look
        OpenGroup::Life life;
        uint32_t startMs = 0, arrivedMs = 0;
        uint32_t killMs = 0;  // the last kill; before the first one the arrival, or the start
        uint32_t pointMs = 0; // at this point since; 0: on the way
        uint32_t goneMs = 0, lostMs = 0, goalSets = 0;
        uint32_t errandMs = 0;
        bool errand = false;
        bool noTarget = false;
    };

    void ReadSwitches(uint32_t nowMs);
    void TakeNotes(uint32_t nowMs);
    void Match(std::vector<Near> const& players, uint32_t nowMs);
    void MatchAt(Near const& player, std::vector<::Player*> const& bots, uint32_t& lookups, uint32_t nowMs);
    void Start(Near const& player, Two const& bots, uint32_t quest, Goal const& goal, float apart, uint32_t nowMs);
    bool Join(Pair& pair, Two const& bots);
    bool Step(Pair& pair, std::vector<Near> const& players, uint32_t passedMs, uint32_t nowMs); // false: the pair is over
    void Lead(Pair& pair, Two const& bots, std::vector<Near> const& players, uint32_t nowMs);
    void SetGoal(Pair& pair, ::Player* leader, uint32_t nowMs);
    void Finish(Pair& pair, OpenGroup::End end, std::vector<Near> const& players, uint32_t nowMs);
    void LetGo(Pair& pair, int which, uint32_t nowMs);
    void SayMinute(uint32_t nowMs);

    OpenGroup::Settings m_settings;
    std::string m_settingsText;
    OpenGroup::Minute m_minute;
    std::vector<Pair> m_pairs;
    std::unordered_map<uint32_t, uint32_t> m_restSince;   // when a bot's last pair ended
    std::unordered_map<uint64_t, uint32_t> m_noGoalSince; // two bots without a target for both
    uint32_t m_nextId = 1;
    uint32_t m_sinceMs = 0, m_matchMs = 0, m_readMs = 0, m_minuteMs = 0;
    bool m_read = false;
};

} // namespace TortoiseBots
