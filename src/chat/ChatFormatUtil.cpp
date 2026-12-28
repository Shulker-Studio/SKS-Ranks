#include "chat/ChatFormatUtil.h"

#include <cctype>

namespace sks::ranks {

namespace {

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

} // namespace sks::ranks
