#pragma once

#include <string>
#include <string_view>

namespace sks::ranks {

inline constexpr std::string_view kDefaultNameFormat =
    "%sks_team_tag%%sks_rank_prefix%<%sks_nick|player_name%>%sks_rank_suffix%";

[[nodiscard]] std::string translateColorCodes(std::string_view input);

} // namespace sks::ranks
