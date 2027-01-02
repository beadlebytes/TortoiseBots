#pragma once
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/policy/combat/CutCastWaitPolicy.h"

namespace ai
{
    class LastSpellCast
    {
    public:
        LastSpellCast() : id(0),time(0) {}

    public:
        void Set(uint32 id, ObjectGuid target, time_t time)
        {
            this->id = id;
            this->target = target;
            this->time = time;
        }

        void Reset()
        {
            id = 0;
            target.Set(0);
            time = 0;
            wait.Forget();
        }
    public:
        uint32 id;
        ObjectGuid target;
        time_t time;
        CutCastWait::Note wait; // the cast the bot's wait belongs to; also an instant one, which `id` leaves out
    };

    class LastSpellCastValue : public ManualSetValue<LastSpellCast&>
	{
	public:
        LastSpellCastValue(PlayerbotAI* ai, std::string name = "last spell cast") : ManualSetValue<LastSpellCast&>(ai, data, name) {}

    private:
        LastSpellCast data;
    };
}
