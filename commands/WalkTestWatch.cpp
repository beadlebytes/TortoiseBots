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
#include <dbghelp.h>
#include <mutex>
#pragma comment(lib, "dbghelp.lib")

namespace TortoiseBots {
namespace BotCommands {
// WalkTest.cpp: true when this bot is in a walk test's landing stage; A's map and place.
bool WalkTestLandingOf(ObjectGuid bot, uint32& mapId, float& ax, float& ay);
}

namespace
{
// Function and line of a return address, from the PDB next to mangosd.exe (DbgHelp is not
// thread-safe: one lock round all of it).
std::mutex& SymLock()
{
    static std::mutex lock;
    return lock;
}
bool sNamesOn = false; // a PDB of this very mangosd.exe was found; else only offsets are logged

// Once, at registration (a first lookup can take seconds to load a PDB). Names only with a real
// PDB: without one SymFromAddr gives the nearest export with a huge displacement, a wrong name.
void InitSymbols()
{
    std::lock_guard<std::mutex> guard(SymLock());
    HANDLE const process = GetCurrentProcess();
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string folder = exePath;
    size_t const slash = folder.find_last_of("/\\");
    folder = slash == std::string::npos ? "." : folder.substr(0, slash);
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);
    if (!SymInitialize(process, folder.c_str(), FALSE))
        return;
    DWORD64 const base = reinterpret_cast<DWORD64>(GetModuleHandle(nullptr));
    if (!SymLoadModuleEx(process, nullptr, exePath, nullptr, base, 0, nullptr, 0))
        return;
    IMAGEHLP_MODULE64 info = {};
    info.SizeOfStruct = sizeof(info);
    sNamesOn = SymGetModuleInfo64(process, base, &info) && info.SymType == SymPdb;
    sLog.outString("TRAVELWALKTEST teleport watch: %s", sNamesOn ? "PDB found, stack frames are named" : "no PDB for mangosd.exe, stack frames as offsets only");
}

std::string Resolve(void* address)
{
    if (!sNamesOn)
        return "";
    std::lock_guard<std::mutex> guard(SymLock());
    HANDLE const process = GetCurrentProcess();
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256] = {};
    SYMBOL_INFO* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 255;
    DWORD64 displacement = 0;
    std::string out = SymFromAddr(process, reinterpret_cast<DWORD64>(address), &displacement, symbol) ? std::string(symbol->Name) : "?";
    IMAGEHLP_LINE64 line = {};
    line.SizeOfStruct = sizeof(line);
    DWORD lineDisplacement = 0;
    if (SymGetLineFromAddr64(process, reinterpret_cast<DWORD64>(address), &lineDisplacement, &line) && line.FileName)
    {
        std::string file = line.FileName;
        size_t const slash = file.find_last_of("/\\");
        out += " (" + (slash == std::string::npos ? file : file.substr(slash + 1)) + ":" + std::to_string(line.LineNumber) + ")";
    }
    return out;
}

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
        void* frames[16] = {};
        USHORT const count = CaptureStackBackTrace(1, 16, frames, nullptr);
        uintptr_t const base = reinterpret_cast<uintptr_t>(GetModuleHandle(nullptr));
        std::string stack;
        char one[32];
        for (USHORT i = 0; i < count; ++i)
        {
            uintptr_t const at = reinterpret_cast<uintptr_t>(frames[i]);
            snprintf(one, sizeof(one), at >= base ? " +0x%llx " : " abs0x%llx ", static_cast<unsigned long long>(at >= base ? at - base : at));
            stack += std::string(one) + Resolve(frames[i]) + ";";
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
    InitSymbols();
    new WalkTestTeleportWatch();
}
} // namespace TortoiseBots
