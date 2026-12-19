
#include "playerbot/playerbot.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/strategy/generic/PullStrategy.h"
#include "playerbot/strategy/values/AttackersValue.h"
#include "PullActions.h"
#include "PatchwerkSoakerActions.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "../../runtime/BotManager.h"
#include "../../runtime/PlayerbotAIStorage.h"
#include "host/ModuleLog.h"
#include "ReachTargetActions.h"
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>

using namespace ai;

namespace
{
// The core fires the first ranged auto-shot up to 500 ms after the cast
// (Unit::_UpdateAutoRepeatSpell's first-cast grace) plus the bow's swing.
// Past this the pull goes on regardless: a pull that cannot land must not hold
// the tank - and with it the party's join window - at the pull spot.
constexpr uint32 kPullShotWaitMs = 4000;

// True once the pulled target has actually come for us: the arrow's damage put
// the bot or a party member on its threat list, it picked one of us as its
// victim, or it is in combat at all.
bool PullTargetEngaged(Unit* target, Player* bot)
{
    if (!target || !bot)
        return false;
    if (target->GetVictim() == bot)
        return true;
    if (target->GetThreatManager().getThreat(bot) > 0.0f)
        return true;

    // A body pull lands the moment the bot's attack request is accepted: the
    // core puts the bot on the target's attacker list (Unit::Attack) before the
    // first swing has set a victim or threat, and the list is emptied when the
    // creature resets, so it cannot keep a pull that fell apart alive. Ranged
    // pulls reach the list only through the arrow's damage, never the cast.
    if (target->GetAttackers().count(bot) || bot->GetVictim() == target)
        return true;

    // The pull engages the party, not only the tank: a mob that went for the
    // healer who healed too early is just as engaged as one that came for the
    // tank, and the pull must hand it over the same way.
    if (Group* group = bot->GetGroup())
    {
        for (Player* member : LiveGroupMembers(group))
        {
            if (!member || member == bot)
                continue;
            if (target->GetVictim() == member)
                return true;
            if (target->GetThreatManager().getThreat(member) > 0.0f)
                return true;
        }
    }

    return target->IsInCombat();
}

// Re-stamp every held party bot's combat-start clock, optionally narrowing
// its wait window. Shared by the pull landing (once the cast lands) and the
// pull end (when a pullback's tank is back and takes the fight over).
void RestampPullParty(Player* tank, uint32 waitSeconds, bool narrowWindow, bool landedNow)
{
    if (!tank)
        return;
    for (Player* member : LiveGroupMembers(tank->GetGroup()))
    {
        if (!member || member == tank || !TortoiseBots::BotManager::Instance().IsBot(member->GetObjectGuid()))
            continue;
        PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
        if (!memberAi || !memberAi->GetAiObjectContext())
            continue;
        // Only the bots this pull holds: a "wait for attack" of the player's
        // own on a bot the pull did not park keeps its own delay and clock.
        if (!memberAi->HasPullWindow())
            continue;
        if (narrowWindow)
            memberAi->GetAiObjectContext()->GetValue<uint8>("wait for attack time")->Set(
                memberAi->PullWindowLeadKeyed()
                    ? static_cast<uint8>(std::min<uint32>(std::max<uint32>(waitSeconds, ai::kPullLeadCapSeconds), 255))
                    : static_cast<uint8>(waitSeconds));
        else if (landedNow && memberAi->PullWindowLeadKeyed() &&
            memberAi->GetAiObjectContext()->GetValue<uint8>("wait for attack time")->Get() < ai::kPullLeadCapSeconds)
            memberAi->GetAiObjectContext()->GetValue<uint8>("wait for attack time")->Set(ai::kPullLeadCapSeconds);
        memberAi->GetAiObjectContext()->GetValue<time_t>("combat start time")->Set(time(0));
        // The window's own clock ("pull hold expired").
        memberAi->RestampPullWindow(landedNow);
    }
}
} // namespace

// Chat pullback's party hold: mirrors PausePartyDpsForPull
// (commands/BotCommandContext.cpp), which the chat path cannot reach (it
// lives in the command layer, not the AI). Same anchor (the requester's
// position, falling back to the tank), same stay + "wait for attack" join
// window with its own clock - except healers are held too: they get the
// window but no stay, so they stand free to heal while their damage rows
// stay vetoed (HealerShouldAttackTrigger / HealerWandAllowed, gated on
// HasPullWindow below). Member pets go passive for the window via their own
// AI (ParkPetForPullHold, restored by their own EndPullWindow); the tank's
// PullStartAction already pins its own pet and PullEndAction restores it.
// The tank is skipped here (its own pull drives it), and other tanks are
// left alone so an off-tank can still pick up loose mobs.
void ai::PausePartyPullHold(Player* tank, uint32 joinDelaySeconds)
{
    if (!tank || !tank->GetGroup())
        return;
    PlayerbotAI* tankAi = PlayerbotAIStorage::Instance().GetAI(tank);
    Player* requester = (tankAi && tankAi->GetMaster()) ? tankAi->GetMaster() : tank;
    WorldPosition anchor((requester && requester->IsInWorld() &&
        requester->GetMapId() == tank->GetMapId()) ? requester : tank);
    uint32 windowSeconds = std::min<uint32>(255,
        sPlayerbotAIConfig.pullBackMaxReturnTime + joinDelaySeconds);
    for (Player* member : LiveGroupMembers(tank->GetGroup()))
    {
        if (!member || member == tank)
            continue;
        PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
        if (!memberAi || !memberAi->GetAiObjectContext())
            continue;
        if (PlayerbotAI::IsTank(member, true))
            continue;
        bool const healer = PlayerbotAI::IsHeal(member, true);
        if (!healer)
        {
            memberAi->SetMovementStrategy("stay");
            ai::PositionMap& posMap = memberAi->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get();
            ai::PositionEntry stayPos = posMap["stay"];
            stayPos.Set(anchor.getX(), anchor.getY(), anchor.getZ(), anchor.GetMapId());
            posMap["stay"] = stayPos;
            ai::PositionEntry holdPos = posMap["pull hold"];
            holdPos.Set(anchor.getX(), anchor.getY(), anchor.getZ(), anchor.GetMapId());
            posMap["pull hold"] = holdPos;
        }
        memberAi->StartPullWindow(static_cast<uint8>(windowSeconds));
        memberAi->GetAiObjectContext()->GetValue<time_t>("combat start time")->Set(time(0));
        // Member-owned stance (PlayerbotAI::ParkPetForPullHold): saved on the
        // member's own AI and restored by its own EndPullWindow, so a member
        // that leaves the group, logs out or dies mid-hold still gets its
        // pet back. Re-hold while passive keeps the original stance.
        memberAi->ParkPetForPullHold();
    }
}


Unit* PullNearestTargetAction::FindPullTarget(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    Unit* best = nullptr;

    // Same ceiling PullRequestAction::Execute enforces, so the trigger cannot
    // offer a target the action will then refuse.
    float bestDistance = sPlayerbotAIConfig.reactDistance * 3;

    for (const ObjectGuid& guid : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible targets")->Get())
    {
        Unit* unit = ai->GetUnit(guid);
        if (!unit || !unit->IsAlive())
            continue;

        // "possible targets" carries neutrals too, and a neutral is not a pull.
        if (!bot->IsHostileTo(unit))
            continue;

        // Somebody is already on it - that is no longer a pull, it is a join.
        if (unit->IsInCombat())
            continue;

        if (!AttackersValue::IsValid(unit, bot, nullptr, false))
            continue;

        const float distance = unit->GetDistance(bot);
        if (distance < bestDistance)
        {
            bestDistance = distance;
            best = unit;
        }
    }

    return best;
}

Unit* PullNearestTargetAction::GetTarget(Event& event)
{
    return FindPullTarget(ai);
}

bool PullRequestAction::Execute(Event& event)
{
    PullStrategy* strategy = PullStrategy::Get(ai);
    if (!strategy)
    {
        return false;
    }

    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();

    Unit* target = GetTarget(event);
    if (!target)
    {
        ai->TellPlayerNoFacing(requester, "You have no target");
        return false;
    }

    const float maxPullDistance = sPlayerbotAIConfig.reactDistance * 3;
    const float distanceToPullTarget = target->GetDistance(ai->GetBot());
    if (distanceToPullTarget > maxPullDistance)
    {
        ai->TellPlayerNoFacing(requester, "The target is too far away");
        return false;
    }

    if (!AttackersValue::IsValid(target, bot, nullptr, false))
    {
        ai->TellPlayerNoFacing(requester, "The target can't be pulled");
        return false;
    }

    if (!strategy->CanDoPullAction(target))
    {
        std::ostringstream out; out << "Can't perform pull action '" << strategy->GetPullActionName() << "'";
        ai->TellPlayerNoFacing(requester, out.str());
        return false;
    }

    //Set position to return to after pulling.
    PositionMap& posMap = AI_VALUE(PositionMap&, "position");
    PositionEntry pullPosition = posMap["pull"];

    if (requester && requester->IsInWorld() && requester->GetMapId() == bot->GetMapId())
    {
        pullPosition.Set(requester->getPositionX(), requester->getPositionY(), requester->getPositionZ(), requester->GetMapId());
    }
    else
    {
        pullPosition.Set(bot->getPositionX(), bot->getPositionY(), bot->getPositionZ(), bot->GetMapId());
    }
    posMap["pull"] = pullPosition;

    strategy->RequestPull(target);

    // Keep the pulled mob as the explicit attack target for the whole approach:
    // it is not in combat until the shot lands, and without this the combat
    // engine drops it every few ticks and re-paths the walk to the mob.
    AiObjectContext* pullContext = ai->GetAiObjectContext();
    pullContext->GetValue<ObjectGuid>("attack target")->Set(target->getObjectGuid());
    pullContext->GetValue<bool>("invalid target", "current target")->Reset();

    // Force change combat state to have a faster reaction time
    ai->OnCombatStarted();

    return true;
}

// "pullback [seconds]" from party chat: the event param is the "[seconds]"
// tail ("" for a bare "pullback"). Parsed like the .bot option: 0-60, or
// -1 when the tail is not a bare number (fall back to the configured
// pullBackDpsJoinDelay instead of refusing a chat order).
static int ParsePullbackJoinDelay(std::string const& param)
{
    std::string tail = param;
    size_t first = tail.find_first_not_of(" \t");
    if (first == std::string::npos)
        return -1;
    size_t last = tail.find_last_not_of(" \t");
    tail = tail.substr(first, last - first + 1);
    if (tail.empty() || tail.find_first_of(" \t") != std::string::npos)
        return -1;
    for (char character : tail)
    {
        if (character < '0' || character > '9')
            return -1;
    }
    long seconds = std::atol(tail.c_str());
    return (seconds >= 0 && seconds <= 60) ? static_cast<int>(seconds) : -1;
}

bool PullbackMyTargetAction::Execute(Event& event)
{
    // Chat pullback: only the tank may start the shared pull path, like the
    // chat "pull" before it. Every other bot stays held by the trigger (its
    // "pullback my target" resolves to no action there). A plain
    // "pull my target" here would walk the whole party at the mob.
    if (!ai->IsTank(bot, true))
        return false;

    int seconds = ParsePullbackJoinDelay(event.GetParam());
    uint32 joinDelay = seconds >= 0 ? static_cast<uint32>(seconds)
        : sPlayerbotAIConfig.pullBackDpsJoinDelay;

    // The command path configures the pull mode before the request action
    // runs (BotCommands.cpp: ConfigurePullMode, then "pull my target"):
    // RequestPull snapshots the return-leg intent and DecideOpening reads
    // the command state, so the order must exist first. Do the same here:
    // flip "pull back" on with the tank's real prior state, record the
    // per-request mode, and roll everything back when the request refuses
    // (validation failures below place no hold and touch no party bot).
    bool hadPullBack = ai->HasStrategy("pull back", BotState::BOT_STATE_COMBAT) ||
        ai->HasStrategy("pull back", BotState::BOT_STATE_NON_COMBAT);
    PullStrategy::CommandState commandBefore;
    bool hasCommandBefore = false;
    if (PullStrategy* probe = PullStrategy::Get(ai))
    {
        commandBefore = probe->SaveCommand();
        hasCommandBefore = true;
    }
    ai->ChangeStrategy("+pull back", BotState::BOT_STATE_ALL);
    if (PullStrategy* strategy = PullStrategy::Get(ai))
        strategy->BeginCommand(true, hadPullBack, joinDelay, false);
    if (!PullRequestAction::Execute(event))
    {
        if (PullStrategy* strategy = PullStrategy::Get(ai))
        {
            if (hasCommandBefore)
                strategy->RestoreCommand(commandBefore);
            else
                strategy->OnPullEnded();
        }
        if (!hadPullBack)
            ai->ChangeStrategy("-pull back", BotState::BOT_STATE_ALL);
        return false;
    }
    PausePartyPullHold(bot, joinDelay);
    return true;
}

Unit* PullMyTargetAction::GetTarget(Event& event)
{
    // Prefer the GUID snapshotted by the command (event object): the live
    // selection can change between command validation and this tick.
    ObjectGuid snapshot = event.getObject();
    if (!snapshot.IsEmpty())
    {
        if (Unit* snapshotted = ai->GetUnit(snapshot))
            return snapshotted;
    }

    Unit* target = nullptr;

    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    if (event.GetSource() == "attack anything")
    {
        ObjectGuid guid = event.getObject();
        target = ai->GetCreature(guid);
    }
    else if (requester)
    {
        target = ai->GetUnit(requester->GetSelectionGuid());
    }

    return target;
}

Unit* PullbackMyTargetAction::GetTarget(Event& event)
{
    // Chat path only (the .bot commands snapshot the target GUID into the
    // event object and use "pull my target" directly): same target, from the
    // requester's live selection.
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    return requester ? ai->GetUnit(requester->GetSelectionGuid()) : nullptr;
}

Unit* PullRTITargetAction::GetTarget(Event& event)
{
    return AI_VALUE(Unit*, "rti target");
}

// "first pull:" (planner, 2026-12-18; register row 57, temporary): the tank's party buffs at its first pull in a
// dungeon copy, and how many group members are not on its map yet (R135: 3-4 stragglers per group start, up to 8 s).
// Facts (turtle_world spell_template / spell_chain, snapshot 2026-12-18 22:35; the test bots are level 23):
//   fort  Power Word: Fortitude R2 1244 (chain 1243), 999 of 999 priests
//   motw  Mark of the Wild R3 6756 (chain 1126), 667 of 667 druids
//   ai    Arcane Intellect R2 1460 (chain 1459), 310 of 310 mages (13326, unranked, level 20, is outside the chain
//         and known by none)
//   bless Blessing of Might R3 19835 (chain 19740) or Wisdom R1 19742 (chain 19742), 1519 of 1519 paladins
//   Kings (20217, 0 of 1519) and Divine Spirit (level 30) are left out of "castable".
//   On the tank, "bless" is any paladin blessing (wow's review): the chains 19740 Might, 19742 Wisdom, 1038
//   Salvation, 19977 Light, 20217 Kings, 20911 Sanctuary, and 20204 (Sanctuary R1, outside the 20911 chain here);
//   so a tank carrying Kings or Sanctuary does not read "-bless". The many other "Blessing of" spells are not paladins'.
// A buff is listed when an aura of its chain is on the tank, "-" + name when a group member can cast it and it is
// missing, left out when nobody can. Members on the tank's map are asked HasSpell; one not on it (a straggler, its
// state another map thread's) counts by class, as every test-level bot of that class knows its buff.
// Once per (tank, instance). Pull turns can run on the T4 runners: the once-set is under a leaf lock (rule E;
// std::mutex is constexpr-constructed, rule E2).
static void NoteFirstPullBuffs(PlayerbotAI* ai)
{
    Player* const bot = ai->GetBot();
    Map* const map = bot->FindMap();
    if (!map || !map->IsDungeon())
        return;
    Group* const group = bot->GetGroup();
    if (!group)
        return;
    {
        // T4: read-only rule E: not read-only but locked; every read and write of `logged` is under `lock`.
        static std::mutex lock;
        static std::set<std::pair<uint32, uint32>> logged; // (tank guid low, instance id)
        std::lock_guard<std::mutex> guard(lock);
        if (!logged.insert(std::make_pair(bot->GetGUIDLow(), map->GetInstanceId())).second)
            return;
    }
    struct Buff
    {
        char const* name;
        uint32 spells[2]; // a rank the test bots know, per chain (0: none)
        uint8 classId;
        uint32 alsoOnTank[7]; // more chains (or unchained spells) that count as present (0: none)
    };
    static Buff const kBuffs[] = {
        { "fort", { 1244, 0 }, CLASS_PRIEST, { 0 } },
        { "motw", { 6756, 0 }, CLASS_DRUID, { 0 } },
        { "ai", { 1460, 0 }, CLASS_MAGE, { 0 } },
        { "bless", { 19835, 19742 }, CLASS_PALADIN, { 1038, 19977, 20217, 20911, 20204, 0 } },
    };
    std::set<uint32> onTank; // the first spell of each aura chain on the tank
    for (auto const& entry : bot->GetSpellAuraHolderMap())
        if (entry.second)
            onTank.insert(sSpellMgr.GetFirstSpellInChain(entry.second->GetId()));
    std::set<uint8> casterClassesAway;
    std::vector<Player*> here;
    uint32 strag = 0;
    uint32 members = 0;
    for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
    {
        Player* const member = ref->getSource();
        if (!member)
            continue;
        ++members;
        if (member->IsInWorld() && member->FindMap() == map)
            here.push_back(member);
        else
        {
            ++strag;
            casterClassesAway.insert(member->GetClass());
        }
    }
    std::string buffs;
    for (Buff const& buff : kBuffs)
    {
        bool has = false;
        bool castable = casterClassesAway.count(buff.classId) != 0;
        for (uint32 spell : buff.spells)
        {
            if (!spell)
                continue;
            uint32 const first = sSpellMgr.GetFirstSpellInChain(spell);
            if (onTank.count(first))
                has = true;
            for (Player* member : here)
                if (!castable && (member->HasSpell(spell) || member->HasSpell(first)))
                    castable = true;
        }
        for (uint32 spell : buff.alsoOnTank)
            if (spell && onTank.count(sSpellMgr.GetFirstSpellInChain(spell)))
                has = true;
        if (!has && !castable)
            continue;
        if (!buffs.empty())
            buffs += ',';
        if (!has)
            buffs += '-';
        buffs += buff.name;
    }
    if (buffs.empty())
        buffs = "none";
    sLog.outString("TortoiseBots: first pull: %s map %u/%u: buffs=%s strag=%u (of %u)", bot->GetName(), map->GetId(),
        map->GetInstanceId(), buffs.c_str(), strag, members);
    sPlayerbotAIConfig.logEvent(ai, "FirstPullBuffs", buffs, std::to_string(strag));
}

bool PullStartAction::Execute(Event& event)
{
    bool result = false;
    PullStrategy* strategy = PullStrategy::Get(ai);
    if (strategy)
    {
        Unit* target = strategy->GetTarget();
        if (target)
        {
            NoteFirstPullBuffs(ai);
            // P-dr, AiPlayerbot.PullDruidCasterFaerieFire (PullSpellPolicy.h): out of bear or cat before the pull, so
            // the plain Faerie Fire (770, refused in form: 61) can go out from range. The pull multiplier mutes the
            // bear trigger (ACTION_MOVE + 9 < ACTION_INTERRUPT) while the pull has a target; once the fight starts,
            // the combat strategy shifts back to bear. One line a pull (NoteFormSwapLogged).
            // The gate is latched here, once a pull (the cast's own mana must not flip it to a walk-in); a druid
            // short of mana for the cast and the shift back walks in, with one skip line a pull.
            DruidCasterPullGate const casterGate = strategy->DruidCasterPull();
            strategy->LatchDruidCasterPull(casterGate);
            if (casterGate == DruidCasterPullGate::Pass)
            {
                ShapeshiftForm const form = bot->GetShapeshiftForm();
                if (form != FORM_NONE)
                    ai->RemoveShapeshift();
                if (strategy->NoteFormSwapLogged())
                    TB_LOG_BASIC("TortoiseBots: druid caster pull: %s ff 770 on %u (form %u, %.1f yd)", bot->GetName(),
                        target->GetEntry(), static_cast<uint32>(form), bot->GetDistance(target));
            }
            else if (casterGate == DruidCasterPullGate::LowMana && strategy->NoteFormSwapLogged())
            {
                uint32 have = 0;
                uint32 const need = strategy->DruidCasterPullMana(&have);
                TB_LOG_BASIC("TortoiseBots: druid caster pull: %s skipped on %u: %s (mana %u, needs %u)", bot->GetName(),
                    target->GetEntry(), DruidCasterPullGateName(casterGate), have, need);
            }

            if (strategy->GetPreActionName().empty())
                result = true;
            else
            {
                result = ai->DoSpecificAction(strategy->GetPreActionName(), event, true);
                if(result)
                    SetDuration(ai->GetAIInternalUpdateDelay());
            }

            // AiPlayerbot.PullFeralFormFaerieFire: a druid in bear or cat form, once a pull (PullSpellPolicy.h).
            FormPullSpell const inForm = strategy->DruidFormSwap();
            if (inForm != FormPullSpell::Keep && strategy->NoteFormSwapLogged())
                TB_LOG_BASIC("TortoiseBots: pull spell in form: %s on %u in form %u: %s", bot->GetName(), target->GetEntry(),
                    static_cast<uint32>(bot->GetShapeshiftForm()),
                    inForm == FormPullSpell::Feral ? "faerie fire (feral)" : "no faerie fire (feral), walking in");

            // Set the pet on passive mode during the pull. Save once: a
            // re-start while the pet is already passive must not overwrite
            // the pre-pull stance with REACT_PASSIVE (same guard as the
            // party hold above).
            Pet* pet = bot->GetPet();
            if (pet)
            {
                UnitAI* creatureAI = ((Creature*)pet)->AI();
                if (creatureAI)
                {
                    if (pet->GetReactState() != REACT_PASSIVE)
                        strategy->SetPetReactState(pet->GetReactState());
                    pet->SetReactState(REACT_PASSIVE);
                }
            }

            strategy->OnPullStarted();
        }
    }

    return result;
}


PullAction::PullAction(PlayerbotAI* ai, std::string name) : CastSpellAction(ai, name)
{
    InitPullAction();
}

// The body pull's walk-in that did not run, once per (puller, target) (step 71, R132). Pull turns can run on the T4
// runners: the once-set takes a lock, only on this refusal path.
static void NoteReachRefused(PlayerbotAI* ai, PullStrategy* strategy, Unit* target, float distance)
{
    Player* const bot = ai->GetBot();
    AiObjectContext* const context = ai->GetAiObjectContext();
    // T4: read-only rule E: not read-only but locked; every read and write of `logged` is under `lock` (a leaf
    // lock, refusal path only; std::mutex has a constexpr constructor, so no init lock, rule E2).
    static std::mutex lock;
    static std::unordered_map<uint64, uint64> logged; // puller guid -> the target last logged
    uint64 const puller = bot->GetObjectGuid().GetRawValue();
    uint64 const victim = target->GetObjectGuid().GetRawValue();
    {
        std::lock_guard<std::mutex> guard(lock);
        auto& last = logged[puller];
        if (last == victim)
            return;
        last = victim;
    }
    float reachRange = -1.0f;
    bool reachUseful = false;
    if (Action* reach = context->GetAction("reach pull"))
    {
        reachUseful = reach->isUseful();
        if (ReachPullAction* const reachPull = dynamic_cast<ReachPullAction*>(reach))
            reachRange = reachPull->GetReachRange();
    }
    TB_LOG_BASIC("TortoiseBots: pull reach refused: %s at %.1f yd of %s (entry %u): pull %s range %.1f, reach range %.1f "
        "useful %d, form %u, motion %u, stay %d, rooted %d", bot->GetName(), distance, target->GetName(),
        target->GetEntry(), strategy->GetPullActionName().c_str(), strategy->GetRange(), reachRange,
        reachUseful ? 1 : 0, static_cast<uint32>(bot->GetShapeshiftForm()),
        static_cast<uint32>(bot->GetMotionMaster()->GetCurrentMovementGeneratorType()),
        ai->HasStrategy("stay", ai->GetState()) ? 1 : 0, bot->HasUnitState(UNIT_STAT_CAN_NOT_MOVE) ? 1 : 0);
}

bool PullAction::Execute(Event& event)
{
    InitPullAction();

    PullStrategy* strategy = PullStrategy::Get(ai);
    if (strategy)
    {
        Unit* target = strategy->GetTarget();
        if (target)
        {
            // Check if we are on pull range. The "pull action" node also carries
            // "reach pull" as a prerequisite, so the queued path moves first;
            // this explicit branch covers the direct DoSpecificAction path used
            // by the .bot command, which bypasses prerequisites.
            const float distanceToTarget = target->GetDistance(bot);
            if (distanceToTarget > strategy->GetRange())
            {
                // The approach is still running: sample headway so a
                // progressing cross-room walk (issue #910) keeps its target
                // past the flat pull window instead of timing out mid-reach.
                strategy->NotePullApproach(distanceToTarget, sServerFacade.isMoving(bot));
                // Retry the reach pull action
                strategy->RequestPull(target, false);
                ai::Event reachEvent(event.GetSource(), "", event.GetOwner());
                bool const reached = ai->DoSpecificAction("reach pull", reachEvent, true);
                // Step 71 (R132): the tank stood ~38 yd short of the boss with no move line. When the walk-in does
                // not run and the tank is not moving, say why once per (puller, target): its distance, the reach's
                // own range against the pull's, its form and its motion.
                if (!reached && !sServerFacade.isMoving(bot))
                    NoteReachRefused(ai, strategy, target, distanceToTarget);
                return false;
            }

            if (sServerFacade.isMoving(bot))
            {
                // Force stop
                ai->StopMoving();
                strategy->RequestPull(target, false);
                return false;
            }

            // An assigned Patchwerk main waits at its firing point until every
            // soaker stands beside it in stance; the pull window still ends it.
            if (!PatchwerkSoakersReadyForPull(ai))
                return true;

            std::string actionName = strategy->GetPullActionName();

            // Execute the pull action. The AI's "current target" and the bot's
            // selection GUID must name the same unit: InvalidTargetValue reads
            // a mismatch as "invalid target", and the combat engine then wipes
            // the target and calls AttackStop() (the tank stood at the anchor
            // doing nothing while the mob beat on it). CastSpell restores the
            // pre-cast selection, so the selection is re-asserted after the
            // spell branch too.
            SET_AI_VALUE(Unit*, "current target", GetTarget());

            // The pulled mob is not in combat until the shot lands, and
            // InvalidTargetValue only lets a not-yet-engaged target through
            // when it is the bot's explicit "attack target". Without it the
            // combat engine drops the target every tick ("select new target"),
            // which cancels the shot before the arrow flies.
            AiObjectContext* pullContext = ai->GetAiObjectContext();
            pullContext->GetValue<ObjectGuid>("attack target")->Set(target->getObjectGuid());
            pullContext->GetValue<bool>("invalid target", "current target")->Reset();

            if (actionName == "reach pull")
            {
                // Body pull: the tank is in melee reach of the target, so the
                // pull has landed. Do not fail on the attack request itself -
                // a mounted tank cannot attack (Unit::Attack) and a repeated
                // request on the same victim returns false; failing here used
                // to leave the tank muted at the mob until the pull timeout.
                if (bot->IsMounted())
                    ai->Unmount();
                bot->Attack(target, true);
                bot->SetSelectionGuid(target->getObjectGuid());
                strategy->OnPullActionCompleted();
                return true;
            }
            else if (strategy->HasPullActionCast())
            {
                // The cast went out: wait for the arrow itself. In this core
                // "Shoot Bow" only opens the ranged auto-repeat - the arrow
                // flies a swing later (Unit::_UpdateAutoRepeatSpell), and the
                // next cast or any movement cancels it. Completing the pull on
                // the cast made the tank run back during the windup, so the
                // arrow never landed and the mob never aggroed.
                // Re-arm the pull request (no time reset): that is what keeps
                // this poll queued every tick while the tank stands still.
                strategy->RequestPull(target, false);

                if (PullTargetEngaged(target, bot) || strategy->GetPullActionCastAgeMs() >= kPullShotWaitMs)
                {
                    strategy->OnPullActionCompleted();
                    // Anchor the DPS join delay to the landing, not to the
                    // command: re-stamp every held party bot's combat-start
                    // clock so an ordinary pull holds for the full delay after
                    // the shot lands. Pullbacks keep the wide return-covering
                    // window here; the pull end narrows it to the join delay.
                    RestampPullParty(bot, 0, false, !strategy->IsCommandPullback());
                }
                return true;
            }
            else
            {
                bool const probe = PullCastProbeOn();
                if (probe)
                    ai->ClearLastCastCheckFail();
                if (ai->DoSpecificAction(actionName, event, true))
                {
                    bot->SetSelectionGuid(target->getObjectGuid());
                    // AiPlayerbot.PullSpellRetry: the held pull's spell went out (before NotePullActionCast).
                    if (strategy->HasPullRetry())
                        TB_LOG_BASIC("TortoiseBots: pull spell retry: %s %s on %u cast after %u ms held", bot->GetName(),
                            actionName.c_str(), target->GetEntry(), strategy->PullRetryHeldMs());
                    strategy->NotePullActionCast();
                    return true;
                }
                if (probe) // AiPlayerbot.PullCastProbe: the refusal for the pull's end line
                    strategy->NotePullCastRefused(static_cast<uint32>(ai->GetLastCastCheckFail()));
                return false;
            }
        }
    }

    return false;
}

// AiPlayerbot.PullSpellRetry (PullSpellPolicy.h): the pull spell refused "not yet" (SPELL_IN_PROGRESS: the seal
// pre-action's instant cast is still open on this tick; NOT_READY), or a seal pre-action whose aura is not up yet, holds
// the pull: it is re-armed (RequestPull, no time reset) so the "pull start" trigger runs the pre-action (a no-op once
// the seal is up) and this check again next tick. False: held this tick. Past kPullSpellRetryMs the pull goes on as
// before (one "gave up" line).
bool PullAction::HoldPullSpellRetry(PullStrategy* strategy, Unit* target, bool can, SpellCastResult check)
{
    std::string const pre = strategy->GetPreActionName();
    bool const sealMissing = pre.compare(0, 8, "seal of ") == 0 && !ai->HasAura(pre, bot);
    bool const notYet = (!can && (check == SPELL_FAILED_SPELL_IN_PROGRESS || check == SPELL_FAILED_NOT_READY)) ||
        (can && sealMissing);
    if (!notYet)
        return true;
    bool const first = !strategy->HasPullRetry();
    uint32 const heldMs = strategy->PullRetryHeldMs();
    if (PullSpellRetryHold(true, true, heldMs))
    {
        if (first)
            TB_LOG_BASIC("TortoiseBots: pull spell retry: %s %s on %u held (check %u, seal %s), up to %u ms",
                bot->GetName(), strategy->GetSpellName().c_str(), target->GetEntry(), static_cast<uint32>(check),
                sealMissing ? "not up" : "up or none", kPullSpellRetryMs);
        strategy->RequestPull(target, false);
        return false;
    }
    if (strategy->NotePullRetryGaveUp())
        TB_LOG_BASIC("TortoiseBots: pull spell retry: %s %s on %u gave up after %u ms (check %u, seal %s)", bot->GetName(),
            strategy->GetSpellName().c_str(), target->GetEntry(), heldMs, static_cast<uint32>(check),
            sealMissing ? "not up" : "up or none");
    return true;
}

bool PullAction::isPossible()
{
    InitPullAction();

    PullStrategy* strategy = PullStrategy::Get(ai);
    if (strategy)
    {
        // Waiting for the arrow: the spell cannot be cast again (that would
        // restart the ranged swing) and there is nothing left to check - the
        // action only has to observe the shot.
        if (strategy->HasPullActionCast())
            return true;

        if (strategy->GetPullActionName() == "reach pull")
            return true;

        std::string spellName = strategy->GetSpellName();
        Unit* target = strategy->GetTarget();
        if (!spellName.empty() && target)
        {
            // AiPlayerbot.PullCastProbe: the check's own result is kept for the pull's end line; off, the call as before.
            bool const probe = PullCastProbeOn();
            bool const retry = PullSpellRetryOn();
            SpellCastResult check = SPELL_CAST_OK;
            bool const can = ai->CanCastSpell(spellName, target, true, nullptr, true, false, false,
                (probe || retry) ? &check : nullptr);
            if (probe)
                strategy->NotePullCheck(static_cast<uint32>(check));
            if (retry && !HoldPullSpellRetry(strategy, target, can, check))
                return false;
            if (!can)
            {
                return false;
            }
        }
    }

    return true;
}

void PullAction::InitPullAction()
{
    // Get the pull action spell name from the strategy
    PullStrategy* strategy = PullStrategy::Get(ai);
    if (strategy)
    {
        std::string spellName = strategy->GetSpellName();
        if (!spellName.empty())
        {
            // Forced: the spell id is read again, not kept from the object's first pull (a rank learned since, a
            // spell unknown then: id 0 and never possible). Step 71 (R132), same class as the reach pull's range.
            SetSpellName(spellName, "spell id", true);

            float spellRange;
            if (ai->GetSpellRange(spellName, &spellRange))
            {
                range = spellRange;
            }
        }
        else
        {
            // A body pull ("reach pull"): the last ranged pull's spell range no longer applies.
            range = ATTACK_DISTANCE;
        }
    }
}

bool PullAction::isUseful()
{
    // Waiting for the arrow: the spell's own usefulness no longer applies, and
    // the action has to stay eligible or the wait would never be observed.
    PullStrategy* strategy = PullStrategy::Get(ai);
    if (strategy && strategy->HasPullActionCast())
        return true;

    InitPullAction(); // this pull's spell and range, not the object's first pull's (step 71)
    return CastSpellAction::isUseful();
}

bool EndPullAction::isUseful()
{
    PullStrategy* strategy = PullStrategy::Get(ai);
    return strategy && strategy->HasPullStarted();
}

bool PullEndAction::Execute(Event& event)
{
    PullStrategy* strategy = PullStrategy::Get(ai);
    if (strategy)
    {
        // Restore the tank's own pet stance. Member pets restore themselves:
        // each held member parked its stance on its own AI and its own
        // EndPullWindow puts it back when its window ends - including a
        // member that left the group, logged out or died mid-hold, which
        // this loop (current members only) can never reach.
        ai->RestorePullHoldPet();
        {
            Pet* pet = bot->GetPet();
            if (pet)
            {
                UnitAI* creatureAI = ((Creature*)pet)->AI();
                if (creatureAI)
                {
                    if (pet->GetReactState() == REACT_PASSIVE)
                        pet->SetReactState(strategy->GetPetReactState());
                }
            }
        }

        // Per-command return mode: restore the tank's default before erasing
        // anything, so an ordinary pull re-arms the tank kit and a pullback
        // never leaks into the next command.
        bool wasCommand = strategy->IsCommandActive();
        bool wasPullback = strategy->IsCommandPullback();
        bool hadPullBack = strategy->HadPullBack();
        if (wasCommand && (wasPullback != hadPullBack))
        {
            ai->ChangeStrategy((hadPullBack ? "+" : "-") + std::string("pull back"),
                BotState::BOT_STATE_ALL);
        }

        // A pull cannot outlive its tank (the dead-engine "pull end" trigger
        // has already released the held party): finish the bookkeeping, but do
        // not park a corpse on the anchor or re-stamp the party's join window.
        const bool alive = bot->IsAlive();

        // Did the pull land at all? Only a mob that came for the party can be
        // handed to the tank's rotation; a pull that never landed (blocked
        // shot, target in evade, approach timeout) leaves it untouched.
        Unit* pullTarget = alive ? strategy->GetTarget() : nullptr;
        const bool landed = pullTarget && PullTargetEngaged(pullTarget, bot) &&
            pullTarget->IsAlive() && pullTarget->IsInWorld() &&
            pullTarget->GetMapId() == bot->GetMapId() && bot->IsValidAttackTarget(pullTarget);

        // The tank is back and takes the fight over here: this is the moment a
        // pullback's join window counts from. Narrow every held party bot's
        // wait window to the join delay and restart its clock, so the DPS
        // arrive joinDelay after the tank is back instead of after the wide
        // return-covering window placed at the command.
        if (landed && wasCommand && wasPullback)
            RestampPullParty(bot, strategy->GetCommandJoinDelay(), true, true);

        // Remove the saved pull position
        AiObjectContext* context = ai->GetAiObjectContext();

        if (landed)
        {
            // Hand the pulled mob over to the tank's own rotation. OnPullEnded
            // below drops the pull target, and a target that only lived there
            // left the tank idle: InvalidTargetValue reads an AI "current
            // target" that does not match the bot selection GUID as "invalid
            // target", so the combat engine wiped it and called AttackStop()
            // instead of fighting. Keep the mob as the live target (selection,
            // current target, attack target) and the tank's normal rotation
            // takes it from here - for a pullback it does so at the anchor,
            // where the mob comes to it.
            context->GetValue<ObjectGuid>("attack target")->Set(pullTarget->getObjectGuid());
            SET_AI_VALUE(Unit*, "current target", pullTarget);
            bot->SetSelectionGuid(pullTarget->getObjectGuid());
        }
        else
        {
            // The pull failed: nothing was engaged by the request itself. When
            // the tank is not fighting, that means there is no fight to hand
            // over: drop every trace of the target the request stamped on the
            // bot. A live, hostile "attack target" is what CombatEndTrigger
            // waits on, so leaving it behind kept the tank inside the combat
            // engine - no fight, no follow - for good, and (in a dungeon) also
            // blocked every later "should pull". Clearing it lets the combat
            // state end and the tank go back to following the party.
            //
            // When the tank is already in a live fight (intercepted by the rest
            // of the pack while the shot was in the air), the wipe would end a
            // fight that is happening: drop only what still names the unengaged
            // pull target - the combat engine re-picks an attacker on its own
            // tick (mod-playerbots' pull end clears just the current target).
            // The held party releases either way: the fight is now, not after
            // a join window.
            const bool fighting = !bot->GetAttackers().empty();
            if (fighting)
            {
                if (pullTarget)
                {
                    if (AI_VALUE(Unit*, "current target") == pullTarget)
                        SET_AI_VALUE(Unit*, "current target", nullptr);
                    if (AI_VALUE(ObjectGuid, "attack target") == pullTarget->getObjectGuid())
                        context->GetValue<ObjectGuid>("attack target")->Reset();
                    if (bot->GetSelectionGuid() == pullTarget->getObjectGuid())
                        bot->SetSelectionGuid(ObjectGuid());
                }
            }
            else
            {
                context->GetValue<ObjectGuid>("attack target")->Reset();
                SET_AI_VALUE(Unit*, "current target", nullptr);
                bot->SetSelectionGuid(ObjectGuid());
            }

            // Free the party now: the wait window they were given exists to
            // cover the pull that is coming, and it is not. They release
            // themselves on their next tick ("pull hold expired").
            ReleaseHeldPartyNow(bot);
        }

        PositionMap& posMap = AI_VALUE(PositionMap&, "position");
        PositionEntry stayPosition = posMap["pull"];
        if (stayPosition.isSet())
        {
            // After a pullback that landed, the tank holds the anchor for the
            // join window: drop a stay at the anchor position so the tank
            // fights the incoming mob in the corner instead of drifting back
            // out. The same anchor goes into "pull hold" as the tank's own
            // copy, so the hold can be released once that fight is over -
            // without it the tank would stand there for good. A pull that never
            // landed parks nobody: there is no fight at the anchor.
            if (landed && wasCommand && wasPullback)
            {
                PositionEntry tankStay = posMap["stay"];
                tankStay.Set(stayPosition.x, stayPosition.y, stayPosition.z, stayPosition.mapId);
                ai->SetMovementStrategy("stay");
                posMap["stay"] = tankStay;
                posMap["pull hold"] = tankStay;
            }
            posMap.erase("pull");
        }
        // The held party releases itself per bot once its own join window
        // elapses ("pull hold expired" trigger): the tank must not drop the
        // wait window here, or the join delay would be zero.

        // Back to a normal movement mode. The tactical request that started the
        // pull dropped the tank's previous hold (RelaxTacticalMovement), and a
        // bot that was parked before it would otherwise be left with no
        // movement strategy at all - standing where the pull ended until the
        // next order. The anchor hold (a landed pullback) is a movement
        // strategy of its own, so this leaves it alone.
        if (!ai->HasActiveMovementStrategy())
            ai->EnsureDefaultMovementStrategy();

        strategy->OnPullEnded();
        return true;
    }

    return false;
}

bool ReleasePullHoldAction::Execute(Event& event)
{
    (void)event;
    // Ending the pull's window is the release: dropping its own "wait for
    // attack" frees the anchor hold (marker + the stay it owns) with it
    // (PlayerbotAI::ChangeStrategy), and a "wait for attack" the player set
    // stays while only the anchor goes. The release line and the reason
    // clear live in EndPullWindow (the single release point), so the direct
    // callers (strategy orders, resets, preset reloads) log and clear too;
    // the trigger's stored reason (or "order" when empty) travels as the
    // explicit reason here.
    std::string const reason = ai->PullReleaseReason();
    ai->EndPullWindow(reason.empty() ? "order" : reason.c_str());
    return true;
}
