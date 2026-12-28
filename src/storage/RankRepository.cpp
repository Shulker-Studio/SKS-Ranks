#include "storage/RankRepository.h"

#include "sks/core/Core.h"
#include "sks/core/DbService.h"
#include "sks/core/Types.h"

#include <string>
#include <variant>

namespace sks::ranks {

namespace {

constexpr std::string_view kOwnerMod = "SKS-Ranks";

constexpr std::string_view kSchemaV1Sql = R"sql(
CREATE TABLE IF NOT EXISTS sks_ranks_assignments (
    xuid        TEXT    NOT NULL,
    rank_id     TEXT    NOT NULL,
    assigned_by TEXT    NOT NULL,
    assigned_at INTEGER NOT NULL,
    PRIMARY KEY (xuid, rank_id)
);
CREATE INDEX IF NOT EXISTS idx_sks_ranks_assign_xuid ON sks_ranks_assignments(xuid);

CREATE TABLE IF NOT EXISTS sks_ranks_playtime (
    xuid          TEXT    PRIMARY KEY,
    total_seconds INTEGER NOT NULL,
    updated_at    INTEGER NOT NULL
);
)sql";

constexpr std::string_view kSelectAssignmentsSql =
    "SELECT xuid, rank_id, assigned_by, assigned_at FROM sks_ranks_assignments;";
constexpr std::string_view kSelectPlaytimeSql =
    "SELECT xuid, total_seconds, updated_at FROM sks_ranks_playtime;";

constexpr std::string_view kUpsertAssignmentSql =
    "INSERT INTO sks_ranks_assignments (xuid, rank_id, assigned_by, assigned_at) VALUES (?1, ?2, ?3, ?4) "
    "ON CONFLICT(xuid, rank_id) DO UPDATE SET assigned_by = excluded.assigned_by, assigned_at = excluded.assigned_at;";
constexpr std::string_view kDeleteAssignmentSql =
    "DELETE FROM sks_ranks_assignments WHERE xuid = ?1 AND rank_id = ?2;";
constexpr std::string_view kDeleteAssignmentsByRankSql =
    "DELETE FROM sks_ranks_assignments WHERE rank_id = ?1;";
constexpr std::string_view kUpsertPlaytimeSql =
    "INSERT INTO sks_ranks_playtime (xuid, total_seconds, updated_at) VALUES (?1, ?2, ?3) "
    "ON CONFLICT(xuid) DO UPDATE SET total_seconds = excluded.total_seconds, updated_at = excluded.updated_at;";

std::string const* getText(sks::core::DbRow const& row, size_t idx) noexcept {
    if (idx >= row.size()) {
        return nullptr;
    }
    return std::get_if<std::string>(&row[idx]);
}

int64_t const* getInt(sks::core::DbRow const& row, size_t idx) noexcept {
    if (idx >= row.size()) {
        return nullptr;
    }
    return std::get_if<int64_t>(&row[idx]);
}

std::vector<sks::core::DbStatement> buildPlaytimeStatements(std::vector<PlaytimeRecord> const& records) {
    std::vector<sks::core::DbStatement> stmts;
    stmts.reserve(records.size());
    for (auto const& rec : records) {
        if (rec.xuid.empty()) {
            continue;
        }
        sks::core::DbStatement stmt{};
        stmt.sql    = std::string{kUpsertPlaytimeSql};
        stmt.params = {rec.xuid, rec.totalSeconds, rec.updatedAt};
        stmts.push_back(std::move(stmt));
    }
    return stmts;
}

} // namespace

ll::Expected<> RankRepository::migrate() {
    return sks::core::db().runMigration("sks-ranks", 1, kSchemaV1Sql);
}

ll::Expected<LoadedRankData> RankRepository::loadAll() {
    auto&          database = sks::core::db();
    LoadedRankData data{};

    auto assignRes = database.query(kSelectAssignmentsSql);
    if (!assignRes) {
        return ll::forwardError(assignRes.error());
    }
    for (auto const& row : assignRes.value()) {
        auto const* xuidPtr       = getText(row, 0);
        auto const* rankIdPtr     = getText(row, 1);
        auto const* assignedByPtr = getText(row, 2);
        auto const* assignedAtPtr = getInt(row, 3);
        if (xuidPtr == nullptr || xuidPtr->empty() || rankIdPtr == nullptr || rankIdPtr->empty()) {
            continue;
        }
        RankAssignment rec{};
        rec.xuid       = *xuidPtr;
        rec.rankId     = *rankIdPtr;
        rec.assignedBy = assignedByPtr != nullptr ? *assignedByPtr : "";
        rec.assignedAt = assignedAtPtr != nullptr ? *assignedAtPtr : 0;
        data.assignments.push_back(std::move(rec));
    }

    auto playtimeRes = database.query(kSelectPlaytimeSql);
    if (!playtimeRes) {
        return ll::forwardError(playtimeRes.error());
    }
    for (auto const& row : playtimeRes.value()) {
        auto const* xuidPtr      = getText(row, 0);
        auto const* totalSecPtr  = getInt(row, 1);
        auto const* updatedAtPtr = getInt(row, 2);
        if (xuidPtr == nullptr || xuidPtr->empty() || totalSecPtr == nullptr) {
            continue;
        }
        PlaytimeRecord rec{};
        rec.xuid         = *xuidPtr;
        rec.totalSeconds = *totalSecPtr >= 0 ? *totalSecPtr : 0;
        rec.updatedAt    = updatedAtPtr != nullptr ? *updatedAtPtr : 0;
        data.playtimes.push_back(std::move(rec));
    }

    return data;
}

ll::Expected<> RankRepository::upsertAssignment(
    std::string_view xuid,
    std::string_view rankId,
    std::string_view assignedBy,
    int64_t          assignedAt
) {
    auto res = sks::core::db().execute(
        kUpsertAssignmentSql,
        {std::string{xuid}, std::string{rankId}, std::string{assignedBy}, assignedAt}
    );
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> RankRepository::deleteAssignment(std::string_view xuid, std::string_view rankId) {
    auto res = sks::core::db().execute(kDeleteAssignmentSql, {std::string{xuid}, std::string{rankId}});
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> RankRepository::deleteAssignmentsByRankId(std::string_view rankId) {
    auto res = sks::core::db().execute(kDeleteAssignmentsByRankSql, {std::string{rankId}});
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> RankRepository::upsertPlaytimeBatchSync(std::vector<PlaytimeRecord> const& records) {
    auto stmts = buildPlaytimeStatements(records);
    if (stmts.empty()) {
        return {};
    }
    auto res = sks::core::db().executeTransaction(stmts);
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

void RankRepository::upsertPlaytimeBatchAsync(std::vector<PlaytimeRecord> const& records) {
    auto stmts = buildPlaytimeStatements(records);
    if (stmts.empty()) {
        return;
    }
    sks::core::db().executeTransactionAsync(kOwnerMod, std::move(stmts));
}

} // namespace sks::ranks
