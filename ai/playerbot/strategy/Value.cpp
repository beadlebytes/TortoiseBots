
#include "playerbot/playerbot.h"
#include "Value.h"
// #include "playerbot/PerformanceMonitor.h" // E2E green
// #include "playerbot/ChatHelper.h" // E2E green

using namespace ai;

std::string ObjectGuidCalculatedValue::Format()
{
    ObjectGuid guid = Get();
    return guid ? std::to_string(guid.GetRawValue()) : "<none>";
}

std::string ObjectGuidListCalculatedValue::Format()
{
    std::ostringstream out; out << "{";
    std::list<ObjectGuid> guids = this->Calculate();
    for (std::list<ObjectGuid>::iterator i = guids.begin(); i != guids.end(); ++i)
    {
        GuidPosition guid = GuidPosition(*i, bot);
        out << guid.print() << ",";
    }
    out << "}";
    return out.str();
}

std::string GuidPositionCalculatedValue::Format()
{
    GuidPosition guidP = this->Calculate();
    return guidP ? guidP.print() : "<none>";
}

std::string GuidPositionListCalculatedValue::Format()
{
    std::ostringstream out; out << "{";
    std::list<GuidPosition> guids = this->Calculate();
    for (std::list<GuidPosition>::iterator i = guids.begin(); i != guids.end(); ++i)
    {
        GuidPosition guidP = *i;
        out << guidP.print() << ",";
    }
    out << "}";
    return out.str();
}

std::string GuidPositionManualSetValue::Format()
{
    GuidPosition guidP = Get();
    return guidP ? guidP.print() : "<none>";
}

Unit* UnitCalculatedValue::Get()
{
    time_t now = time(0);
    if (ValueNeedsRefresh(now, lastCheckTime, checkInterval, ValueRefreshAtIntervalEnabled(), keepLegacyRefresh))
    {
        lastCheckTime = now;

        // Own refresh check, so the turn profile is hooked here as well as in
        // CalculatedValue::Refresh (every Unit* target value comes this way).
        {
            turnprof::ObjectScope profile(this, turnprof::KIND_VALUE);
            value = Calculate();
        }
        m_guid = value ? value->GetObjectGuid() : ObjectGuid();
        return value;
    }

    // Cached read: resolve through the guid instead of following the old
    // pointer. If the object is gone this cleanly yields nullptr.
    value = m_guid.IsEmpty() ? nullptr : ai->GetUnit(m_guid);
    return value;
}

Unit* UnitCalculatedValue::LazyGet()
{
    if (!lastCheckTime)
        return Get();

    value = m_guid.IsEmpty() ? nullptr : ai->GetUnit(m_guid);
    return value;
}
