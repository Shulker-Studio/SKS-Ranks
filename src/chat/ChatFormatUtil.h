#pragma once

#include <string>
#include <string_view>

namespace sks::ranks {

struct ChatTokens {
    std::string_view name;
    std::string_view nick;
    std::string_view team;
    std::string_view prefix;
    std::string_view suffix;
};

[[nodiscard]] std::string translateColorCodes(std::string_view input);

[[nodiscard]] std::string formatChatNameSinglePass(
    std::string_view  translatedNameFormat,
    ChatTokens const& tokens
);

[[nodiscard]] std::string composeChatLine(
    std::string_view rawNameFormat,
    std::string_view rawPrefix,
    std::string_view rawSuffix,
    std::string_view playerName,
    std::string_view playerNick,
    std::string_view teamTag,
    std::string_view rawMessage
);

} // namespace sks::ranks
