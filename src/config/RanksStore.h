#pragma once

#include "model/RankModels.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

namespace sks::ranks {

struct RanksParseResult {
    bool                                     ok = false;
    std::unordered_map<std::string, RankDef> ranks;
    std::string                              error;
};

[[nodiscard]] std::unordered_map<std::string, RankDef> createDefaultRanks();

[[nodiscard]] RanksParseResult parseRanksJson(std::string_view jsonText);

[[nodiscard]] std::string serializeRanksJson(std::unordered_map<std::string, RankDef> const& ranks);

[[nodiscard]] bool saveRanksFileAtomic(
    std::filesystem::path const&                    path,
    std::unordered_map<std::string, RankDef> const& ranks,
    std::string&                                    outError
);

[[nodiscard]] RanksParseResult loadOrCreateRanksFile(std::filesystem::path const& path);

} // namespace sks::ranks
