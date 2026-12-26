#pragma once
// More bots near a player in a town (AiPlayerbot.LivingNearTowns): each listed town has a multiplier for LivingNearMin and
// LivingNearMax. An empty list: LivingNearCityMin/Max/Zones decide, as before (Director::BandFor). A filled one replaces them.
// Which town a place belongs to is the server's own area id, the area first and then its zone. World thread only.

#include "PopulationDirector.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace TortoiseBots {
namespace TownCrowd {

constexpr double kMaxMultiplier = 20.0;
constexpr uint32_t kMaxBots = 200; // for one player, as LivingNearMax: a safety limit, not a setting

enum class HubSide : uint8_t { Neutral, Alliance, Horde };
inline char const* HubSideName(HubSide side)
{
    return side == HubSide::Alliance ? "A" : side == HubSide::Horde ? "H" : "N";
}

struct Town
{
    std::string name;          // as written in the list, only to read
    std::vector<uint32_t> ids; // areas or zones
    double multiplier = 1.0;
    HubSide side = HubSide::Neutral;
};

struct List
{
    bool on = false; // something is written in it, usable or not
    std::vector<Town> towns;
    std::map<uint32_t, size_t> byId;  // area or zone: index in towns
    std::vector<std::string> leftOut; // "<entry> (<why>)"

    Town const* Find(uint32_t id) const
    {
        auto const it = byId.find(id);
        return it == byId.end() ? nullptr : &towns[it->second];
    }
};

inline std::string Trim(std::string const& text)
{
    char const* const blank = " \t\r\n\"";
    size_t const from = text.find_first_not_of(blank);
    return from == std::string::npos ? "" : text.substr(from, text.find_last_not_of(blank) - from + 1);
}

inline std::vector<std::string> Fields(std::string const& text, char by)
{
    std::vector<std::string> parts(1);
    for (char const c : text)
        if (c == by)
            parts.emplace_back();
        else
            parts.back() += c;
    for (std::string& part : parts)
        part = Trim(part);
    return parts;
}

// An id: digits only, not 0. 0: it is none.
inline uint32_t ReadId(std::string const& text)
{
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos)
        return 0;
    return static_cast<uint32_t>(std::stoul(text));
}

// "3", "2.5" or "0.75": 0 to kMaxMultiplier, whatever the locale's decimal sign is. Below 0: it is none.
inline double ReadMultiplier(std::string const& text)
{
    double value = 0.0, step = 1.0;
    bool point = false, digit = false;
    for (char const c : text)
    {
        if (c == '.' && !point)
        {
            point = true;
            continue;
        }
        if (c < '0' || c > '9')
            return -1.0;
        digit = true;
        value = value * 10.0 + (c - '0');
        if (point)
            step *= 10.0;
    }
    value /= step;
    return digit && text.size() <= 9 && value <= kMaxMultiplier ? value : -1.0;
}

// "<name>:<id>[+<id>...]:<multiplier>[:A|H];..." A bad entry is left out and named, the good ones count. An id in two
// entries: the first one keeps it, the second entry is left out. known: does the server have an area with this id?
inline List ReadList(std::string const& text, std::function<bool(uint32_t id)> const& known)
{
    List list;
    for (std::string const& entry : Fields(Trim(text), ';'))
    {
        if (entry.empty())
            continue;
        list.on = true;
        std::vector<std::string> const fields = Fields(entry, ':');
        Town town;
        std::string why;
        if (fields.size() != 3 && fields.size() != 4)
            why = "not name:id:multiplier or name:id:multiplier:side";
        else
        {
            town.name = fields[0];
            if (town.name.empty())
                why = "no name";
            for (std::string const& field : Fields(fields[1], '+'))
            {
                uint32_t const id = ReadId(field);
                if (!why.empty())
                    break;
                if (!id)
                    why = "bad id";
                else if (!known(id))
                    why = "no area " + field;
                else if (Town const* const first = list.Find(id))
                    why = "id " + field + " is already in " + first->name;
                else
                    town.ids.push_back(id);
            }
            town.multiplier = ReadMultiplier(fields[2]);
            if (why.empty() && town.multiplier < 0.0)
                why = "bad multiplier";
            if (fields.size() == 4)
            {
                if (fields[3] == "A")
                    town.side = HubSide::Alliance;
                else if (fields[3] == "H")
                    town.side = HubSide::Horde;
                else if (why.empty())
                    why = "side is not A or H";
            }
        }
        if (!why.empty())
        {
            list.leftOut.push_back(entry + " (" + why + ")");
            continue;
        }
        for (uint32_t const id : town.ids)
            list.byId.emplace(id, list.towns.size());
        list.towns.push_back(town);
    }
    return list;
}

// Both numbers times the multiplier, half a bot rounded up, never past kMaxBots.
inline Director::NearBand Times(Director::NearBand village, double multiplier)
{
    auto const times = [multiplier](uint32_t bots)
        { return static_cast<uint32_t>(std::min<double>(kMaxBots, bots * multiplier + 0.5 + 1e-6)); };
    Director::NearBand band;
    band.min = times(village.min);
    band.max = std::max(band.min, times(village.max));
    return band;
}

// Where a player (or test anchor) is.
struct Where
{
    uint32_t area = 0, zone = 0, map = 0;
    float x = 0, y = 0;
    bool flying = false; // on a flight path
};

// The last listed town a player was in, and where in it he was last seen.
struct Hold
{
    uint32_t id = 0; // the area or zone that was listed; 0: none
    uint32_t map = 0;
    float x = 0, y = 0;
};

struct Answer
{
    Town const* town = nullptr; // none: x1
    bool held = false;          // he is outside it, and it still counts
    Director::NearBand Band(Director::NearBand village) const { return town ? Times(village, town->multiplier) : village; }
};

// The town that counts for him. Outside the listed towns the last one counts on (LivingNearTownHoldYd, 0: no) until he is
// farther than that from where he was last inside it, on another map or on a flight path. The town is looked up by its id each
// time: a changed number counts at once, and a town that is gone from the list ends the hold.
inline Answer TownFor(List const& list, Where const& at, Hold& hold, float holdYd)
{
    Answer answer;
    if (!at.flying)
    {
        for (uint32_t const id : {at.area, at.zone})
            if (Town const* const town = id ? list.Find(id) : nullptr)
            {
                hold = {id, at.map, at.x, at.y};
                answer.town = town;
                return answer;
            }
        if (hold.id && holdYd > 0.0f && hold.map == at.map && Director::Dist2D(at.x, at.y, hold.x, hold.y) <= holdYd)
            answer.town = list.Find(hold.id);
    }
    answer.held = answer.town != nullptr;
    if (!answer.held)
        hold = Hold();
    return answer;
}

// AiPlayerbot.LivingNearNeutralSplit (odds of the Alliance in percent, 0: off): whose bots come to a player. ownLand: a capital or one side's
// home zone, where it is as without the split. Inside a town with a side that side alone, around it that side first, everywhere
// else in contested land a toss for each bot (Director::SideTosses). Without a list nobody knows whose a town is: no rule.
inline Director::SideWish WishFor(uint32_t split, bool listOn, Answer const& answer, bool ownLand)
{
    using Rule = Director::SideWish::Rule;
    Director::SideWish wish;
    if (!split || !listOn || ownLand)
        return wish;
    wish.alliancePct = std::min<uint32_t>(split, 100);
    HubSide const side = answer.town ? answer.town->side : HubSide::Neutral;
    wish.rule = side == HubSide::Neutral ? Rule::Split : answer.held ? Rule::OwnFirst : Rule::Own;
    wish.horde = side == HubSide::Horde;
    return wish;
}

// The areas of the towns without a side, where the home land rule does not count (OpenTowns.h). None without a split.
inline std::map<uint32_t, uint32_t> OpenIds(List const& list, uint32_t split)
{
    std::map<uint32_t, uint32_t> ids;
    if (split)
        for (auto const& [id, index] : list.byId)
            if (list.towns[index].side == HubSide::Neutral)
                ids[id] = list.towns[index].ids.front();
    return ids;
}

// AiPlayerbot.LivingNearTownAnchors: which test anchors get their town's number too. Names of TestAnchorList with "," or a
// space between them, or "all". Empty: none.
struct Anchors
{
    bool all = false;
    std::set<std::string> names;
    std::string unknown; // names no anchor has, "," between them
    bool Has(std::string const& name) const { return all || names.count(name) != 0; }
};
inline Anchors ReadAnchors(std::string const& text, std::vector<std::string> const& anchors)
{
    Anchors read;
    char const* const between = ", \t\r\n\"";
    for (size_t at = text.find_first_not_of(between); at != std::string::npos;)
    {
        size_t const end = std::min(text.find_first_of(between, at), text.size());
        std::string const name = text.substr(at, end - at);
        at = text.find_first_not_of(between, end);
        if (name == "all")
            read.all = true;
        else if (std::find(anchors.begin(), anchors.end(), name) != anchors.end())
            read.names.insert(name);
        else
            read.unknown += (read.unknown.empty() ? "" : ",") + name;
    }
    return read;
}

inline std::string AnchorsText(Anchors const& anchors)
{
    std::string text = anchors.all ? "all" : "";
    for (std::string const& name : anchors.names)
        text += (text.empty() ? "" : ",") + name;
    return (text.empty() ? "none" : text) + " (test anchors that get their town's number; the others count as x1)" +
        (anchors.unknown.empty() ? "" : "; no anchor of that name, left out: " + anchors.unknown);
}

inline std::string MultiplierText(double multiplier)
{
    uint32_t const hundredths = static_cast<uint32_t>(multiplier * 100.0 + 0.5);
    std::string text = std::to_string(hundredths / 100);
    if (hundredths % 100)
    {
        text += "." + std::to_string(hundredths % 100 / 10);
        if (hundredths % 10)
            text += std::to_string(hundredths % 10);
    }
    return text;
}

// The run-switch lines' texts: what is on, then the towns with the server's own name for each id, about ten to a line, then
// what was left out. citySet: LivingNearCityMin is set too.
inline std::vector<std::string> ListText(List const& list, bool citySet,
    std::function<std::string(uint32_t id)> const& areaName)
{
    if (!list.on)
        return {"0 towns (empty: LivingNearCityMin/Max/Zones decide)"};
    std::vector<std::string> lines = {std::to_string(list.towns.size()) + " towns, " + std::to_string(list.leftOut.size()) +
        " left out (bots near a player there: LivingNearMin and LivingNearMax times the number; LivingNearCityMin/Max/Zones " +
        (citySet ? "are set but not read" : "are not read") + ")"};
    std::string line;
    for (size_t i = 0; i < list.towns.size(); ++i)
    {
        Town const& town = list.towns[i];
        std::string ids;
        for (uint32_t const id : town.ids)
            ids += (ids.empty() ? "" : " + ") + std::to_string(id) + " " + areaName(id);
        line += (line.empty() ? "towns: " : "; ") + town.name + " = " + ids + " x" + MultiplierText(town.multiplier) + " " +
            HubSideName(town.side);
        if (i % 10 == 9 || i + 1 == list.towns.size())
        {
            lines.push_back(line);
            line.clear();
        }
    }
    for (std::string const& entry : list.leftOut)
        lines.push_back("left out: " + entry);
    return lines;
}

// "near town player= area= name= x= band= side= hold=": a real player's town changed. side: A, H, N (both), - (no town).
inline std::string TownLine(uint32_t player, uint32_t area, Answer const& answer, Director::NearBand village)
{
    Director::NearBand const band = answer.Band(village);
    return "near town player=" + std::to_string(player) + " area=" + std::to_string(area) + " name=" +
        (answer.town ? answer.town->name : "-") + " x=" + MultiplierText(answer.town ? answer.town->multiplier : 1.0) +
        " band=" + std::to_string(band.min) + "-" + std::to_string(band.max) + " side=" +
        (answer.town ? HubSideName(answer.town->side) : "-") + " hold=" + (answer.held ? "1" : "0");
}

} // namespace TownCrowd
} // namespace TortoiseBots
