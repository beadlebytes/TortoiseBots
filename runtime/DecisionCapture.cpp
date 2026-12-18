#include "DecisionCapture.h"

#include "../ai/playerbot/PlayerbotAIConfig.h"
#include "../host/ModuleLog.h"
#include "../host/ModuleVersion.h"

#include <cstdlib>
#include <filesystem>
#include <sstream>

namespace TortoiseBots
{

// RunTraceService::DirPath's rule: an absolute AiPlayerbot.DecisionCapture.Dir
// stands as written, a relative one is under LogsDir.
static std::string ResolvedDir(std::string const& dir)
{
    std::string const wanted = dir.empty() ? std::string("decisions") : dir;
    std::filesystem::path const path(wanted);
    if (path.is_absolute())
        return wanted;
    return sPlayerbotAIConfig.logsDirPath() + wanted;
}

// The capture filters live outside PlayerbotAIConfig.h like the run switches (FindConfigEntries, else sConfig).
static std::string CaptureKey(char const* key, char const* fallback)
{
    std::string const full = std::string("AiPlayerbot.DecisionCapture.") + key;
    std::string value;
    bool found = false;
    for (auto const& entry : sPlayerbotAIConfig.FindConfigEntries(std::string("DecisionCapture.") + key))
        if (entry.first == full)
        {
            value = entry.second;
            found = true;
        }
    if (!found)
        value = sConfig.GetStringDefault(full.c_str(), fallback);
    return value;
}

static std::vector<std::string> CaptureLeads(std::string const& list)
{
    std::vector<std::string> names;
    std::stringstream in(list);
    std::string name;
    while (std::getline(in, name, ','))
    {
        std::size_t const a = name.find_first_not_of(" 	");
        std::size_t const b = name.find_last_not_of(" 	");
        if (a == std::string::npos)
            continue;
        name = name.substr(a, b - a + 1);
        for (char& c : name)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        names.push_back(name);
    }
    return names;
}

DecisionCaptureSettings DecisionCaptureSettingsFromConfig()
{
    DecisionCaptureSettings settings;
    settings.enabled = sPlayerbotAIConfig.decisionCapture;
    settings.dir = ResolvedDir(sPlayerbotAIConfig.decisionCaptureDir);
    settings.module = BuildVersion();
    settings.segmentMiB = sPlayerbotAIConfig.decisionCaptureSegmentMiB;
    settings.captureMiB = sPlayerbotAIConfig.decisionCaptureCaptureMiB;
    settings.totalMiB = sPlayerbotAIConfig.decisionCaptureTotalMiB;
    settings.recordKiB = sPlayerbotAIConfig.decisionCaptureRecordKiB;
    settings.keyframeEvery = sPlayerbotAIConfig.decisionCaptureKeyframeEvery;
    std::string const leads = CaptureKey("Leads", "");
    settings.leads = CaptureLeads(leads);
    int const maxRuns = std::atoi(CaptureKey("MaxRuns", "0").c_str());
    settings.maxRuns = maxRuns > 0 ? static_cast<std::uint32_t>(maxRuns) : 0;
    if (settings.enabled)
        TB_LOG_BASIC("TortoiseBots: decision capture filters: leads %s, max runs %u",
            settings.leads.empty() ? "all" : leads.c_str(), settings.maxRuns);
    return settings;
}

DecisionCaptureService::DecisionCaptureService() : registry_(DecisionCaptureSettingsFromConfig())
{
    registry_.SetLog([](std::string const& message) { TB_LOG_BASIC("%s", message.c_str()); });
}

DecisionCaptureService& DecisionCaptureService::Instance()
{
    static DecisionCaptureService service;
    return service;
}

} // namespace TortoiseBots
