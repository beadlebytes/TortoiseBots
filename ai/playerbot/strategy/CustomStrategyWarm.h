#pragma once

// T4.1: reads every custom strategy line at load (BotHostAdapter::OnStartup), so no bot turn queries them.
// Declared apart from CustomStrategy.h, which needs the strategy headers the host adapter does not include.
namespace ai
{
void WarmCustomStrategies();
}
