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
// Settings: AiPlayerbot.PublicWhisper (on or off) and
// AiPlayerbot.PublicWhisperCommands (which of the questions below). The list
// can only narrow the class: a word that is not one of the questions below is
// ignored, so a setting can never turn an order into something anyone may give.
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
#include <vector>

namespace ai
{
    // The questions the class may hold. Add one here only if it tells and never does.
    inline bool IsKnownPublicWhisperQuestion(std::string const& word)
    {
        return word == "who" || word == "where" || word == "stats" || word == "help";
    }

    // AiPlayerbot.PublicWhisperCommands ("who,where,stats,help") as the list the check below
    // reads: lowercased, blanks dropped, known questions only, each once.
    inline std::vector<std::string> ParsePublicWhisperList(std::string const& listed)
    {
        std::vector<std::string> words;
        std::string word;
        auto const flush = [&]()
        {
            if (IsKnownPublicWhisperQuestion(word))
            {
                bool seen = false;
                for (std::string const& have : words)
                    seen = seen || have == word;
                if (!seen)
                    words.push_back(word);
            }
            word.clear();
        };
        for (char const c : listed)
        {
            if (c == ',' || c == ';')
                flush();
            else if (c != ' ' && c != '\t' && c != '"')
                word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        flush();
        return words;
    }

    // What `help` answers a player outside the group: the questions that are on, and nothing
    // about the orders and strategies the full help lists, which that player cannot use.
    inline std::string PublicWhisperHelp(std::vector<std::string> const& words)
    {
        std::string text = "Anyone may ask me: ";
        for (size_t i = 0; i < words.size(); ++i)
            text += (i ? ", " : "") + words[i];
        return text + ". I take orders only from my group.";
    }

    // The line a player outside the group gets for anything that is not one of the questions.
    inline std::string PublicWhisperRefusal(std::vector<std::string> const& words)
    {
        std::string text = "I only take orders from my group. Anyone may ask me: ";
        for (size_t i = 0; i < words.size(); ++i)
            text += (i ? ", " : "") + words[i];
        return text + ".";
    }

    // `text`: the whisper as typed, colour codes already stripped. `words`: the questions that are
    // switched on (ParsePublicWhisperList). The first word decides, as in
    // PlayerbotAI::AuthTierForCommand; what follows it is the question's own parameter
    // (`who tailoring`, `help travel`).
    inline bool IsPublicWhisperQuestion(std::string const& text, std::vector<std::string> const& words)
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
        for (std::string const& allowed : words)
            if (word == allowed)
                return true;
        return false;
    }
}
