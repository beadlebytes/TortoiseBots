#pragma once

#include <cstdint>

#include "EliteStepAwayPolicy.h"

namespace ai
{
    // The elites a solo pool bot is meeting, for the EliteAvoid rows in bot_events.csv: each kind of row is
    // written once per meeting. A meeting ends when the elite was not seen in range for ELITE_MEETING_END_MS.
    constexpr std::uint32_t ELITE_MEETING_END_MS = 10000;
    // An elite that saw the bot still counts as seeing it this long after the line breaks, so a step away is not stopped
    // halfway round a corner.
    constexpr std::uint32_t ELITE_SIGHT_HOLD_MS = 3000;
    // "campfree" rows: at most one per bot in this time.
    constexpr std::uint32_t ELITE_CAMP_FREE_MS = 60000;

    enum class EliteMeetingRow : std::uint8_t
    {
        Seen = 1,   // the elite came into the start range
        Moved = 2,  // the bot stepped away
        Failed = 4, // it tried and found no way
        OnBot = 8,  // the elite attacks the bot or its pet
        Hidden = 16,  // in the start range, but no step away: it does not see the bot
        PickFree = 32 // a mob in its range was picked to grind: it does not see the mob
    };

    inline char const* EliteMeetingRowName(EliteMeetingRow row)
    {
        switch (row)
        {
            case EliteMeetingRow::Seen: return "seen";
            case EliteMeetingRow::Moved: return "moved";
            case EliteMeetingRow::Failed: return "failed";
            case EliteMeetingRow::OnBot: return "onbot";
            case EliteMeetingRow::Hidden: return "hidden";
            case EliteMeetingRow::PickFree: return "pickfree";
        }
        return "?";
    }

    // Which elites saw the bot in the last ELITE_SIGHT_HOLD_MS. Decides the step away, so it does not depend on the log.
    class EliteSightHold
    {
    public:
        // los: the line is clear now. True: the elite counts as seeing the bot.
        bool Sees(std::uint64_t elite, bool los, std::uint32_t nowMs)
        {
            Sight* slot = nullptr;
            for (Sight& s : sights)
                if (s.elite == elite)
                    slot = &s;
            if (!los)
                return slot && nowMs - slot->lastMs <= ELITE_SIGHT_HOLD_MS;
            if (!slot)
            {
                slot = &sights[0];
                for (Sight& s : sights)
                {
                    if (!s.elite)
                    {
                        slot = &s;
                        break;
                    }
                    if (nowMs - s.lastMs > nowMs - slot->lastMs)
                        slot = &s;
                }
                slot->elite = elite;
            }
            slot->lastMs = nowMs;
            return true;
        }

    private:
        struct Sight
        {
            std::uint64_t elite = 0;
            std::uint32_t lastMs = 0;
        };
        Sight sights[8];
    };

    class EliteMeetings
    {
    public:
        EliteSightHold sight;
        EliteStepAway::Round stepAway; // AiPlayerbot.EliteAvoidRetrySec

        // True: a "campfree" row may be written now.
        bool NoteCampFree(std::uint32_t nowMs)
        {
            if (campFreeNoted && nowMs - campFreeMs < ELITE_CAMP_FREE_MS)
                return false;
            campFreeNoted = true;
            campFreeMs = nowMs;
            return true;
        }

        // The elite is in range now. True: this row was not written yet in this meeting. A full table drops the
        // meeting seen longest ago.
        bool Note(std::uint64_t elite, EliteMeetingRow row, std::uint32_t nowMs)
        {
            Meeting* slot = nullptr;
            for (Meeting& m : meetings)
                if (m.elite == elite)
                    slot = &m;
            if (!slot)
            {
                slot = &meetings[0];
                for (Meeting& m : meetings)
                {
                    if (!m.elite)
                    {
                        slot = &m;
                        break;
                    }
                    if (nowMs - m.lastMs > nowMs - slot->lastMs)
                        slot = &m;
                }
                *slot = Meeting{elite, nowMs, 0};
            }
            else if (nowMs - slot->lastMs > ELITE_MEETING_END_MS)
                slot->rows = 0;
            slot->lastMs = nowMs;
            std::uint8_t const bit = static_cast<std::uint8_t>(row);
            if (slot->rows & bit)
                return false;
            slot->rows = static_cast<std::uint8_t>(slot->rows | bit);
            return true;
        }

    private:
        struct Meeting
        {
            std::uint64_t elite = 0;
            std::uint32_t lastMs = 0;
            std::uint8_t rows = 0;
        };
        Meeting meetings[8];
        std::uint32_t campFreeMs = 0;
        bool campFreeNoted = false;
    };
}
