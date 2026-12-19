#include "BotGearAdapter.h"

#include "../runtime/BotGearService.h"
#include "../runtime/HostPerf.h"

namespace TortoiseBots {

BotGearAdapter::BotGearAdapter()
    : WorldScript("tortoisebots_bot_gear", { WORLDHOOK_ON_STARTUP, WORLDHOOK_ON_UPDATE, WORLDHOOK_ON_SHUTDOWN })
{
}

void BotGearAdapter::OnStartup()
{
    BotGearService::Instance().Load();
}

void BotGearAdapter::OnUpdate(uint32 diff)
{
    HostPerf::Scope timer(HostPerf::Gear); // "BOTPERF host"
    BotGearService::Instance().Update(diff);
}

void BotGearAdapter::OnShutdown()
{
}

} // namespace TortoiseBots
