#include "chat/ChatFormatUtil.h"

#include <cctype>

namespace sks::ranks {

namespace {

constexpr std::string_view kDefaultNameFormat = "{team}{prefix}<{nick}>{suffix}";

bool isMinecraftFormatCode(char c) noexcept {
    auto const lower = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower >= '0' && lower <= '9') {
        return true;
    }
    if (lower >= 'a' && lower <= 'g') {
        return true;
    }
    if (lower >= 'k' && lower <= 'o') {
        return true;
    }
    return lower == 'r';
}

} // namespace

std::string translateColorCodes(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '&' && i + 1 < input.size() && isMinecraftFormatCode(input[i + 1])) {
            out.append("\xC2\xA7");
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(input[i + 1]))));
            ++i;
            continue;
        }
        out.push_back(input[i]);
    }
    return out;
}

std::string formatChatNameSinglePass(std::string_view translatedNameFormat, ChatTokens const& tokens) {
    std::string out;
    out.reserve(
        translatedNameFormat.size() + tokens.team.size() + tokens.prefix.size() + tokens.nick.size()
        + tokens.suffix.size() + 8
    );

    size_t i = 0;
    while (i < translatedNameFormat.size()) {
        if (translatedNameFormat[i] == '{') {
            auto const remaining = translatedNameFormat.substr(i);
            if (remaining.starts_with("{name}")) {
                out.append(tokens.name);
                i += 6;
                continue;
            }
            if (remaining.starts_with("{nick}")) {
                out.append(tokens.nick);
                i += 6;
                continue;
            }
            if (remaining.starts_with("{team}")) {
                out.append(tokens.team);
                i += 6;
                continue;
            }
            if (remaining.starts_with("{prefix}")) {
                out.append(tokens.prefix);
                i += 8;
                continue;
            }
            if (remaining.starts_with("{suffix}")) {
                out.append(tokens.suffix);
                i += 8;
                continue;
            }
        }
        out.push_back(translatedNameFormat[i]);
        ++i;
    }

    return out;
}

std::string composeChatLine(
    std::string_view rawNameFormat,
    std::string_view rawPrefix,
    std::string_view rawSuffix,
    std::string_view playerName,
    std::string_view playerNick,
    std::string_view teamTag,
    std::string_view rawMessage
) {
    auto const effectiveFormat = rawNameFormat.empty() ? kDefaultNameFormat : rawNameFormat;
    auto const fmtTranslated   = translateColorCodes(effectiveFormat);
    auto const prefTranslated  = translateColorCodes(rawPrefix);
    auto const suffTranslated  = translateColorCodes(rawSuffix);

    ChatTokens const tokens{
        .name   = playerName,
        .nick   = playerNick.empty() ? playerName : playerNick,
        .team   = teamTag,
        .prefix = prefTranslated,
        .suffix = suffTranslated,
    };

    std::string line = formatChatNameSinglePass(fmtTranslated, tokens);
    // Append rawMessage verbatim: never color-translate and never pass through fmt::format.
    line.push_back(' ');
    line.append(rawMessage);
    return line;
}

} // namespace sks::ranks
