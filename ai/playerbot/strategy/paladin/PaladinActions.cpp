
#include "playerbot/playerbot.h"
#include "PaladinActions.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/GroupMembers.h"
#include "PaladinBlessingOrderPolicy.h"
#include "playerbot/RunTuningConfig.h"
#include "playerbot/policy/heal/BlessingCoveragePolicy.h"
#include "../generic/ClassChoicePolicy.h"

using namespace ai;

bool CastJudgementAction::isUseful()
{
    if (!ai->HasAnyAuraOf(bot, "seal of justice", "seal of command", "seal of righteousness", "seal of light", "seal of wisdom",
            "seal of the crusader", NULL))
        return false;

    return AI_VALUE2(uint8, "mana", "self target") >= sPlayerbotAIConfig.mediumMana;
}

bool CastJudgementAction::Execute(Event& event)
{
    char const* seal = "";
    for (char const* name : { "seal of righteousness", "seal of light", "seal of wisdom", "seal of the crusader",
            "seal of command", "seal of justice" })
    {
        if (ai->HasAura(name, bot))
        {
            seal = name;
            break;
        }
    }
    if (!CastMeleeDebuffSpellAction::Execute(event))
        return false;
    // The seal is spent: the next seal cast logs how long the slot stayed empty (CastBuffSpellAction::Execute).
    context->GetValue<int>("manual int", "judgement spent seal ms")->Set((int)WorldTimer::getMSTime() | 1);
    // Logged in a group or a dungeon only: the open world's grinding paladins would flood bot_events.
    if (bot->GetGroup() || (bot->FindMap() && bot->GetMap()->IsDungeon()))
        sPlayerbotAIConfig.logEvent(ai, "Judgement", seal, std::to_string(bot->GetLevel()));
    return true;
}

bool CastConsecrationAction::isUseful()
{
    if (!CastSpellAction::isUseful())
        return false;

    uint8 const mana = AI_VALUE2(uint8, "mana", "self target");
    if (mana < sPlayerbotAIConfig.mediumMana)
        return false;

    // Enemies that would actually stand in it (8yd radius around the paladin).
    uint32 inReach = 0;
    for (ObjectGuid const& guid : AI_VALUE(std::list<ObjectGuid>, "attackers"))
    {
        Unit* const attacker = ai->GetUnit(guid);
        if (attacker && attacker->IsAlive() && bot->GetDistance(attacker) <= 8.0f)
            ++inReach;
    }

    if (inReach >= 3)
        return true;

    return inReach == 2 && mana >= 70;
}

// "no paladin aura" queues this fallback next to the spec aura, and a queued
// basket outlives the tick (ExpireActionTime). Once the spec aura has landed,
// a stale fallback would cast the first aura the bot does not have and swap
// it out. Only act while the bot has none of its own auras up.
bool CastPaladinAuraAction::isUseful()
{
    static const char* const kAuras[] =
    {
        "devotion aura", "retribution aura", "concentration aura", "sanctity aura",
        "shadow resistance aura", "fire resistance aura", "frost resistance aura", "crusader aura"
    };

    for (const char* aura : kAuras)
    {
        if (AI_VALUE2(uint32, "spell id", aura) && ai->HasMyAura(aura, bot))
            return false;
    }

    return true;
}

bool CastPaladinAuraAction::Execute(Event& event)
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty() && !ai->HasAura(ordered, bot))
    {
        if (ai->CastSpell(ordered, bot, nullptr, false))
            SetDuration(1.0f);
        return true;
    }
    std::vector<std::string> altAuras;
    std::vector<std::string> haveAuras;
    altAuras.push_back("devotion aura");
    altAuras.push_back("retribution aura");
    altAuras.push_back("concentration aura");
    altAuras.push_back("sanctity aura");
    altAuras.push_back("shadow resistance aura");
    altAuras.push_back("fire resistance aura");
    altAuras.push_back("frost resistance aura");
    altAuras.push_back("crusader aura");

    for (auto aura : altAuras)
    {
        if (AI_VALUE2(uint32, "spell id", aura))
            haveAuras.push_back(aura);
    }

    if (haveAuras.empty())
    {
        return false;
    }

    for (auto aura : haveAuras)
    {
        if (!ai->HasAura(aura, bot))
        {
            uint32 spellDuration = sPlayerbotAIConfig.globalCoolDown;
            bool executed = ai->CastSpell(aura, bot, nullptr, false);
            if (executed)
            {
                SetDuration(1.0f);
            }

            return executed;
        }
    }

    return false;
}

bool CastDevotionAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty())
        return ordered == "devotion aura";
    return CastBuffSpellAction::isUseful();
}

bool CastRetributionAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty())
        return ordered == "retribution aura";
    return CastBuffSpellAction::isUseful();
}

bool CastConcentrationAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty())
        return ordered == "concentration aura";
    return CastBuffSpellAction::isUseful();
}

bool CastShadowResistanceAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty())
        return ordered == "shadow resistance aura";
    return CastBuffSpellAction::isUseful();
}

bool CastFrostResistanceAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty())
        return ordered == "frost resistance aura";
    return CastBuffSpellAction::isUseful();
}

bool CastFireResistanceAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty())
        return ordered == "fire resistance aura";
    return CastBuffSpellAction::isUseful();
}

bool CastCrusaderAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty())
        return ordered == "crusader aura";
    return CastBuffSpellAction::isUseful();
}

bool CastSanctityAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (!ordered.empty())
        return ordered == "sanctity aura";
    return CastBuffSpellAction::isUseful();
}

std::string ai::OrderedAuraFor(PlayerbotAI* ai)
{
    std::string const spell = ChoiceSpell(0,
        ai->GetAiObjectContext()->GetValue<std::string>("manual saved string", ChoiceOrderKey(0))->Get());
    if (spell.empty() || !ai->HasSpell(spell))
        return std::string();
    return spell;
}

bool CastChoiceAuraAction::isUseful()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (ordered.empty() || ai->HasMyAura(ordered, bot))
        return false;
    SetSpellName(ordered);
    return CastBuffSpellAction::isUseful();
}

bool CastChoiceAuraAction::isPossible()
{
    std::string const ordered = OrderedAuraFor(ai);
    if (ordered.empty())
        return false;
    SetSpellName(ordered);
    return CastBuffSpellAction::isPossible();
}

bool CastChoiceAuraAction::Execute(Event& event)
{
    std::string const ordered = OrderedAuraFor(ai);
    if (ordered.empty())
        return false;
    bool const cast = ai->CastSpell(ordered, bot, nullptr, false);
    if (cast)
        SetDuration(1.0f);
    return cast;
}

std::string ai::OrderedBlessingFor(PlayerbotAI* ai, Unit* target)
{
    if (!target || !target->IsPlayer())
        return std::string();
    Player* const player = static_cast<Player*>(target);
    int const classIndex = BlessingOrderClassIndexById(player->GetClass());
    if (classIndex < 0)
        return std::string();
    std::string const playersStored = ai->GetAiObjectContext()->GetValue<std::string>("manual saved string", BlessingOrderPlayersKey())->Get();
    std::string const classStored = ai->GetAiObjectContext()->GetValue<std::string>("manual saved string", BlessingOrderKey(classIndex))->Get();
    std::string const spell = ResolveBlessingOrderSpell(playersStored, player->GetName(), classStored);
    if (spell.empty() || !ai->HasSpell(spell))
        return std::string();
    // A tank bot cancels Salvation at once, so the order would be recast forever.
    PlayerbotAI* const targetAi = PlayerbotAIStorage::Instance().GetAI(player);
    if (spell == "blessing of salvation" && targetAi && targetAi->ContainsStrategy(STRATEGY_TYPE_TANK))
        return std::string();
    return spell;
}

std::string ai::OrderedBlessingCast(PlayerbotAI* ai, Unit* target, std::string const& ordered, bool greater)
{
    std::string const greaterOrdered = "greater " + ordered;
    if (ai->HasAura(ordered, target) || ai->HasAura(greaterOrdered, target))
        return std::string();
    std::string const spell = greater ? greaterOrdered : ordered;
    return ai->CanCastSpell(spell, target, 0, nullptr, true) ? spell : std::string();
}

Unit* CastBlessingAction::GetTarget()
{
    return bot;
}

bool CastBlessingAction::isPossible()
{
    Unit* target = GetTarget();
    if (target)
    {
        std::string blessing = GetBlessingForTarget(target);
        if (!blessing.empty())
        {
            SetSpellName(blessing);
            return CastSpellAction::isPossible();
        }
    }

    return false;
}

std::string CastBlessingAction::GetBlessingForTarget(Unit* target)
{
    // Same one-slot-per-paladin rule as the on-party choice below: only one
    // of THIS bot's blessings sits on a member at a time. Own live aura
    // stands; another caster's never blocks — different casters stack.
    std::string chosenBlessing = "";
    if (target)
    {
        std::string const ordered = OrderedBlessingFor(ai, target);
        if (!ordered.empty())
            return OrderedBlessingCast(ai, target, ordered, greater);

        static char const* const kBlessings[] =
        {
            "blessing of might", "blessing of wisdom", "blessing of kings",
            "blessing of sanctuary", "blessing of salvation", "blessing of light",
        };
        for (char const* base : kBlessings)
        {
            std::string const single(base);
            if (ai->HasMyAura(single, target) || ai->HasMyAura("greater " + single, target))
                return std::string();
        }
        std::vector<std::string> possibleBlessings = GetPossibleBlessingsForTarget(target);
        for (const std::string& blessing : possibleBlessings)
        {
            const std::string greaterBlessing = "greater " + blessing;
            if (ai->HasAura(blessing, target) || ai->HasAura(greaterBlessing, target))
                continue;
            if ((greater && ai->CanCastSpell(greaterBlessing, target, 0, nullptr, true)) ||
                (!greater && ai->CanCastSpell(blessing, target, 0, nullptr, true)))
            {
                chosenBlessing = greater ? greaterBlessing : blessing;
                break;
            }
        }
    }

    return chosenBlessing;
}

std::vector<std::string> CastPveBlessingAction::GetPossibleBlessingsForTarget(Unit* target) const
{
    std::vector<std::string> blessings;
    if (target && target->IsPlayer())
    {
        Player* player = (Player*)target;
        if (ai->IsTank(player))
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light", "blessing of wisdom" };
            }
        }
        else if (ai->IsHeal(player))
        {
            blessings = { "blessing of wisdom", "blessing of kings", "blessing of light", "blessing of sanctuary", "blessing of might" };
        }
        else
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of might", "blessing of kings", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of might", "blessing of kings", "blessing of light", "blessing of wisdom", "blessing of sanctuary" };
            }
        }
    }

    return blessings;
}

std::vector<std::string> CastPvpBlessingAction::GetPossibleBlessingsForTarget(Unit* target) const
{
    std::vector<std::string> blessings;
    if (target && target->IsPlayer())
    {
        Player* player = (Player*)target;
        if (ai->IsTank(player))
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light", "blessing of wisdom" };
            }
        }
        else if (ai->IsHeal(player))
        {
            blessings = { "blessing of wisdom", "blessing of kings", "blessing of light", "blessing of sanctuary", "blessing of might" };
        }
        else
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of might", "blessing of kings", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of might", "blessing of kings", "blessing of light", "blessing of wisdom", "blessing of sanctuary" };
            }
        }
    }

    return blessings;
}

std::vector<std::string> CastRaidBlessingAction::GetPossibleBlessingsForTarget(Unit* target) const
{
    std::vector<std::string> blessings;
    if (target && target->IsPlayer())
    {
        Player* player = (Player*)target;
        if (ai->IsTank(player))
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light", "blessing of wisdom" };
            }
        }
        else if (ai->IsHeal(player))
        {
            blessings = { "blessing of wisdom", "blessing of kings", "blessing of light", "blessing of sanctuary", "blessing of might" };
        }
        else
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of might", "blessing of kings", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of might", "blessing of kings", "blessing of light", "blessing of wisdom", "blessing of sanctuary" };
            }
        }
    }

    return blessings;
}

Unit* CastBlessingOnPartyAction::GetTarget()
{
    // NOTE: PaladinTriggers.cpp FindBlessingCandidate duplicates this scan
    // for the trigger side (different base class, no shared helper). Keep
    // the two in sync: same order, same visit rule (member lacks an uncovered
    // pick from this bot), self included.
    static char const* const kBlessings[] =
    {
        "blessing of might", "blessing of wisdom", "blessing of kings",
        "blessing of sanctuary", "blessing of salvation", "blessing of light",
    };

    bool knowsAny = false;
    for (char const* blessing : kBlessings)
    {
        if (AI_VALUE2(uint32, "spell id", blessing))
        {
            knowsAny = true;
            break;
        }
    }

    if (!knowsAny)
    {
        return nullptr;
    }

    Group* group = bot ? bot->GetGroup() : nullptr;
    if (!group)
    {
        return nullptr;
    }

    // Same member order as PartyMemberValue (healers, tanks, others) so the
    // first gap found is the most urgent one; unlike that search the bot
    // itself is included — its own class bucket still needs the Greater
    // cast (the ret that uniquely knows Kings must cover its own class).
    std::list<Player*> healers, tanks, others;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member->GetMapId() != bot->GetMapId())
            continue;
        // Hidden GM masters (VISIBILITY_OFF) can never land a spell: the
        // core drops them in Spell::CheckTarget after the cast starts, so
        // they read as "bare" forever and wedge the scan (PartyMemberValue::
        // Check skips them the same way; paladin loop 2026-10-11).
        if (member != bot && member->GetVisibility() == VISIBILITY_OFF)
            continue;
        if (member == bot)
        {
            others.push_back(member);
            continue;
        }
        if (ai->IsHeal(member))
            healers.push_back(member);
        else if (ai->IsTank(member))
            tanks.push_back(member);
        else
            others.push_back(member);
    }

    std::list<Player*> order;
    order.insert(order.end(), healers.begin(), healers.end());
    order.insert(order.end(), tanks.begin(), tanks.end());
    order.insert(order.end(), others.begin(), others.end());

    // One slot per member PER PALADIN (core: one SPELL_BLESSING per target
    // per caster): visit a member when this bot has no live blessing on it
    // and at least one role-priority pick is uncovered by any caster.
    // Another paladin's aura never blocks the visit — different casters
    // stack, so each member converges to one blessing from EACH paladin.
    for (Player* member : order)
    {
        if (sServerFacade.getDistance2d(member, bot) > 30.0f)
            continue;
        if (GetBlessingForTarget(member).empty())
            continue;
        if (sServerFacade.IsWithinLOSInMap(bot, member))
            return member;
    }

    // Pets come after every player. Greater blessings never reach pets.
    if (!greater)
    {
        for (Player* member : order)
        {
            Pet* pet = member->GetPet();
            if (!pet || !pet->IsInWorld() || !pet->IsAlive())
                continue;
            if (sServerFacade.getDistance2d(pet, bot) > 30.0f)
                continue;
            if (GetBlessingForTarget(pet).empty())
                continue;
            if (sServerFacade.IsWithinLOSInMap(bot, pet))
                return pet;
        }
    }

    return nullptr;
}

bool CastBlessingOnPartyAction::isUseful()
{
    // Two paladins pick through the same shared "party member without my aura"
    // value: neither sees the other's in-flight cast, so both can resolve the
    // same member the same tick and overwrite each other's blessing. Stand
    // down while another bot holds a live claim on this member for the
    // blessing this bot would cast (BuffClaimRegistry, 4 s TTL).
    Unit* target = GetTarget();
    if (!target)
        return false;
    std::string const blessing = GetBlessingForTarget(target);
    if (!blessing.empty() && BuffClaimRegistry::IsTargetClaimedByOther(bot, target, blessing))
        return false;
    return CastSpellAction::isUseful();
}

bool CastBlessingOnPartyAction::isPossible()
{
    Unit* target = GetTarget();
    if (target)
    {
        std::string blessing = GetBlessingForTarget(target);
        if (!blessing.empty())
        {
            SetSpellName(blessing);
            return CastSpellAction::isPossible();
        }
    }

    return false;
}

bool CastBlessingOnPartyAction::Execute(Event& event)
{
    Unit* const target = GetTarget();
    if (!CastSpellAction::Execute(event))
        return false;
    // Claim only on a cast that actually started: a whiff (range/LOS at cast
    // time) must not stand the other paladin down for the TTL.
    if (target)
        BuffClaimRegistry::Claim(bot->GetObjectGuid(), target->GetObjectGuid(), GetSpellName());
    // One line per owner cast (the blessing owners' split, AiPlayerbot.PaladinBlessingOwners).
    if (TortoiseBots::RunTuningFor(bot->GetObjectGuid().GetRawValue()).paladinBlessingOwners && target &&
        target->IsPlayer())
        sLog.outString("blessing owner: %s gives %s to %s", bot->GetName(), GetSpellName().c_str(), target->GetName());
    return true;
}

namespace
{
// The blessing owners (AiPlayerbot.PaladinBlessingOwners): the family this bot gives `member` by the group's split
// (BlessingCoveragePolicy.h AssignedBlessing), from `wanted` (the action's role list, most wanted first).
// The highest rank held of a talent whose ranks are separate spells (learning a rank removes the one below).
uint32 TalentRank(Player* p, std::initializer_list<uint32> rankSpells)
{
    uint32 rank = 0, i = 0;
    for (uint32 spell : rankSpells)
    {
        ++i;
        if (p->HasSpell(spell))
            rank = i;
    }
    return rank;
}

// `wanted` must depend only on the member (role and class), so every paladin computes the same split: the pve, pvp
// and raid lists differ by the caller's strategy, which is the same for a group of bots sharing one setup.
ai::BlessingFamily OwnedBlessingFor(PlayerbotAI* ai, Player* bot, Player* member, std::vector<std::string> const& wanted,
    BlessingStrengthCache& cache)
{
    using ai::BlessingFamily;
    static char const* const kNames[7] = { "", "blessing of might", "blessing of wisdom", "blessing of kings",
        "blessing of sanctuary", "blessing of salvation", "blessing of light" };
    Group* const group = bot->GetGroup();
    if (!group)
        return BlessingFamily::None;
    // The strength table does not depend on the member: built once per paladin and kept 10 s.
    uint32 const now = WorldTimer::getMSTime();
    if (!cache.builtMs || WorldTimer::getMSTimeDiff(cache.builtMs, now) >= 10000)
    {
        cache.strength.clear();
        cache.builtMs = now | 1;
    }
    std::vector<ai::BlessingPaladin> paladins;
    bool held[7] = {};
    for (Player* p : LiveGroupMembers(group))
    {
        if (!p || p->GetClass() != CLASS_PALADIN || !sServerFacade.IsAlive(p) || p->GetMapId() != bot->GetMapId() ||
            (p != bot && bot->GetDistance(p) > 100.0f))
            continue;
        PlayerbotAI* const pai = p == bot ? ai : PlayerbotAIStorage::Instance().GetAI(p);
        if (!pai)
            continue; // a player paladin: its blessings count as another caster's
        ai::BlessingPaladin entry;
        entry.id = p->GetObjectGuid().GetRawValue();
        entry.tank = PlayerbotAI::IsTank(p);
        auto known = cache.strength.find(entry.id);
        if (known == cache.strength.end())
        {
            // Turtle's Improved Blessings (retribution tier 1, ranks 20042, 20045-20048) raises both Might and
            // Wisdom; Turtle's talent trees have no Improved Blessing of Wisdom (20244/20245 never learned).
            uint32 const improvedBlessings = TalentRank(p, { 20042, 20045, 20046, 20047, 20048 });
            std::vector<uint16> row(7, 0);
            for (int f = 1; f <= 6; ++f)
            {
                uint32 const id = pai->GetAiObjectContext()->GetValue<uint32>("spell id", kNames[f])->Get();
                SpellEntry const* const spell = id ? sSpellMgr.GetSpellEntry(id) : nullptr;
                if (!spell)
                    continue;
                uint32 const talent = f == 1 || f == 2 ? improvedBlessings : f == 4 && entry.tank ? 4 : 0;
                row[f] = ai::BlessingStrength(spell->spellLevel, talent);
            }
            known = cache.strength.emplace(entry.id, row).first;
        }
        for (int f = 1; f <= 6; ++f)
        {
            entry.strength[f] = known->second[f];
            if (pai->HasMyAura(kNames[f], member) || pai->HasMyAura(std::string("greater ") + kNames[f], member))
            {
                entry.holds = BlessingFamily(f);
                held[f] = true;
            }
        }
        paladins.push_back(entry);
    }
    bool presentFromOthers[7] = {};
    bool sanctuaryKnown = false;
    for (int f = 1; f <= 6; ++f)
        presentFromOthers[f] = !held[f] &&
            (ai->HasAura(kNames[f], member) || ai->HasAura(std::string("greater ") + kNames[f], member));
    for (ai::BlessingPaladin const& p : paladins)
        sanctuaryKnown = sanctuaryKnown || p.strength[4] != 0;
    std::vector<BlessingFamily> priority;
    for (std::string const& name : wanted)
        for (int f = 1; f <= 6; ++f)
            if (name == kNames[f])
                priority.push_back(BlessingFamily(f));
    // Salvation stays off tank classes as before (the caller's list never offers it to a tank).
    priority = ai::BlessingPriorityWithSanctuary(priority, PlayerbotAI::IsTank(member), sanctuaryKnown);
    return ai::AssignedBlessing(bot->GetObjectGuid().GetRawValue(), priority, paladins.data(), paladins.size(),
        presentFromOthers);
}
}

std::string CastBlessingOnPartyAction::GetBlessingForTarget(Unit* target)
{
    // Core aura rule (one SPELL_BLESSING per target per caster): a paladin
    // owns exactly one blessing slot per member. Never cast a second,
    // different blessing where one of THIS bot's blessings already sits —
    // that cast evicts the bot's own live aura (the Light/Kings and
    // Might/Wisdom churn seen live 2026-10-14). Blessings from DIFFERENT
    // casters stack, so another paladin's aura is no reason to stand down:
    // pick the highest role-priority blessing this bot knows that NO caster
    // (self included) already provides on the member. The paladin that
    // uniquely knows a blessing (Kings) therefore prefers it wherever the
    // member lacks it, whatever else the member holds from others.
    if (!target)
        return std::string();

    // A player order replaces the automatic pick, and may replace this bot's
    // own live blessing with the ordered one.
    std::string const ordered = OrderedBlessingFor(ai, target);
    if (!ordered.empty())
        return OrderedBlessingCast(ai, target, ordered, greater);

    // The blessing owners: one family per paladin per member, the strongest paladin for each.
    // The run tuning: the bot's genome while its party runs one, else the config (every paladin of one run reads the same).
    if (TortoiseBots::RunTuningFor(bot->GetObjectGuid().GetRawValue()).paladinBlessingOwners && target->IsPlayer() &&
        bot->GetGroup())
    {
        std::vector<std::string> const wanted = GetPossibleBlessingsForTarget(target);
        ai::BlessingFamily const family = OwnedBlessingFor(ai, bot, static_cast<Player*>(target), wanted, strengthCache);
        if (family == ai::BlessingFamily::None)
            return std::string();
        std::string const base = ai::BlessingBaseName(family);
        if (ai->HasMyAura(base, target) || ai->HasMyAura("greater " + base, target))
            return std::string(); // already given
        if (greater && family == ai::BlessingFamily::Salvation)
        {
            uint8 const playerClass = static_cast<Player*>(target)->GetClass();
            if (playerClass == CLASS_PALADIN || playerClass == CLASS_WARRIOR || playerClass == CLASS_DRUID)
                return std::string();
        }
        std::string const spell = greater ? "greater " + base : base;
        return ai->CanCastSpell(spell, target, 0, nullptr, true) ? spell : std::string();
    }

    static char const* const kBlessings[] =
    {
        "blessing of might", "blessing of wisdom", "blessing of kings",
        "blessing of sanctuary", "blessing of salvation", "blessing of light",
    };
    for (char const* base : kBlessings)
    {
        std::string const single(base);
        if (ai->HasMyAura(single, target) || ai->HasMyAura("greater " + single, target))
            return std::string(); // own blessing stands: never overwrite it
    }

    std::string chosenBlessing = "";
    std::vector<std::string> possibleBlessings = target->IsPlayer()
        ? GetPossibleBlessingsForTarget(target)
        : std::vector<std::string>{ "blessing of might", "blessing of kings" };
    for (const std::string& blessing : possibleBlessings)
    {
        // Don't cast greater salvation on possible tank classes
        if (greater && blessing == "blessing of salvation" && target->IsPlayer())
        {
            const uint8 playerClass = ((Player*)target)->GetClass();
            if (playerClass == CLASS_PALADIN || playerClass == CLASS_WARRIOR || playerClass == CLASS_DRUID)
            {
                break;
            }
        }

        // Same family from ANY caster already covers the member: single and
        // greater share the slot per caster, and a second family copy adds
        // nothing while costing a cast.
        const std::string greaterBlessing = "greater " + blessing;
        if (ai->HasAura(blessing, target) || ai->HasAura(greaterBlessing, target))
            continue;
        if ((greater && ai->CanCastSpell(greaterBlessing, target, 0, nullptr, true)) ||
            (!greater && ai->CanCastSpell(blessing, target, 0, nullptr, true)))
        {
            chosenBlessing = greater ? greaterBlessing : blessing;
            break;
        }
    }

    return chosenBlessing;
}

std::vector<std::string> CastPveBlessingOnPartyAction::GetPossibleBlessingsForTarget(Unit* target) const
{
    std::vector<std::string> blessings;
    if (target && target->IsPlayer())
    {
        Player* player = (Player*)target;
        if (ai->IsTank(player))
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light", "blessing of wisdom" };
            }
        }
        else if (ai->IsHeal(player))
        {
            blessings = { "blessing of wisdom", "blessing of kings", "blessing of light", "blessing of sanctuary", "blessing of might" };
        }
        else if (ai->IsRanged(player))
        {
            if (player->GetClass() == CLASS_HUNTER)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of wisdom", "blessing of light", "blessing of sanctuary", "blessing of might" };
            }
        }
        else
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of might", "blessing of kings", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of might", "blessing of kings", "blessing of light", "blessing of wisdom", "blessing of sanctuary" };
            }
        }
    }
    else
    {
        // Blessings for pets
        blessings = { "blessing of might", "blessing of kings", "blessing of light", "blessing of sanctuary" };
    }

    return blessings;
}

std::vector<std::string> CastPvpBlessingOnPartyAction::GetPossibleBlessingsForTarget(Unit* target) const
{
    std::vector<std::string> blessings;
    if (target && target->IsPlayer())
    {
        Player* player = (Player*)target;
        if (ai->IsTank(player))
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light", "blessing of wisdom" };
            }
        }
        else if (ai->IsHeal(player))
        {
            blessings = { "blessing of wisdom", "blessing of kings", "blessing of light", "blessing of sanctuary", "blessing of might" };
        }
        else if (ai->IsRanged(player))
        {
            if (player->GetClass() == CLASS_HUNTER)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of wisdom", "blessing of light", "blessing of sanctuary", "blessing of might" };
            }
        }
        else
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of might", "blessing of kings", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of might", "blessing of kings", "blessing of light", "blessing of wisdom", "blessing of sanctuary" };
            }
        }
    }
    else
    {
        // Blessings for pets
        blessings = { "blessing of might", "blessing of kings", "blessing of light", "blessing of sanctuary" };
    }

    return blessings;
}

std::vector<std::string> CastRaidBlessingOnPartyAction::GetPossibleBlessingsForTarget(Unit* target) const
{
    std::vector<std::string> blessings;
    if (target && target->IsPlayer())
    {
        Player* player = (Player*)target;
        if (ai->IsTank(player))
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of might", "blessing of sanctuary", "blessing of light", "blessing of wisdom" };
            }
        }
        else if (ai->IsHeal(player))
        {
            blessings = { "blessing of wisdom", "blessing of kings", "blessing of sanctuary", "blessing of light", "blessing of might" };
        }
        else if (ai->IsRanged(player))
        {
            if (player->GetClass() == CLASS_HUNTER)
            {
                blessings = { "blessing of wisdom", "blessing of kings", "blessing of might", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of kings", "blessing of wisdom", "blessing of light", "blessing of sanctuary", "blessing of might" };
            }
        }
        else
        {
            if (player->GetClass() == CLASS_PALADIN)
            {
                blessings = { "blessing of wisdom", "blessing of might", "blessing of kings", "blessing of light", "blessing of sanctuary" };
            }
            else
            {
                blessings = { "blessing of might", "blessing of kings", "blessing of light", "blessing of wisdom", "blessing of sanctuary" };
            }
        }
    }
    else
    {
        // Blessings for pets
        blessings = { "blessing of might", "blessing of kings", "blessing of sanctuary", "blessing of light" };
    }

    return blessings;
}