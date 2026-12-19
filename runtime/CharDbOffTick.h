#pragma once
// AiPlayerbot.CharDbOffTick (default 0; WOW Desktop's DB lens, 2026-12-18): the 542 s freeze was the AhBot seller
// repair's "SELECT COUNT(*) FROM characters WHERE account=" on the world tick (every AhBot.SellerRepairIntervalSeconds),
// queued behind a MyISAM table lock; the hire account scan's per-account "SELECT ... FROM characters WHERE account="
// stalled 62.8 s in the same window. 1: the seller repair runs until the sellers are ready (startup), then no more;
// the hire account pick reads the core's character cache (ObjectMgr::GetPlayerDataForAccount, loaded at startup and
// updated by CreateCharacter) instead of one query per account. Read once (FindConfigEntries, then mangosd.conf).
#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "Config/Config.h"
#include "Log.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace TortoiseBots {

inline bool CharDbOffTickOn()
{
    static bool const on = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("CharDbOffTick"))
            if (entry.first == "AiPlayerbot.CharDbOffTick")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.CharDbOffTick", "0");
        bool const read = !value.empty() && std::atoi(value.c_str()) != 0;
        sLog.outString("TortoiseBots: run switch AiPlayerbot.CharDbOffTick = %d", read ? 1 : 0);
        return read;
    }();
    return on;
}

// AiPlayerbot.BotOrderNoWaitMint (default 0; WOW Desktop's BOTPERF host, R135: botOrder max 245 ms): a `.bot make`
// creation that has to mint a fresh pool account no longer sleeps on the world thread (200 ms a try, up to 10) until
// the async account INSERT is visible. The mint is left pending, the order's next creation (500 ms later) looks once,
// and the entry waits in the queue meanwhile. Hires keep the old wait. Read once (FindConfigEntries, then the conf).
inline bool BotOrderNoWaitMintOn()
{
    static bool const on = []()
    {
        std::string value;
        for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries("BotOrderNoWaitMint"))
            if (entry.first == "AiPlayerbot.BotOrderNoWaitMint")
                value = entry.second;
        if (value.empty())
            value = sConfig.GetStringDefault("AiPlayerbot.BotOrderNoWaitMint", "0");
        bool const read = !value.empty() && std::atoi(value.c_str()) != 0;
        sLog.outString("TortoiseBots: run switch AiPlayerbot.BotOrderNoWaitMint = %d", read ? 1 : 0);
        return read;
    }();
    return on;
}

inline uint64_t CharDbNowMs()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

} // namespace TortoiseBots
