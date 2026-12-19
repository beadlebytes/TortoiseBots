
#include "playerbot/playerbot.h"
#include "Objects/Player.h"
#include "Event.h"


using namespace ai;

#include <atomic>

ObjectGuid Event::GuidOf(Player const* player)
{
    return player ? player->GetObjectGuid() : ObjectGuid();
}

Player* Event::getOwner() const
{
    return LivePlayer(ownerGuid);
}

Player* ai::LivePlayer(ObjectGuid guid)
{
    return guid.IsEmpty() ? nullptr : sObjectAccessor.FindPlayer(guid);
}

void ai::NoteSenderGone(char const* where, std::string const& what)
{
    static std::atomic<uint64> total{ 0 };
    uint64 const n = ++total;
    sLog.outString("TortoiseBots: chat command dropped: sender gone (%s: %s; %llu so far)", where, what.c_str(),
        static_cast<unsigned long long>(n));
}

ObjectGuid Event::getObject()
{
    if (packet.empty())
        return ObjectGuid();

    WorldPacket p(packet);
    p.rpos(0);

    ObjectGuid guid;
    p >> guid;

    return guid;
}