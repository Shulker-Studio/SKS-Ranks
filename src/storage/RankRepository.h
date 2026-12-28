#pragma once

#include "model/RankModels.h"

#include "ll/api/Expected.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace sks::ranks {

class RankRepository {
public:
    RankRepository()  = default;
    ~RankRepository() = default;

    RankRepository(RankRepository const&)            = delete;
    RankRepository(RankRepository&&)                 = delete;
    RankRepository& operator=(RankRepository const&) = delete;
    RankRepository& operator=(RankRepository&&)      = delete;

    ll::Expected<> migrate();

    [[nodiscard]] ll::Expected<LoadedRankData> loadAll();

    ll::Expected<> upsertAssignment(
        std::string_view xuid,
        std::string_view rankId,
        std::string_view assignedBy,
        int64_t          assignedAt
    );
    ll::Expected<> deleteAssignment(std::string_view xuid, std::string_view rankId);
    ll::Expected<> deleteAssignmentsByRankId(std::string_view rankId);

    ll::Expected<> upsertPlaytimeBatchSync(std::vector<PlaytimeRecord> const& records);
    void           upsertPlaytimeBatchAsync(std::vector<PlaytimeRecord> const& records);
};

} // namespace sks::ranks
