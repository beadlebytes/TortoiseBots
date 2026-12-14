#pragma once

// Questions any player may whisper to a bot, in its group or not.
//
// A bot reads whispers as orders only from its master or a member of its group
// (PlayerbotAI::HandleBotOutgoingPacket, SMSG_MESSAGECHAT); everyone else was
// dropped without an answer. Jeff's decision of 2026-12-14: there is a class of
// commands a bot answers whoever asks. This is that class. It holds questions
// only: each one makes the bot tell something and changes nothing about what
// the bot does, owns or is.
//
//   who    class, spec, level, gear score, where it is, who it plays with
//   where  where it is travelling to
//   stats  gold, bag space, repair cost, experience
//   help   the bot's help text
//
// Anything else from outside the group is still not an order. Pure decision
// logic: no game types, so it can be unit-tested on its own.
//
// The whole whisper must be plain words. PlayerbotAI::HandleCommand splits a
// text at the command separator and runs every part, reads "#w "-style
// prefixes and "@" filters, and runs the action named in a |Hcommand: link
// anywhere in the text; a whisper that starts with a public question could
// carry an order behind it that way. Letters, digits, blanks, and - _ ' only.

#include <cctype>
#include <string>

namespace ai
{
    // `text`: the whisper as typed, colour codes already stripped. The first
    // word decides, as in PlayerbotAI::AuthTierForCommand; what follows it is
    // the question's own parameter (`who tailoring`, `help travel`).
    inline bool IsPublicWhisperQuestion(std::string const& text)
    {
        if (text.size() > 64)
            return false;
        for (char const c : text)
        {
            unsigned char const u = static_cast<unsigned char>(c);
            if (!std::isalnum(u) && c != ' ' && c != '-' && c != '_' && c != '\'')
                return false;
        }
        size_t const begin = text.find_first_not_of(' ');
        if (begin == std::string::npos)
            return false;
        size_t const end = text.find(' ', begin);
        std::string word = text.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
        for (char& c : word)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return word == "who" || word == "where" || word == "stats" || word == "help";
    }
}
