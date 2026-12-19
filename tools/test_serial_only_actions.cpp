// W-b: the serial-only table and its deferral count (ai/playerbot/strategy/SerialOnlyActions.h). Standalone:
// cl /std:c++17 /EHsc /I. tools\test_serial_only_actions.cpp
#include "ai/playerbot/strategy/SerialOnlyActions.h"
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

static int g_fail = 0;
#define CHECKC(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main()
{
    namespace SO = ai::SerialOnly;
    CHECKC(SO::Find("accept invitation") != nullptr);
    CHECKC(SO::Find("tame") != nullptr);
    CHECKC(SO::Find("attack") == nullptr);
    // T5-W W2: the death actions, serial-only in world turns only
    CHECKC(SO::FindWorldTurn("release") != nullptr && SO::FindWorldTurn("find corpse") != nullptr);
    CHECKC(SO::FindWorldTurn("spirit healer") != nullptr && SO::FindWorldTurn("auto release") != nullptr);
    CHECKC(SO::Find("release") == nullptr && SO::FindWorldTurn("attack") == nullptr);
    CHECKC(SO::FindWorldTurn("bg status") != nullptr && SO::FindWorldTurn("bg leave") != nullptr); // W2b
    CHECKC(SO::FindWorldTurn("bg free") != nullptr && SO::Find("bg status") == nullptr);
    CHECKC(SO::FindWorldTurn("bg status check") != nullptr);
    CHECKC(SO::Find("Accept invitation") == nullptr); // exact names
    CHECKC(SO::Find("leave") == SO::Find(std::string("leave"))); // the table's own pointer
    CHECKC(SO::TakeWindow().first == 0 && SO::TakeWindow().second.empty());

    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([] { for (int i = 0; i < 1000; ++i) SO::NoteDeferred(SO::Find(i % 4 ? "invite" : "auto learn spell")); });
    for (auto& t : threads)
        t.join();
    auto const window = SO::TakeWindow();
    std::printf("%s\n", window.second.c_str());
    CHECKC(window.first == 4000);
    CHECKC(window.second == "BOTPERF serialDeferred total=4000 invite=3000 auto_learn_spell=1000");
    CHECKC(SO::TakeWindow().first == 0); // reset

    std::printf("test_serial_only_actions: %s\n", g_fail ? "FAILED" : "passed");
    return g_fail ? 1 : 0;
}
