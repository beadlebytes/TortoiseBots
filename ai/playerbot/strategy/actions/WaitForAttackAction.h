#pragma once
#include "playerbot/PlayerbotAI.h"
#include "MovementActions.h"
#include "GenericActions.h"

namespace ai
{
   class WaitForAttackKeepSafeDistanceAction : public MovementAction
   {
   public:
       WaitForAttackKeepSafeDistanceAction(PlayerbotAI* ai) : MovementAction(ai, "wait for attack keep safe distance") {}
       virtual bool Execute(Event& event) override;

   private:
       const WorldPosition GetBestPoint(Unit* target, float minDistance, float maxDistance, bool& found) const;
       bool IsEnemyClose(const WorldPosition& point, const std::list<ObjectGuid>& enemies) const;
       virtual bool isUsefulWhenStunned() override { return true; }

       // A search that found no point: the bot stays put until this (getMSTime) before it searches again.
       uint32 noPointUntilMs = 0;
   };
}
