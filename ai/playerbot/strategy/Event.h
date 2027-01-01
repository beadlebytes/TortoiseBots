#pragma once

#include <cstring>

#include "ObjectGuid.h"
#include "WorldPacket.h"

class Player;

namespace ai
{
    class Event
	{
	public:
        // Penqle's WorldPacket has a deleted copy operator= (it has a user-defined
        // move ctor, which implicitly deletes copy=). Use the member init list for
        // the copy ctor (WorldPacket's copy CTOR IS available) and an explicit
        // operator= that copy-constructs + move-assigns.
        Event(Event const& other)
            : source(other.source)
            , param(other.param)
            , packet(other.packet)
            , ownerGuid(other.ownerGuid)
        {}
        Event& operator=(Event const& other)
        {
            if (this == &other) return *this;
            source = other.source;
            param = other.param;
            packet = WorldPacket(other.packet);  // copy-construct + move-assign
            ownerGuid = other.ownerGuid;
            return *this;
        }
        Event() {}
        Event(std::string source) : source(source) {}
        Event(std::string source, std::string param, Player* owner = NULL) : source(source), param(param), ownerGuid(GuidOf(owner)) {}
        Event(std::string source, WorldPacket &packet, Player* owner = NULL) : source(source), packet(packet), ownerGuid(GuidOf(owner)) {}
        Event(std::string source, ObjectGuid object, Player* owner = NULL) : source(source), ownerGuid(GuidOf(owner)) { packet << object; }
        virtual ~Event() {}

	public:
        std::string getSource() const { return source; }
        std::string getParam() { return param; }
        WorldPacket& getPacket() { return packet; }
        ObjectGuid getObject();
        // The sender, looked up again on each call: an event can wait in the engine's queue past the tick it came in
        // (T4r/consolidation: raw pointers held across ticks). Null when there is none or the sender is gone.
        Player* getOwner() const;
        bool HasOwner() const { return !ownerGuid.IsEmpty(); }
        std::string GetParam() { return getParam(); }
        WorldPacket& GetPacket() { return getPacket(); }
        Player* GetOwner() { return getOwner(); }
        bool operator! () const { return source.empty(); }
        bool SameAs(Event const& other) const
        {
            return source == other.source && param == other.param && ownerGuid == other.ownerGuid &&
                packet.GetOpcode() == other.packet.GetOpcode() && packet.size() == other.packet.size() &&
                (!packet.size() || !std::memcmp(packet.contents(), other.packet.contents(), packet.size()));
        }

    protected:
        std::string source;
        std::string param;
        WorldPacket packet;
        ObjectGuid ownerGuid;

        static ObjectGuid GuidOf(Player const* player);
	};

    // A chat command, packet or event dropped because its sender logged out before it ran: counted, one line each.
    void NoteSenderGone(char const* where, std::string const& what);
    // Its live sender by guid (null when the guid is empty or the player is gone).
    Player* LivePlayer(ObjectGuid guid);
}

using ai::Event;
