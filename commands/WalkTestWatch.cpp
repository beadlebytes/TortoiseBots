// pi-lens-ignore-file: all
// DIAGNOSTIC, temporary (diag/walktest-teleport-watch, 2026-12-15): which code teleports a
// walk-test bot elsewhere while its teleport to A is pending? Every teleport of a bot that the
// walk test holds in its landing stage, to a place over 40 yd from A, is logged with the bot's
// movement-info position, its transport and a stack of return addresses as offsets from the
// mangosd.exe base (resolve offline against the PDB). Remove once the caller is known.
#include "ScriptObjects.h"
#include "Player.h"
#include "Log.h"
#include "Timer.h"
#include <cmath>
#include <string>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace TortoiseBots {
namespace BotCommands {
// WalkTest.cpp: true when this bot is in a walk test's landing stage; A's map and place.
bool WalkTestLandingOf(ObjectGuid bot, uint32& mapId, float& ax, float& ay);
}

namespace
{
class WalkTestTeleportWatch : public PlayerScript
{
public:
    WalkTestTeleportWatch() : PlayerScript("tortoisebots_walktest_teleport_watch", { PLAYERHOOK_ON_BEFORE_TELEPORT }) {}

    void OnBeforeTeleport(Player* player, uint32 mapId, float x, float y, float z, float /*orientation*/) override
    {
        if (!player)
            return;
        uint32 aMap = 0;
        float ax = 0.0f, ay = 0.0f;
        if (!BotCommands::WalkTestLandingOf(player->GetObjectGuid(), aMap, ax, ay))
            return;
        if (mapId == aMap && std::sqrt((x - ax) * (x - ax) + (y - ay) * (y - ay)) <= 40.0f)
            return; // ours, or as good
        void* frames[24] = {};
        USHORT const count = CaptureStackBackTrace(1, 24, frames, nullptr);
        uintptr_t const base = reinterpret_cast<uintptr_t>(GetModuleHandle(nullptr));
        std::string stack;
        char one[32];
        for (USHORT i = 0; i < count; ++i)
        {
            uintptr_t const at = reinterpret_cast<uintptr_t>(frames[i]);
            snprintf(one, sizeof(one), at >= base ? " +0x%llx" : " abs0x%llx", static_cast<unsigned long long>(at >= base ? at - base : at));
            stack += one;
        }
        sLog.outString("TRAVELWALKTEST other teleport bot=%s to map %u (%.1f %.1f %.1f) while landing at A (%.1f %.1f); at (%.1f %.1f %.1f), movement info (%.1f %.1f %.1f), "
            "transport=%s, being teleported=%s, ms=%u; stack (mangosd.exe offsets):%s",
            player->GetName(), mapId, x, y, z, ax, ay, player->GetPositionX(), player->GetPositionY(), player->GetPositionZ(),
            player->m_movementInfo.pos.x, player->m_movementInfo.pos.y, player->m_movementInfo.pos.z, player->GetTransport() ? "yes" : "no",
            player->IsBeingTeleported() ? "yes" : "no", WorldTimer::getMSTime(), stack.c_str());
    }
};
} // namespace

void RegisterWalkTestTeleportWatch()
{
    new WalkTestTeleportWatch();
}
} // namespace TortoiseBots
