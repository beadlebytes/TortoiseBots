// The packet hook's chat gate (runtime/BotChatGate.h): which chat types reach
// a bot's AI and which ones carry orders. Raid chat and raid leader chat are
// orders like party chat and whispers, so a raid-wide order is not silently
// dropped before the AI sees it.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_bot_chat_gate.cpp -o /tmp/test_bot_chat_gate
//   /tmp/test_bot_chat_gate

#include "../runtime/BotChatGate.h"

#include <cstdio>
#include <cstdlib>

using namespace TortoiseBots;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

// The core's ChatMsg values the gate names; a change there must be caught
// here as well as by the static_asserts in host/BotPacketAdapter.cpp.
static void TestWireValues()
{
    CHECK(kChatSay == 0x00);
    CHECK(kChatParty == 0x01);
    CHECK(kChatRaid == 0x02);
    CHECK(kChatGuild == 0x03);
    CHECK(kChatYell == 0x05);
    CHECK(kChatWhisper == 0x06);
    CHECK(kChatChannel == 0x0E);
    CHECK(kChatRaidLeader == 0x57);
}

static void TestHandledTypes()
{
    uint8_t const handled[] = {kChatSay, kChatParty, kChatRaid, kChatGuild, kChatYell,
        kChatWhisper, kChatChannel, kChatRaidLeader};
    for (uint8_t type : handled)
        CHECK(IsBotHandledChatType(type));

    uint8_t const ignored[] = {0x04, 0x07, 0x08, 0x0A, 0x58, 0xFF};
    for (uint8_t type : ignored)
        CHECK(!IsBotHandledChatType(type));
}

static void TestOrderTypes()
{
    uint8_t const orders[] = {kChatParty, kChatRaid, kChatRaidLeader, kChatWhisper};
    for (uint8_t type : orders)
        CHECK(IsOrderChatType(type));

    uint8_t const others[] = {kChatSay, kChatYell, kChatGuild, kChatChannel, 0x58, 0xFF};
    for (uint8_t type : others)
        CHECK(!IsOrderChatType(type));
}

static void TestCopyGate()
{
    BotChatGate open;
    CHECK(BotWantsChat(open, kChatSay));
    CHECK(BotWantsChat(open, kChatRaid));

    BotChatGate ordersOnly;
    ordersOnly.onlyOrders = true;
    CHECK(BotWantsChat(ordersOnly, kChatParty));
    CHECK(BotWantsChat(ordersOnly, kChatRaid));
    CHECK(BotWantsChat(ordersOnly, kChatRaidLeader));
    CHECK(BotWantsChat(ordersOnly, kChatWhisper));
    CHECK(!BotWantsChat(ordersOnly, kChatSay));
    CHECK(!BotWantsChat(ordersOnly, kChatYell));
    CHECK(!BotWantsChat(ordersOnly, kChatGuild));
    CHECK(!BotWantsChat(ordersOnly, kChatChannel));

    BotChatGate silent;
    silent.ignoreAllChat = true;
    CHECK(!BotWantsChat(silent, kChatWhisper));
    CHECK(!BotWantsChat(silent, kChatRaid));
    // Ours: an inactive bot still reads whispers while AiPlayerbot.PublicWhisper is on, nothing else.
    CHECK(BotWantsChat(silent, kChatWhisper, true) && !BotWantsChat(silent, kChatRaid, true));

    BotChatGate silentAndOrders;
    silentAndOrders.ignoreAllChat = true;
    silentAndOrders.onlyOrders = true;
    CHECK(!BotWantsChat(silentAndOrders, kChatParty));
}

int main()
{
    TestWireValues();
    TestHandledTypes();
    TestOrderTypes();
    TestCopyGate();
    std::printf("OK: %d checks\n", checks);
    return 0;
}
