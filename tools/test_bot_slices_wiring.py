"""AiPlayerbot.SettledBotSlices and RandomBotSlices: what must not wait for a bot's slice, and the keys are live and documented."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def body(code, start):
    begin = code.index(start)
    return code[begin:code.index("\n}\n", begin)]


SERVICE = read("runtime/RandomBotService.cpp")


class BotSlicesWiringTest(unittest.TestCase):
    def in_order(self, code, parts):
        at = 0
        for part in parts:
            at = code.index(part, at) + len(part)

    def test_only_settled_bots_wait_for_their_slice(self):
        loop = body(read("runtime/BotManager.cpp"), "void BotManager::OnWorldUpdate(")
        self.in_order(loop, ["++pendingAdd;", "bool const settled = rec.lifecycle == BotLifecycle::InWorld && rec.enteredWorld && rec.syncedInWorld &&",
                             "IsAttachedInWorld();", "if (settled && !slice.Has(it->first))", "continue;",
                             "sObjectAccessor.FindPlayer(rec.characterGuid)"])

    def test_both_logout_hooks_clear_the_mark(self):
        manager = read("runtime/BotManager.cpp")
        for hook in ("void BotManager::OnPlayerBeforeLogout(", "void BotManager::OnPlayerLogout("):
            self.assertIn("aiAdapter->Shutdown();", body(manager, hook))
        adapter = read("runtime/PlayerbotAIAdapter.cpp")
        self.assertIn("initialized_ = false;", body(adapter, "void PlayerbotAIAdapter::Shutdown("))
        self.assertIn("return initialized_ && bot_ && bot_->IsInWorld();", body(adapter, "bool PlayerbotAIAdapter::IsAttachedInWorld("))

    def test_quick_logouts_are_noted_before_the_pool_logs_bots_in(self):
        update = body(SERVICE, "void RandomBotService::Update(")
        self.in_order(update, ["ResolvePinnedBots();", "serve(m_sliceTurn.Next(slices));", "NotePresence(i);", "MaintainOnlinePool();"])
        self.assertEqual(update.count("MaintainOnlinePool();"), 1)

    def test_a_new_list_of_characters_starts_without_old_marks(self):
        load = body(SERVICE, "void RandomBotService::LoadCandidates(")
        for name in ("m_ageMs", "m_strategyAgeMs", "m_randomizeAgeMs", "m_servedMs", "m_wasBot", "m_ladderRetryMs"):
            self.assertIn(name + ".clear();", load)

    def test_a_bot_let_go_on_purpose_is_no_quick_logout(self):
        expired = body(SERVICE, "void RandomBotService::RemoveExpiredBots(")
        removals = expired.split("BotManager::Instance().RemoveBot(")[1:]
        self.assertEqual(len(removals), 2)
        for after in removals:
            self.assertIn("m_ageMs[i] = letGoAgeMs;", after)
        self.assertIn("m_wasBot[i] && m_ageMs[i] < 60000", body(SERVICE, "bool RandomBotService::NotePresence("))

    def test_each_visit_counts_the_bots_own_time(self):
        serve = body(SERVICE, "void RandomBotService::ServeBots(")
        self.in_order(serve, ["slice.Has(", "elapsed = GapMs(i);", "m_servedMs[i] = m_serviceClockMs;", "FindBot("])
        self.in_order(body(SERVICE, "void RandomBotService::RemoveExpiredBots("), ["slice.Has(", "diff = GapMs(i);", "NotePresence(i)"])

    def test_live_keys_and_documented(self):
        host = body(read("host/BotHostAdapter.cpp"), "static void ReloadTurnCapKeys()")
        for key in ("SettledBotSlices", "RandomBotSlices"):
            self.assertIn('ReadLiveConfUint("%s", "AiPlayerbot.%s")' % (key, key), host)
            for conf in ("conf/tortoise_bots.conf.dist", "ai/playerbot/aiplayerbot.conf.dist.in"):
                self.assertIn("# AiPlayerbot.%s = 0" % key, read(conf))
            for doc in ("docs/server/settings/performance.md", "CHANGELOG.md"):
                self.assertIn("AiPlayerbot." + key, read(doc))


if __name__ == "__main__":
    unittest.main()
