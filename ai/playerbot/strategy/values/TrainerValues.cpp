
#include "playerbot/playerbot.h"
#include "TrainerValues.h"
#include "SharedValueContext.h"
#include "playerbot/PlayerbotHelpMgr.h"
#include "../../../../runtime/policy/provision/TradeTrainerPolicy.h"
#include "../../../../runtime/ProfessionGrantPolicy.h"
#include "playerbot/policy/gear/SpellRankPolicy.h"
#include "playerbot/policy/gear/TrainerListPolicy.h"
#include "BudgetValues.h"

using namespace ai;

bool ai::TrainerSpellLearnableNow(Player* bot, TrainerSpell const* tSpell)
{
    if (!tSpell || bot->GetTrainerSpellState(tSpell) != TRAINER_SPELL_GREEN)
        return false;

    SpellEntry const* proto = sServerFacade.LookupSpellInfo(tSpell->spell);
    if (!proto)
        return false;

    // Same walk as TrainerAction::Learn: the row teaches through its
    // learn-spell effects, and each taught spell's own level decides.
    for (int j = 0; j < 3; ++j)
    {
        if (proto->Effect[j] != SPELL_EFFECT_LEARN_SPELL || !proto->EffectTriggerSpell[j])
            continue;

        SpellEntry const* taughtInfo = sServerFacade.LookupSpellInfo(proto->EffectTriggerSpell[j]);
        if (!taughtInfo || ai::SpellRankTeachableNow(bot->GetLevel(), taughtInfo->spellLevel,
                taughtInfo->spellLevel != 0, true))
            return true;
    }

    return false;
}

uint32 ai::TrainerSpellPrice(TrainerSpell const* tSpell, float discountMod)
{
    return uint32(floor(tSpell->spellCost * discountMod));
}

bool ai::TrainerTrainsForFree(PlayerbotAI* ai)
{
    return sPlayerbotAIConfig.autoTrainSpells == "free" || ai->HasCheat(BotCheatMask::gold);
}

uint32 ai::TrainerSpendableMoney(PlayerbotAI* ai, TrainerType type)
{
    if (TrainerTrainsForFree(ai))
        return UINT32_MAX;

    NeedMoneyFor budget = NeedMoneyFor::anything;
    switch (type)
    {
    case TRAINER_TYPE_CLASS:
        budget = NeedMoneyFor::spells;
        break;
    case TRAINER_TYPE_MOUNTS:
        budget = NeedMoneyFor::mount; //Only train mounts when you can actually buy mount
        break;
    case TRAINER_TYPE_TRADESKILLS:
        budget = NeedMoneyFor::skilltraining;
        break;
    default:
        budget = NeedMoneyFor::anything;
        break;
    }

    AiObjectContext* context = ai->GetAiObjectContext();
    return AI_VALUE2(uint32, "free money for", (uint32)budget);
}


trainableSpellMap* TrainableSpellMapValue::Calculate()
{
    trainableSpellMap* spellMap = new trainableSpellMap;

    //           template, trainer
    std::unordered_map <uint32, std::vector<CreatureInfo const*>> trainerTemplateIds;

    //Select all trainer lists and their trainers.
    for (uint32 id = 0; id < sCreatureStorage.GetMaxEntry(); ++id)
    {
        CreatureInfo const* creatureInfo = sCreatureStorage.LookupEntry<CreatureInfo>(id);
        if (!creatureInfo)
            continue;

        if (!creatureInfo->trainer_type && !creatureInfo->trainer_class)
            continue;

        if(creatureInfo->trainer_id)
            trainerTemplateIds[creatureInfo->trainer_id].push_back(creatureInfo);
        else
            trainerTemplateIds[id].push_back(creatureInfo);
    }

    for (auto& [templateOrEntryId, trainers] : trainerTemplateIds)
    {
        TrainerSpellData const* trainer_spells = sObjectMgr.GetNpcTrainerTemplateSpells(templateOrEntryId);
        if (!trainer_spells)
            trainer_spells = sObjectMgr.GetNpcTrainerSpells(templateOrEntryId);

        if (!trainer_spells)
            continue;

        CreatureInfo const* firstTrainer = trainers.front();

        TrainerType trainerType = (TrainerType)firstTrainer->trainer_type;

        uint32 spellRequirement = 0;
        if (trainerType == TRAINER_TYPE_CLASS || trainerType == TRAINER_TYPE_PETS)
            spellRequirement = firstTrainer->trainer_class;
        else if (trainerType == TRAINER_TYPE_MOUNTS)
            spellRequirement = firstTrainer->trainer_race;

        for (auto& [id, trainerSpell] : trainer_spells->spellList)
        {
            const TrainerSpell* sameTrainerSpell = &trainerSpell;
            for (auto& [otherTrainerSpell, trainers] : (*spellMap)[trainerType][spellRequirement])
            {
                if (otherTrainerSpell->spell != trainerSpell.spell)
                    continue;

                if (otherTrainerSpell->spellCost != trainerSpell.spellCost)
                    continue;

                if (otherTrainerSpell->reqSkill != trainerSpell.reqSkill)
                    continue;

                if (otherTrainerSpell->reqSkillValue != trainerSpell.reqSkillValue)
                    continue;

                if (otherTrainerSpell->reqLevel != trainerSpell.reqLevel)
                    continue;

                sameTrainerSpell = otherTrainerSpell;
                break;
            }

            if (trainerType == TRAINER_TYPE_TRADESKILLS)
            {
                if (trainerSpell.reqSkill)
                    spellRequirement = trainerSpell.reqSkill;
                else
                {
                    // exist, already checked at loading
                    SpellEntry const* spell = sSpellTemplate.LookupEntry<SpellEntry>(trainerSpell.spell);

                    spellRequirement = spell->EffectMiscValue[1];
                }
            }

            for (auto& trainer : trainers)
                (*spellMap)[trainerType][spellRequirement][sameTrainerSpell].push_back(trainer->entry);
        }
    }

    return spellMap;
}

// The kept list, or a new one when the signature changed. In the first hour of a server run
// some kept lists are made anew too, to see that they are still right.
template <class List, class Make>
static List KeptOrNew(TrainerLists::Which which, Player* bot, bool& calculated, TrainerStateSignature& signature, List const& kept, Make make)
{
    TrainerStateSignature const now = TrainerStateSignature::Of(bot);
    if (calculated && now == signature)
    {
        if (!TrainerLists::KeptAndCompare(TrainerLists::Counters(), which, sWorld.GetUptime()))
            return kept;

        List fresh = make();
        TrainerLists::Compared(TrainerLists::Counters(), which, fresh == kept);
        return fresh;
    }
    calculated = true;
    signature = now;
    TrainerLists::Made(TrainerLists::Counters(), which);
    return make();
}

TrainerStateSignature TrainerStateSignature::Of(Player* bot)
{
    TrainerStateSignature s;
    s.level = bot->GetLevel();
    // As Player::HasSpell counts them: a removed or disabled spell is not known.
    for (auto const& [spellId, spell] : bot->GetSpellMap())
        if (spell.state != PLAYERSPELL_REMOVED && !spell.disabled)
            s.knownSpells += TrainerLists::Share(spellId);
    s.freeProfessionPoints = bot->GetFreePrimaryProfessionPoints();
    // Every skill with its value and permanent bonus (Player::GetSkillValueBase; Player.cpp PLAYER_SKILL_INDEX layout: id,
    // value, bonus per slot, each in the low half but the permanent bonus). Gear and lures change only the temporary
    // bonus, which no trainer asks for.
    for (uint32 slot = 0; slot < PLAYER_MAX_SKILLS; ++slot)
    {
        uint32 const field = PLAYER_SKILL_INFO_1_1 + slot * 3;
        uint32 const skill = bot->GetUInt32Value(field) & 0xFFFF;
        if (!skill)
            continue;
        uint32 const base = (bot->GetUInt32Value(field + 1) & 0xFFFF) + (bot->GetUInt32Value(field + 2) >> 16);
        s.skills += TrainerLists::Share((skill << 16) | (base & 0xFFFF));
    }
    return s;
}

std::vector<TrainerSpell const*> TrainableSpellsValue::Calculate()
{
    return KeptOrNew(TrainerLists::kSpells, bot, calculated, signature, value, [this] { return MakeList(); });
}

std::vector<TrainerSpell const*> TrainableSpellsValue::MakeList()
{
    std::vector<TrainerSpell const*> trainableSpells;

    int8 qualifierType = getQualifier().empty() ? -1 : stoi(getQualifier());

    trainableSpellMap* spellMap = GAI_VALUE(trainableSpellMap*, "trainable spell map");

    for (auto& [trainerType, spellReqList] : *spellMap)
    {
        if (trainerType >= 0 && trainerType != qualifierType)
            continue;

        for (auto& [requirement, trainerSpellList] : spellReqList)
        {
            if (trainerType == TRAINER_TYPE_CLASS && requirement != bot->GetClass())
                continue;
            if (trainerType == TRAINER_TYPE_MOUNTS && requirement != bot->GetRace())
                continue;

            for (auto& [trainerSpell, trainers] : trainerSpellList)
            {
                // Green AND teachable at this level: the same rule the visit
                // applies (TrainerSpellLearnableNow), so the trip decision, the
                // spell reserve ("train cost") and the trainer list never count
                // a rank the trainer will refuse to teach.
                if (!TrainerSpellLearnableNow(bot, trainerSpell))
                    continue;

                // Skip initial profession training below the pool grant level:
                // pool bots earn their primary pair at PRIMARY_PROFESSION_MIN_LEVEL
                // (5), so rank-1 profession spells become trainable from the same
                // level instead of 10.
                if (!TortoiseBots::IsRankOneProfessionTrainable(bot->GetLevel()) && sSpellMgr.IsProfessionSpell(trainerSpell->spell) && sSpellMgr.GetSpellRank(trainerSpell->spell) == 1)
                    continue;

                trainableSpells.push_back(trainerSpell);
            }
        }
    }

    return trainableSpells;
}

std::string TrainableSpellsValue::Format()
{
    std::vector<std::string> vec;
    for (auto t : value) {
        SpellEntry const* spell = sServerFacade.LookupSpellInfo(t->spell);
        if (!spell)
            continue;
        vec.push_back(chat->formatSpell(spell));
    }

    return sPlayerbotHelpMgr.makeList(vec, "[<part>]");
}

std::vector<int32> AvailableTrainersValue::Calculate()
{
    return KeptOrNew(TrainerLists::kTrainers, bot, calculated, signature, value, [this] { return MakeList(); });
}

std::vector<int32> AvailableTrainersValue::MakeList()
{
    // That value may answer from up to two seconds ago, before the spell or level that
    // brought us here, and this list is kept until the next such change. So it looks again.
    RESET_AI_VALUE2(std::vector<TrainerSpell const*>, "trainable spells", getQualifier());
    std::vector<TrainerSpell const*> trainableSpells = AI_VALUE2(std::vector<TrainerSpell const*>, "trainable spells", getQualifier());
    std::vector<int32> retTrainers;

    int8 qualifierType = getQualifier().empty() ? -1 : stoi(getQualifier());

    trainableSpellMap* spellMap = GAI_VALUE(trainableSpellMap*, "trainable spell map");

    for (auto& [trainerType, spellReqList] : *spellMap)
    {
        if (trainerType >= 0 && trainerType != qualifierType)
            continue;

        for (auto& [requirement, trainerSpellList] : spellReqList)
        {
            if (trainerType == TRAINER_TYPE_CLASS && requirement != bot->GetClass())
                continue;
            if (trainerType == TRAINER_TYPE_MOUNTS && requirement != bot->GetRace())
                continue;

            for (auto& [trainerSpell, trainers] : trainerSpellList)
            {
                if (std::find(trainableSpells.begin(), trainableSpells.end(), trainerSpell) == trainableSpells.end())
                    continue;

                // Trade trainers teach the bot's OWN craft only: for TRADESKILLS
                // the map key is the spell's skill id, so a herbalism trainer
                // never qualifies a miner. Without this every green rank-1 in
                // the world qualified every trade trainer, and level-5 bots
                // walked to whichever craft was nearest, learning nothing.
                if (trainerType == TRAINER_TYPE_TRADESKILLS &&
                    !TradeSpellJustifiesTrip(requirement, bot->HasSkill((uint16)requirement),
                        sSpellMgr.IsPrimaryProfessionFirstRankSpell(trainerSpell->spell),
                        bot->GetFreePrimaryProfessionPoints() > 0))
                    continue;

                for (auto& trainer : trainers)
                {
                    if(std::find(retTrainers.begin(), retTrainers.end(), trainer) == retTrainers.end())
                        retTrainers.push_back(trainer);
                }
            }
        }
    }

    return retTrainers;
}

uint32 TrainCostValue::Calculate()
{
    uint32 TotalCost = 0;

    for (auto& spells : AI_VALUE2(std::vector<TrainerSpell const*>, "trainable spells", getQualifier()))
        TotalCost += spells->spellCost;

    return TotalCost;
}
