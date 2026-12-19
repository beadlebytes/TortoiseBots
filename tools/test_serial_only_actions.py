"""W-b rule E: an action that calls a global core registry is in the serial-only table (no build).

ai/playerbot/strategy/SerialOnlyActions.h lists the actions a parallel phase defers to a serial turn
(AiPlayerbot.SerialOnlyActions). This scan keeps it true: every Action subclass under ai/playerbot/strategy whose code
(its class body, its Class:: methods, or a base class's) calls a listed core handler must have its name (the string
its constructor passes to the base) in the table. A new action that invites, mails, posts an auction, rewards a quest,
binds a home or tames fails here until it is listed.

Not seen by the scan, so listed by hand in the table: an action reaching a handler through another object (MailAction's
processors). Not actions, so out of the table: the AI's own channel speech (PlayerbotAIChat) and values
(ItemUsageValue's AH reads): those are T5_GUARD sites (T5.3).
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


@functools.lru_cache(maxsize=None)
def scan(root=STRATEGY):
    """{class: (names, core-call categories incl. its bases')} for the Action subclasses that reach a core handler."""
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

    def own_cats(cls):
        if cls not in memo:
            body = code.get(cls, "")
            memo[cls] = {cat for cat, pat in CORE.items() if re.search(pat, body)} if CORE_RE.search(body) else set()
        return memo[cls]

    found = {}
    for cls in code:
        lineage = chain(cls)
        if "Action" not in lineage:
            continue
        cats = set().union(*(own_cats(c) for c in lineage))
        if cats:
            found[cls] = (names.get(cls, set()), cats)
    return found


def table():
    text = strip_comments(TABLE.read_text(encoding="utf-8"))
    body = block(text, text.index("static char const* const names[]"))
    return re.findall(r"\"([^\"]+)\"", body)


class SerialOnlyActionsTest(unittest.TestCase):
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
