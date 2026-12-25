#pragma once
// Duel pairs outside the cities (AiPlayerbot.TownDuels; rules and log lines: TownDuelPolicy.h). World thread, once a
// second, and only while the switch is on or a pair is still open. A pair's bots hold a BotActivity::Duel lease, so no
// other service picks them; whoever takes one anyway (a player's claim, a run) ends the pair, and both go back to their
// own routine with nothing of this left on them.

#include "TownDuelPolicy.h"

#include <cstdint>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

class Player;

namespace TortoiseBots
{

class TownDuelService
{
public:
    static TownDuelService& Instance();

    // BotManager::OnWorldUpdate.
    void Update(uint32_t diff);

    // TownDuelAdapter, from any map's thread: a duel's end, and a player's death. Watching() is false while no pair is
    // open (an atomic count); the notes are kept only for an open pair's bots, behind their own mutex.
    static bool Watching();
    // The end of an open pair's duel also takes the pets' debuffs off both, right where the core takes the players' off.
    static void NoteDuelEnd(::Player* winner, ::Player* loser, uint32_t type);
    static void NoteDeath(uint32_t victim, uint32_t killerPlayer, bool killerIsCreature, std::string const& killerName);

private:
    TownDuelService() = default;

    struct Bot
    {
        uint32_t guid = 0;
        std::string name;
        TestAnchor::Spot point;  // its own side of the spot
        bool trip = false;       // our walk there is its travel target
        bool travelOnce = false; // we added "travel once"
        bool placing = false;    // the last steps
        bool placed = false;
        uint32_t placeMs = 0;
        float endX = 0.0f, endY = 0.0f;
    };
    struct Pair
    {
        uint32_t id = 0;
        TownDuel::Place place;
        TownDuel::Phase phase = TownDuel::Phase::Walk;
        uint32_t phaseMs = 0; // when it began
        int asker = 0;
        bool accepted = false;      // the challenge
        std::time_t duelStart = 0;  // the core's own, to tell the duel's debuffs from older ones
        uint32_t petDebuffs = 0;    // taken off and not logged yet
        bool sweep = false;         // Phase::After: look for late ones again
        Bot bot[2];
    };
    struct SpotClock
    {
        uint32_t dueMs = 0;
        uint32_t saidMs = 0; // the last "no pair" line
        bool set = false, said = false;
    };

    void ReadSwitches(uint32_t nowMs);
    void LogDeaths();
    void TryStart(TownDuel::Place const& place, uint32_t nowMs);
    bool Send(Bot& bot, ::Player* player, uint32_t nowMs);
    // These return false when the pair is done with.
    bool Step(Pair& pair, uint32_t nowMs);
    bool StepWalk(Pair& pair, ::Player* const (&players)[2], uint32_t nowMs);
    bool Ask(Pair& pair, ::Player* const (&players)[2], uint32_t nowMs);
    void Started(Pair& pair, ::Player* const (&players)[2], uint32_t nowMs);
    bool Ended(Pair& pair, ::Player* const (&players)[2], uint32_t winner, bool fled, uint32_t nowMs);
    bool CallOff(Pair& pair, TownDuel::Cancel reason, std::string const& who, uint32_t nowMs);
    bool Finish(Pair& pair, uint32_t nowMs);
    void Sweep(Pair& pair, ::Player* const (&players)[2]);
    void SayDebuffs(Pair& pair, ::Player* const (&players)[2]);
    void LogAfter(Pair const& pair, ::Player* const (&players)[2]);
    void LetGo(Bot& bot, uint32_t nowMs);
    void PauseSpot(std::string const& name, uint32_t nowMs);
    uint32_t OpenAt(std::string const& name, uint32_t exceptId) const;

    TownDuel::Settings m_settings;
    std::string m_spotsText;
    std::vector<TownDuel::Place> m_places;
    std::unordered_map<std::string, SpotClock> m_clocks; // by spot name
    std::vector<Pair> m_pairs;
    uint32_t m_nextId = 1;
    uint32_t m_sinceMs = 0;
    uint32_t m_readMs = 0;
    bool m_read = false;
};

} // namespace TortoiseBots
