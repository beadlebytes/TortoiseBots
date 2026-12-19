#include "PlayerbotAIStorage.h"
#include "LockWaitStats.h"
#include "ObjectGuid.h"
#include "Player.h"
#include <shared_mutex>

namespace
{
// Capacity rank 4: the registry's lock, readers (GetAI, GetBotGuid, GetPlayerForcedRole: every turn) shared, writers
// (SetAI, RemoveAI's scan, the chat gate, forced roles) exclusive. Here, not the header's mutex_ (left unused), so the
// 75 files that include PlayerbotAIStorage.h don't rebuild: Instance() is the only storage, so one lock is the same.
std::shared_mutex s_storageMutex;
}

PlayerbotAIStorage& PlayerbotAIStorage::Instance()
{
    static PlayerbotAIStorage instance;
    return instance;
}

void PlayerbotAIStorage::SetAI(Player* player, PlayerbotAI* ai)
{
    TortoiseBots::LockWait::Guard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    if (!player) return;
    ObjectGuid guid = player->GetObjectGuid();
    if (ai)
    {
        byGuid_[guid] = ai;
        byPlayer_[player] = ai;
        guidByPlayer_[player] = guid;
    }
    else
    {
        byGuid_.erase(guid);
        byPlayer_.erase(player);
        guidByPlayer_.erase(player);
        // Issue #846: a later AI starts from the default gate (filters
        // nothing) until its first update publishes its own.
        chatGateByPlayer_.erase(player);
    }
}

void PlayerbotAIStorage::RemoveAI(Player* player)
{
    // PlayerbotAIAdapter can outlive Player during WorldSession logout. A raw
    // pointer remains a valid map key but must never be dereferenced here.
    TortoiseBots::LockWait::Guard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    if (!player) return;
    auto playerIt = byPlayer_.find(player);
    if (playerIt == byPlayer_.end()) return;
    PlayerbotAI* ai = playerIt->second;
    byPlayer_.erase(playerIt);
    guidByPlayer_.erase(player);
    chatGateByPlayer_.erase(player);
    for (auto it = byGuid_.begin(); it != byGuid_.end(); )
    {
        if (it->second == ai) it = byGuid_.erase(it);
        else ++it;
    }
}

PlayerbotAI* PlayerbotAIStorage::GetAI(Player* player) const
{
    TortoiseBots::LockWait::SharedGuard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    if (!player) return nullptr;
    auto it = byPlayer_.find(player);
    if (it != byPlayer_.end()) return it->second;
    // No guid fallback here. SetAI/RemoveAI are the only writers and keep
    // byGuid_ and byPlayer_ in lockstep, so a byPlayer_ miss implies a byGuid_
    // miss - the fallback could never return a hit. Its only observable effect
    // was dereferencing `player`: when a command scope carries a Player* whose
    // object was destroyed (bot relogin window), that dereference crashed the
    // server (issue #225). Pointer comparison never dereferences.
    return nullptr;
}

PlayerbotAI* PlayerbotAIStorage::GetAI(ObjectGuid guid) const
{
    TortoiseBots::LockWait::SharedGuard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    auto it = byGuid_.find(guid);
    return it != byGuid_.end() ? it->second : nullptr;
}

bool PlayerbotAIStorage::GetBotGuid(Player const* player, ObjectGuid& guid, TortoiseBots::BotChatGate* gate) const
{
    TortoiseBots::LockWait::SharedGuard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    auto it = guidByPlayer_.find(player);
    if (it == guidByPlayer_.end())
        return false;
    guid = it->second;
    if (gate)
    {
        auto gateIt = chatGateByPlayer_.find(player);
        *gate = gateIt != chatGateByPlayer_.end() ? gateIt->second : TortoiseBots::BotChatGate();
    }
    return true;
}

void PlayerbotAIStorage::SetBotChatGate(Player const* player, TortoiseBots::BotChatGate const& gate)
{
    TortoiseBots::LockWait::Guard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    if (guidByPlayer_.find(player) != guidByPlayer_.end())
        chatGateByPlayer_[player] = gate;
}

void PlayerbotAIStorage::SetPlayerForcedRole(ObjectGuid guid, uint8 role)
{
    TortoiseBots::LockWait::Guard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    if (role == 0)
        playerForcedRoles_.erase(guid);
    else
        playerForcedRoles_[guid] = role;
}

uint8 PlayerbotAIStorage::GetPlayerForcedRole(ObjectGuid guid) const
{
    TortoiseBots::LockWait::SharedGuard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    auto it = playerForcedRoles_.find(guid);
    return it != playerForcedRoles_.end() ? it->second : 0;
}

void PlayerbotAIStorage::ClearPlayerForcedRole(ObjectGuid guid)
{
    TortoiseBots::LockWait::Guard<std::shared_mutex> lock(s_storageMutex, TortoiseBots::LockWait::Storage());
    playerForcedRoles_.erase(guid);
}
