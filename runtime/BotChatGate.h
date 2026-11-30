#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace TortoiseBots {

// Every chat line a bot hears is copied on the sender's thread and parsed by
// PlayerbotAI::HandleBotOutgoingPacket on the world thread, so a large pool in
// a busy channel would cost the world tick O(bots x lines). The packet hook
// cannot ask the AI whether it cares (no AI pointer off the world thread), so
// each AI publishes what it reads and the hook skips the copy of the rest:
//
//  - ignoreAllChat: AllowActivity() is false, the handler drops everything but
//    a whisper (only with activity throttling, an opt-in; never by default).
//    Whispers still go through while AiPlayerbot.PublicWhisper is on: any
//    player may ask a bot who, where, stats or help
//    (ai/playerbot/PublicWhisperPolicy.h).
//  - onlyOrders: the bot reads party chat, raid chat and whispers only, where
//    its orders come from; every other line is wanted only while it records
//    chat.
//
// The AI republishes on change from its world-thread update, so the gate is at
// most one AI update old; a bot without a published gate gets every line.
struct BotChatGate
{
    bool ignoreAllChat = false;
    bool onlyOrders = false;
};

// Wire values of the chat types a bot parses (the core's ChatMsg;
// host/BotPacketAdapter.cpp checks them against the core enum at compile
// time). The raid leader line is a high value, not adjacent to raid.
enum : uint8_t
{
    kChatSay = 0x00,
    kChatParty = 0x01,
    kChatRaid = 0x02,
    kChatGuild = 0x03,
    kChatYell = 0x05,
    kChatWhisper = 0x06,
    kChatChannel = 0x0E,
    kChatRaidLeader = 0x57,
};

// The chat types PlayerbotAI::HandleBotOutgoingPacket parses; anything else is
// dropped before the copy, so it never costs the world tick a per-bot run.
inline bool IsBotHandledChatType(uint8_t type)
{
    switch (type)
    {
        case kChatChannel:
        case kChatSay:
        case kChatParty:
        case kChatRaid:
        case kChatYell:
        case kChatWhisper:
        case kChatGuild:
        case kChatRaidLeader:
            return true;
        default:
            return false;
    }
}

// The open group channels a real player's orders arrive on, next to whispers:
// party chat, raid chat and the raid leader's raid line.
inline bool IsOrderChatType(uint8_t type)
{
    return type == kChatParty || type == kChatRaid || type == kChatRaidLeader ||
        type == kChatWhisper;
}

// The packet hook's copy gate: a bot that reads only its orders wants the
// order channels above and no other chat. A bot that is not active still gets
// its whispers while AiPlayerbot.PublicWhisper is on (the caller passes the
// setting: one may be a question any player may ask, and the AI is the one
// that can tell).
inline bool BotWantsChat(BotChatGate const& gate, uint8_t type, bool publicWhisper = false)
{
    if (gate.ignoreAllChat)
        return publicWhisper && type == kChatWhisper;
    return !gate.onlyOrders || IsOrderChatType(type);
}

// The fields of an SMSG_MESSAGECHAT CHAT_MSG_WHISPER body the inbox needs,
// read the way ChatHandler::BuildChatPacket writes them (type, language,
// sender guid, text length, text, chat tag). The text is what the sender
// typed: BuildChatPacket wraps the text of a sender whose chat tag is
// CHAT_TAG_GM in "|c1049e6ff" ... "|r" (not for LANG_ADDON), and the parse
// takes that wrap off again.
constexpr uint8_t kChatTagGm = 3;                    // the core's CHAT_TAG_GM
constexpr uint32_t kChatLanguageAddon = 0xFFFFFFFF;  // the core's LANG_ADDON

struct WhisperChatLine
{
    uint32_t language = 0;
    uint64_t sender = 0;
    char const* text = nullptr;
    size_t textLength = 0;
};

// `data` / `size`: the whole SMSG_MESSAGECHAT body of a whisper (type,
// language, sender guid, text length, text, chat tag), as
// ChatHandler::BuildChatPacket writes it. False when the body is too short
// to hold them.
inline bool ParseWhisperChatLine(uint8_t const* data, size_t size, WhisperChatLine& line)
{
    if (!data || size < 1 + 4 + 8 + 4)
        return false;
    uint32_t language = 0;
    for (int i = 3; i >= 0; --i) // little-endian, as ByteBuffer writes it
        language = (language << 8) | data[1 + static_cast<size_t>(i)];
    line.language = language;
    uint64_t sender = 0;
    for (int i = 7; i >= 0; --i) // little-endian, as ByteBuffer writes it
        sender = (sender << 8) | data[5 + static_cast<size_t>(i)];
    line.sender = sender;
    size_t const pos = 1 + 4 + 8 + 4; // type, language, sender, text length
    line.text = reinterpret_cast<char const*>(data + pos);
    void const* textEnd = std::memchr(data + pos, 0, size - pos);
    line.textLength = textEnd ? static_cast<size_t>(static_cast<uint8_t const*>(textEnd) - (data + pos)) : size - pos;
    size_t const tagPos = pos + line.textLength + 1;
    if (textEnd && tagPos < size && data[tagPos] == kChatTagGm && language != kChatLanguageAddon)
    {
        static char const kGmOpen[] = "|c1049e6ff";
        static char const kGmClose[] = "|r";
        size_t const openLength = sizeof(kGmOpen) - 1, closeLength = sizeof(kGmClose) - 1;
        if (line.textLength >= openLength + closeLength && std::memcmp(line.text, kGmOpen, openLength) == 0 &&
            std::memcmp(line.text + line.textLength - closeLength, kGmClose, closeLength) == 0)
        {
            line.text += openLength;
            line.textLength -= openLength + closeLength;
        }
    }
    return true;
}

} // namespace TortoiseBots
