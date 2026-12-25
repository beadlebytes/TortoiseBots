"""W-b rule E: an action that calls a global core registry is in the serial-only table (no build).

ai/playerbot/strategy/SerialOnlyActions.h lists the actions a parallel phase defers to a serial turn
(AiPlayerbot.SerialOnlyActions). This scan keeps it true: every Action subclass under ai/playerbot/strategy whose code
(its class body, its Class:: methods, or a base class's) calls a listed core handler must have its name (the string
its constructor passes to the base) in the table. A new action that invites, mails, posts an auction, rewards a quest,
binds a home or tames fails here until it is listed.

Reach: the class's own code and one hop into free helpers (a free function in ai/, runtime/, behavior/, host/ or
commands/ whose body calls a listed handler, e.g. MailServiceStackBack). Not seen, so listed by hand in the table: two
hops or more, and a handler reached through another object (MailAction's processors).
Not actions, so out of the table: triggers, values and other strategy classes that reach the same handlers. They are
pinned in NON_ACTION_SITES for T5.3 (T5_GUARD sites), with the AI's channel speech (PlayerbotAIChat) and the free
helpers called from outside actions (PlayerbotFactory's ReleaseReplacedItem). A new one fails here until it is listed.
Run: python -I tools/test_serial_only_actions.py
"""
import collections
import functools
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
STRATEGY = ROOT / "ai" / "playerbot" / "strategy"
TABLE = STRATEGY / "SerialOnlyActions.h"

# The listed core handlers, by the registry they reach (planner W-b: group, mail, guild, channel, AH, quest reward with
# mail, homebind, pet create).
CORE = {
    "group": r"HandleGroup\w*Opcode|->AddMember\(|->RemoveMember\(|->Disband\(|RemoveFromGroup\(|UninviteFromGroup\("
             r"|ConvertToRaid\(|ChangeLeader\(|CMSG_GROUP_\w+",
    "mail": r"MailDraft|SendMailTo\(|HandleMail\w*\(|HandleSendMail",
    "guild": r"HandleGuild\w*Opcode|HandlePetition\w*|HandleOfferPetition|HandleTurnInPetition|sGuildMgr\.AddGuild"
             r"|CMSG_PETITION\w*|CMSG_OFFER_PETITION|CMSG_TURN_IN_PETITION",
    "channel": r"\bchannelMgr\(|\bChannelMgr\b|HandleJoinChannel|HandleLeaveChannel",
    "ah": r"HandleAuction\w*\(|CMSG_AUCTION_\w+|AddAuction\(",
    "quest reward": r"(?<![\w])RewardQuest\(",
    "homebind": r"SetHomebind\(|HandleBinderActivateOpcode|CMSG_BINDER_ACTIVATE|SendBindPoint\(",
    "pet create": r"CreateTamedPet\w*|SummonPet\(|CreatePet\(|\btameSpell\b",
}
CORE_RE = re.compile("|".join("(?:%s)" % p for p in CORE.values()))
NAMESPACES = {"ai", "TortoiseBots", "botdiag", "turnprof", "slowturn"}
HELPER_DIRS = ("ai", "runtime", "behavior", "host", "commands")
FREE_RE = re.compile(r"^(?:static\s+|inline\s+)*[\w:<>\*&]+[ \t\*&]+(?:(?:ai|TortoiseBots)::)*(\w+)[ \t]*\([^;{)]*\)[ \t]*(?:const)?\s*\{", re.M)
CLASS_RE = re.compile(r"\bclass\s+(\w+)\s*(?:final\s*)?:\s*public\s+([\w:]+)")
METHOD_RE = re.compile(r"^[\w:<>\*& \t]*?\b(\w+)::~?\w+[ \t]*\([^;{]*\)[^;{]*\{", re.M)
# The name a constructor passes to its base: Cls(PlayerbotAI* ai ...) : Base(ai, "name"), or a "name" default argument.
CTOR_NAME_RE = re.compile(r"\b(\w+)\s*\(\s*PlayerbotAI\s*\*\s*\w+[^)]*\)\s*:\s*[\w:]+\s*\(\s*\w+\s*,\s*\"([^\"]+)\"")
CTOR_DEFAULT_RE = re.compile(r"\b(\w+)\s*\(\s*PlayerbotAI\s*\*\s*\w+\s*,[^)]*?std::string\s+name\s*=\s*\"([^\"]+)\"")


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def block(text, start):
    brace = text.find("{", start)
    if brace < 0:
        return ""
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    return text[brace:]


def categories(body):
    return {cat for cat, pat in CORE.items() if re.search(pat, body)} if CORE_RE.search(body) else set()


@functools.lru_cache(maxsize=None)
def helpers():
    """{free function name: its categories} for the module's free functions that call a listed handler."""
    found = collections.defaultdict(set)
    for top in HELPER_DIRS:
        for path in sorted((ROOT / top).rglob("*")):
            if path.suffix not in (".h", ".cpp"):
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            if not CORE_RE.search(text):
                continue
            text = strip_comments(text)
            for m in FREE_RE.finditer(text):
                cats = categories(block(text, m.end() - 1))
                if cats:
                    found[m.group(1)] |= cats
    return dict(found)


@functools.lru_cache(maxsize=None)
def factory_mailers():
    """PlayerbotFactory methods that reach ReleaseReplacedItem (it mails a replaced item), directly or through
    another PlayerbotFactory method: a call to one is a call to the mail helper."""
    text = strip_comments((ROOT / "ai" / "playerbot" / "PlayerbotFactory.cpp").read_text(encoding="utf-8",
                                                                                     errors="replace"))
    bodies = collections.defaultdict(str)
    for m in re.finditer(r"^[\w:<>\*& \t]*?\bPlayerbotFactory::(\w+)[ \t]*\([^;{]*\)[^;{]*\{", text, re.M):
        bodies[m.group(1)] += block(text, m.end() - 1)
    reached = {name for name, body in bodies.items() if re.search(r"\bReleaseReplacedItem\s*\(", body)}
    grew = True
    while grew:
        call_re = re.compile(r"\b(%s)\s*\(" % "|".join(sorted(reached)))
        new = {name for name, body in bodies.items() if name not in reached and call_re.search(body)}
        reached |= new
        grew = bool(new)
    return frozenset(reached)


@functools.lru_cache(maxsize=None)
def scan_all(root=STRATEGY):
    """{class: (names, categories incl. its bases' and one hop into helpers, is an Action)} for the strategy classes
    that reach a core handler."""
    code = collections.defaultdict(str)
    bases = {}
    names = collections.defaultdict(set)
    for path in sorted(root.rglob("*")):
        if path.suffix not in (".h", ".cpp"):
            continue
        text = strip_comments(path.read_text(encoding="utf-8", errors="replace"))
        for m in CLASS_RE.finditer(text):
            bases[m.group(1)] = m.group(2).split("::")[-1]
            code[m.group(1)] += block(text, m.end())
        for m in METHOD_RE.finditer(text):
            code[m.group(1)] += block(text, m.end() - 1)
        for m in CTOR_NAME_RE.finditer(text):
            names[m.group(1)].add(m.group(2))
        for m in CTOR_DEFAULT_RE.finditer(text):
            names[m.group(1)].add(m.group(2))

    def chain(cls):
        seen = []
        while cls and cls not in seen:
            seen.append(cls)
            cls = bases.get(cls)
        return seen

    memo = {}
    helper_map = dict(helpers())
    for name in factory_mailers():
        helper_map.setdefault(name, set()).add("mail")
    helper_re = re.compile(r"\b(%s)\s*\(" % "|".join(sorted(helper_map)))

    def own_cats(cls):
        if cls not in memo:
            body = code.get(cls, "")
            cats = categories(body)
            for name in set(helper_re.findall(body)):
                cats |= {c + " via " + name for c in helper_map[name]}
            memo[cls] = cats
        return memo[cls]

    found = {}
    for cls in code:
        if cls in NAMESPACES:
            continue  # ns::Function definitions: free helpers, seen by helpers()
        lineage = chain(cls)
        cats = set().union(*(own_cats(c) for c in lineage))
        if cats and (cls in bases or "Action" in lineage):  # a class defined here (not a Service:: call)
            found[cls] = (names.get(cls, set()), cats, "Action" in lineage)
    return found


def scan(root=STRATEGY):
    """{class: (names, categories)} for the Action subclasses that reach a core handler."""
    return {cls: (n, cats) for cls, (n, cats, is_action) in scan_all(root).items() if is_action}


def table():
    text = strip_comments(TABLE.read_text(encoding="utf-8"))
    body = block(text, text.index("static char const* const names[]"))
    return re.findall(r"\"([^\"]+)\"", body)


# For T5.3 (T5_GUARD sites): what reaches the same handlers outside the table's actions. Strategy classes that are not
# actions, and the module's free helpers (with their callers outside actions: PlayerbotFactory's gear swap mails the
# replaced item; PlayerbotAIChat speaks in channels; commands/ run from queued chat commands, which force a serial
# turn (b16c0113f); runtime/ services run on the world thread). A new one fails until it is listed here.
NON_ACTION_CLASSES = {
    "TellMailProcessor", "TakeMailProcessor", "DeleteMailProcessor", "ReadMailProcessor",  # "mail"
}
HELPER_SITES = {
    "BindSystemParty", "DropCommanderFromParty", "HandleCommanderBind", "JoinBoundRaid", "JoinLeadGroup",
    "ReleaseBinding", "HandleInvite", "HandleUninvite", "MakeRemove",                       # commands/
    "DeleteEmptyRelistMail", "TakeRelistValue", "TakeOrderMail", "MailServiceStackBack", "RelistSurplus",  # actions
    "MailGiverSurplus", "MailStacks", "RefundBidder", "SendBidderRefund", "TeleportMisplacedBot",          # runtime/
    "GeneralOf",  # runtime/OpenGroupService: world thread only (OpenGroupService::Update)
    "ReleaseReplacedItem",  # PlayerbotFactory (factory_mailers): in a turn only from the table's actions and the ammo
                            # upkeep in PlayerbotAI::UpdateAI (DeferInPhase, pinned below); else world-thread runtime/
                            # (login, BotGearService, BotOrderService, HireProvisionService) and commands/
    "SayToNamedChannel",                                                                     # PlayerbotAIChat
}


class SerialOnlyActionsTest(unittest.TestCase):
    def test_non_action_sites_are_listed_for_t5_3(self):
        found = {cls for cls, (n, cats, is_action) in scan_all().items() if not is_action}
        self.assertEqual(sorted(NON_ACTION_CLASSES), sorted(found), "strategy classes (not actions) that reach a "
                         "listed handler changed: update NON_ACTION_CLASSES (T5.3's T5_GUARD list)")
        self.assertEqual(sorted(HELPER_SITES), sorted(helpers()), "free helpers that reach a listed handler changed: "
                         "update HELPER_SITES (T5.3's T5_GUARD list) and check their action callers are in the table")

    def test_turn_ammo_upkeep_defers_in_a_phase(self):
        # PlayerbotAI::UpdateAI runs in the turn; its InitAmmo calls can mail a replaced item (factory_mailers).
        text = strip_comments((ROOT / "ai" / "playerbot" / "PlayerbotAI.cpp").read_text(encoding="utf-8"))
        self.assertIn("InitAmmo", factory_mailers())
        calls = [m.start() for m in re.finditer(r"\.InitAmmo\(\)", text)]
        self.assertEqual(2, len(calls))
        for at in calls:
            self.assertIn("ai::SerialOnly::DeferInPhase(", text[max(0, at - 400):at],
                          "an InitAmmo call in the turn without the W-b deferral")
        for name in sorted(factory_mailers()):
            if name != "InitAmmo":
                self.assertNotRegex(text, r"\.%s\(" % name, "PlayerbotAI calls a mailing factory method: defer it")

    def test_one_hop_reach(self):
        found = scan()
        self.assertIn("mail via MailServiceStackBack", found["GuildDisenchantServiceAction"][1])
        self.assertIn("mail via ReleaseReplacedItem", found["UpdateGearAction"][1])

    def test_every_core_calling_action_is_serial_only(self):
        listed = set(table())
        missing = sorted("%s (%s): %s" % (cls, ", ".join(sorted(cats)), ", ".join(sorted(n)) or "no name found")
                         for cls, (n, cats) in scan().items() if not n or not n <= listed)
        self.assertEqual([], missing, "actions that call a global core registry but are not in SerialOnlyActions.h "
                         "(W-b: add the name, or move the core call out of the action):\n" + "\n".join(missing))

    def test_the_scan_finds_the_known_actions(self):
        found = scan()
        for cls in ("InviteToGroupAction", "AcceptInvitationAction", "LeaveGroupAction", "SendMailAction",
                    "GuildInviteAction", "AhAction", "AhBidAction", "RewardAction", "SetHomeAction", "TameAction"):
            self.assertIn(cls, found, cls + " no longer seen calling a core handler: re-pin the patterns")

    def test_table_has_no_duplicates(self):
        names = table()
        self.assertEqual(len(names), len(set(names)))
        self.assertIn("mail", names)  # MailAction: through its processors, out of the scan's sight

    def test_patterns(self):
        self.assertTrue(CORE_RE.search("bot->GetSession()->HandleGroupAcceptOpcode(p);"))
        self.assertTrue(CORE_RE.search("bot->RewardQuest(quest, 0, giver, false);"))
        self.assertFalse(CORE_RE.search("bot->CanRewardQuest(quest, false);"))
        self.assertTrue(CORE_RE.search("draft.SendMailTo(MailReceiver(receiver), MailSender(bot));"))
        self.assertTrue(CORE_RE.search("bot->GetSession()->HandleAuctionSellItem(packet);"))


if __name__ == "__main__":
    unittest.main()
