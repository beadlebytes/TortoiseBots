#pragma once

#include "playerbot/strategy/Trigger.h"

namespace ai
{
    // final: a subclass with a Check() of its own would have to answer FiresOnlyOnEvent itself.
    class WorldPacketTrigger final : public Trigger {
    public:
        WorldPacketTrigger(PlayerbotAI* ai, std::string command) : Trigger(ai, command) {}

        bool FiresOnlyOnEvent() const override { return true; }

        virtual void ExternalEvent(WorldPacket &packet, Player* owner = NULL) override
        {
            // Penqle's WorldPacket has a deleted copy operator=; copy-construct + move-assign instead.
            this->packet = WorldPacket(packet);
            SetOwner(owner);
            triggered = true;
        }

        virtual Event Check() override
        {
            if (!triggered)
                return Event();

            Player* owner = nullptr;
            if (!LiveOwner(owner))
                return Event();
            return Event(getName(), packet, owner);
        }

        virtual void Reset() override
        {
            triggered = false;
        }
    private:
        WorldPacket packet;
    };
}
