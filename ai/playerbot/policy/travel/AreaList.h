#pragma once

// A setting with its own number for some areas: "28:4096, 2298:0". An area is a number from the server's area_template, a
// zone or a subzone. At a place the line of its subzone counts, else that of its zone, else the setting's world-wide number.
// Pure but for Shared, which hands the list from the world thread to the think pool. Tested in tools/test_area_list.cpp.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace ai
{
namespace AreaList
{
    struct Entry
    {
        std::uint32_t area = 0, value = 0;
    };
    using List = std::vector<Entry>;

    // The areas a place lies in, the innermost first: subzone, zone. A few Turtle subzones have one more in between (Dun Galar,
    // 5017 in 5016 in 5015). 0 = none.
    struct Place
    {
        std::array<std::uint32_t, 3> areas{};
        std::uint32_t Zone() const { return areas[2] ? areas[2] : areas[1] ? areas[1] : areas[0]; }
    };

    inline Entry const* Find(List const& list, std::uint32_t area)
    {
        for (Entry const& entry : list)
            if (entry.area == area)
                return &entry;
        return nullptr;
    }

    // The entries that count. An entry that is not two whole numbers of at most nine digits, or whose area is 0 or already
    // in the list, is left out, and its text goes to bad. Spaces and quotes are ignored, empty entries skipped.
    inline List Parse(std::string const& text, std::vector<std::string>& bad)
    {
        List list;
        for (std::size_t pos = 0; pos <= text.size();)
        {
            std::size_t const end = std::min(text.find(',', pos), text.size());
            std::string entry;
            for (std::size_t i = pos; i < end; ++i)
                if (text[i] != ' ' && text[i] != '\t' && text[i] != '"')
                    entry += text[i];
            pos = end + 1;
            if (entry.empty())
                continue;
            std::uint32_t number[2] = {0, 0}, digits[2] = {0, 0};
            int part = 0;
            bool ok = true;
            for (char const c : entry)
            {
                if (c == ':' && part == 0)
                    part = 1;
                else if (c >= '0' && c <= '9' && digits[part] < 9)
                {
                    number[part] = number[part] * 10 + static_cast<std::uint32_t>(c - '0');
                    ++digits[part];
                }
                else
                    ok = false;
            }
            if (ok && digits[1] && number[0] && !Find(list, number[0]))
                list.push_back({number[0], number[1]});
            else
                bad.push_back(entry);
        }
        return list;
    }

    inline std::uint32_t ValueAt(List const& list, Place const& place, std::uint32_t worldWide)
    {
        for (std::uint32_t const area : place.areas)
            if (Entry const* const entry = area ? Find(list, area) : nullptr)
                return entry->value;
        return worldWide;
    }

    // A way counts at both ends: the smaller number, so 0 at one end is off.
    inline std::uint32_t ValueForWay(List const& list, Place const& from, Place const& to, std::uint32_t worldWide)
    {
        return std::min(ValueAt(list, from, worldWide), ValueAt(list, to, worldWide));
    }

    // The list in use. The world thread sets it, any thread reads it; an empty one costs a reader no lock.
    class Shared
    {
    public:
        void Set(List list)
        {
            std::shared_ptr<List const> next = list.empty() ? nullptr : std::make_shared<List const>(std::move(list));
            std::lock_guard<std::mutex> lock(m_lock);
            m_size.store(next ? next->size() : 0, std::memory_order_relaxed);
            m_list = std::move(next);
        }
        std::size_t Size() const { return m_size.load(std::memory_order_relaxed); }
        // Null when empty. The reader keeps what it got, also when the list changes meanwhile.
        std::shared_ptr<List const> Get() const
        {
            if (!Size())
                return nullptr;
            std::lock_guard<std::mutex> lock(m_lock);
            return m_list;
        }

    private:
        std::atomic<std::size_t> m_size{0};
        mutable std::mutex m_lock;
        std::shared_ptr<List const> m_list; // under m_lock
    };
}
}
