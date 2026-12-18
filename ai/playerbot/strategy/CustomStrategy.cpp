
#include "playerbot/playerbot.h"
#include "runtime/T4ParallelAudit.h"
#include "CustomStrategy.h"
#include "CustomStrategyWarm.h"
#include <memory>
#include <mutex>
#include <regex>

using namespace ai;

std::map<std::string, std::string> CustomStrategy::actionLinesCache;

namespace
{
// T4.1: every line of ai_playerbot_custom_strategy by (name, owner), read at load (CustomStrategy::WarmAll) and
// after an edit (ForgetCached), never by a bot's turn. The old lazy map (loadedLines) was filled by the first turn
// that built the strategy, with a character-DB query on a worker thread, and written from worker threads with no
// lock. Every read and write here holds the mutex; a rebuild copies its lines out.
typedef std::pair<std::string, uint32> LinesKey;
struct CustomLines
{
    std::mutex lock;
    std::map<LinesKey, std::list<std::string>> lines;
    bool warmed = false;
};

CustomLines& Lines()
{
    static CustomLines lines;
    return lines;
}

// The rows of one strategy name (every owner), or of all when name is null, by (name, owner) in idx order.
std::map<LinesKey, std::list<std::string>> ReadLines(std::string const* name)
{
    std::map<LinesKey, std::list<std::string>> read;
    QueryResult* results = nullptr;
    if (name)
    {
        std::string safeName = *name;
        CharacterDatabase.escape_string(safeName);
        results = CharacterDatabase.PQuery("SELECT name, owner, action_line FROM ai_playerbot_custom_strategy "
            "WHERE name = '%s' ORDER BY owner, idx", safeName.c_str());
    }
    else
        results = CharacterDatabase.Query("SELECT name, owner, action_line FROM ai_playerbot_custom_strategy "
            "ORDER BY name, owner, idx");
    std::unique_ptr<QueryResult> results_guard(results);
    if (results)
    {
        do
        {
            Field* fields = results->Fetch();
            read[LinesKey(fields[0].GetCppString(), fields[1].GetUInt32())].push_back(fields[2].GetCppString());
        } while (results->NextRow());
    }
    return read;
}
}

void ai::WarmCustomStrategies()
{
    CustomStrategy::WarmAll();
}

void CustomStrategy::WarmAll()
{
    std::map<LinesKey, std::list<std::string>> read = ReadLines(nullptr);
    std::size_t lineCount = 0;
    for (auto const& entry : read)
        lineCount += entry.second.size();
    std::size_t const strategies = read.size();
    {
        CustomLines& all = Lines();
        std::lock_guard<std::mutex> guard(all.lock);
        all.lines = std::move(read);
        all.warmed = true;
    }
    sLog.outString("TortoiseBots: T4: custom strategies read at load (%u strategy/owner pairs, %u lines)",
        uint32(strategies), uint32(lineCount));
}

NextAction* toNextAction(std::string action)
{
    std::vector<std::string> tokens = split(action, '!');
    if (tokens.size() == 2 && !tokens[0].empty())
        return new NextAction(tokens[0], atof(tokens[1].c_str()));
    else if (tokens.size() == 1 && !tokens[0].empty())
        return new NextAction(tokens[0], ACTION_NORMAL);

    sLog.outError("Invalid action '%s'", action.c_str());
    return NULL;
}

NextAction** toNextActionArray(std::string actions)
{
    std::vector<std::string> tokens;
    tokens.push_back("");
    int stack = 0;
    for (char a : actions)
    {
       if (a == '{') ++stack;
       if (a == '}') --stack;
       if (a == ',' && stack == 0) tokens.push_back("");
       tokens.back() += a;
    }

    NextAction** res = new NextAction*[tokens.size() + 1];
    int index = 0;
    for (std::vector<std::string>::iterator i = tokens.begin(); i != tokens.end(); ++i)
    {
        NextAction* na = toNextAction(*i);
        if (na)
            res[index++] = na;
    }
	res[index++] = NULL;
    return res;
}

TriggerNode* toTriggerNode(std::string actionLine)
{
    std::vector<std::string> tokens = split(actionLine, '>');
    if (tokens.size() == 2)
        return new TriggerNode(tokens[0], toNextActionArray(tokens[1]));

    sLog.outError("Invalid action line '%s'", actionLine.c_str());
    return NULL;
}

void CustomStrategy::InitNonCombatTriggers(std::list<TriggerNode*> &triggers)
{
    if (actionLines.empty())
    {
        // Read only (find, never operator[]): nothing in the tree fills actionLinesCache.
        std::map<std::string, std::string>::const_iterator const authored = actionLinesCache.find(qualifier);
        if (authored == actionLinesCache.end() || authored->second.empty())
        {
            // The bot's own lines, else the shared (owner 0) ones, from the lines read at load.
            uint32 const owner = (uint32)ai->GetBot()->GetGUIDLow();
            bool warmed = false;
            {
                CustomLines& all = Lines();
                std::lock_guard<std::mutex> guard(all.lock);
                warmed = all.warmed;
                std::map<LinesKey, std::list<std::string>>::const_iterator found = all.lines.find(LinesKey(qualifier, owner));
                if (found == all.lines.end())
                    found = all.lines.find(LinesKey(qualifier, 0));
                if (found != all.lines.end())
                    this->actionLines = found->second;
            }
            // Not read at load (a missed warm-up): the old queries, still marked for the audit.
            if (!warmed)
            {
                LoadActionLines(owner);
                if (this->actionLines.empty())
                    LoadActionLines(0);
            }
        }
        else
        {
            std::vector<std::string> tokens = split(authored->second, '\n');
            std::regex tpl("\\(NULL,\\s*'.+',\\s*'(.+)'\\)(,|;)");
            for (std::vector<std::string>::iterator i = tokens.begin(); i != tokens.end(); ++i)
            {
                std::string line = *i;
                for (std::sregex_iterator j = std::sregex_iterator(line.begin(), line.end(), tpl); j != std::sregex_iterator(); ++j)
                {
                    std::smatch match = *j;
                    std::string actionLine = match[1].str();
                    if (!actionLine.empty())
                        this->actionLines.push_back(actionLine);
                }
            }
        }
    }

    for (std::list<std::string>::iterator i = actionLines.begin(); i != actionLines.end(); ++i)
    {
        TriggerNode* tn = toTriggerNode(*i);
        if (tn)
            triggers.push_back(tn);
    }
}

void CustomStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    InitNonCombatTriggers(triggers);
}

void CustomStrategy::LoadActionLines(uint32 owner)
{
    std::string safeQualifier = qualifier;
    CharacterDatabase.escape_string(safeQualifier);
    T4_GUARD("db CustomStrategy.cpp:120");
    auto results = CharacterDatabase.PQuery("SELECT action_line FROM ai_playerbot_custom_strategy WHERE name = '%s' and owner = '%u' order by idx",
            safeQualifier.c_str(), owner);
    std::unique_ptr<QueryResult> results_guard(results);
    if (results)
    {
        do
        {
            Field* fields = results->Fetch();
            std::string action = fields[0].GetString();
            this->actionLines.push_back(action);
        } while (results->NextRow());
    }
}

void CustomStrategy::Reset()
{
    actionLines.clear();
    std::map<std::string, std::string>::iterator const authored = actionLinesCache.find(qualifier);
    if (authored != actionLinesCache.end())
        authored->second.clear();
    ForgetCached(qualifier);
}

// Called when the lines behind a qualifier change, so the next rebuild reads
// them again rather than serving what was true before the edit.
void CustomStrategy::ForgetCached(std::string const& forQualifier)
{
    // The edit's own turn (CustomStrategyEditAction, which queries and writes the same table): read the name again.
    T4_GUARD("db CustomStrategy.cpp ForgetCached");
    std::map<LinesKey, std::list<std::string>> read = ReadLines(&forQualifier);
    CustomLines& all = Lines();
    std::lock_guard<std::mutex> guard(all.lock);
    for (std::map<LinesKey, std::list<std::string>>::iterator i = all.lines.begin(); i != all.lines.end();)
    {
        if (i->first.first == forQualifier)
            i = all.lines.erase(i);
        else
            ++i;
    }
    for (auto& entry : read)
        all.lines[entry.first] = std::move(entry.second);
}
