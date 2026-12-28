#pragma once

#include "model/RankModels.h"
#include "sks/ranks/IRankService.h"
#include "storage/RankRepository.h"

#include "ll/api/Expected.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sks::ranks {

class RankService final : public IRankService {
public:
    explicit RankService(std::filesystem::path ranksPath);
    ~RankService() override = default;

    RankService(RankService const&)            = delete;
    RankService(RankService&&)                 = delete;
    RankService& operator=(RankService const&) = delete;
    RankService& operator=(RankService&&)      = delete;

    ll::Expected<> initialize();
    void           shutdown();

    // IRankService implementation (exception-safe DLL boundaries).
    [[nodiscard]] std::optional<bool>        getBool(std::string_view xuid, std::string_view node) const override;
    [[nodiscard]] std::optional<int32_t>     getInt(std::string_view xuid, std::string_view node) const override;
    [[nodiscard]] std::optional<std::string> getString(std::string_view xuid, std::string_view node) const override;
    [[nodiscard]] bool                       hasRank(std::string_view xuid, std::string_view rankId) const override;
    [[nodiscard]] std::string                getPrimaryRank(std::string_view xuid) const override;
    void                                     registerKnownNode(
        std::string_view node,
        NodeType         type,
        std::string_view defaultValue,
        std::string_view ownerMod
    ) override;

    bool registerConditionEvaluator(
        std::string_view ownerMod,
        std::string_view typeName,
        ConditionEvalFn  evaluator
    ) override;
    void unregisterExtensionsByOwner(std::string_view ownerMod) override;
    void invalidatePlayer(std::string_view xuid) override;
    void invalidateAll() override;

    // Lifecycle & event hooks.
    void onPlayerJoin(std::string_view xuid);
    void onPlayerDisconnect(std::string_view xuid);
    void onPlayerPermChanged(std::string_view xuid);
    void flushOnlinePlaytime(bool synchronous);

    // Rank management helpers (reused by commands & UI).
    ll::Expected<> reloadRanks();
    ll::Expected<> createRank(std::string_view rankId, int32_t power, std::string_view displayName = {});
    ll::Expected<> setRankPower(std::string_view rankId, int32_t power);
    ll::Expected<> setRankNode(std::string_view rankId, std::string_view nodeKey, NodeValue value);
    ll::Expected<> removeRankNode(std::string_view rankId, std::string_view nodeKey);
    ll::Expected<> setRankCondition(std::string_view rankId, ConditionNode condition);
    ll::Expected<> assignRank(std::string_view xuid, std::string_view rankId, std::string_view assignedBy);
    ll::Expected<> revokeRank(std::string_view xuid, std::string_view rankId);
    ll::Expected<> deleteRank(std::string_view rankId);

    [[nodiscard]] std::optional<RankDef>      getRankSnapshot(std::string_view rankId) const;
    [[nodiscard]] std::vector<RankDef>        listRanks() const;
    [[nodiscard]] std::vector<std::string>    getAssignedRankIds(std::string_view xuid) const;
    [[nodiscard]] std::vector<KnownNodeEntry> getKnownNodes() const;
    [[nodiscard]] ll::Expected<size_t>        exportKnownNodes(std::filesystem::path const& outPath) const;
    [[nodiscard]] std::vector<std::string>    getActiveRankIds(std::string_view xuid) const;
    [[nodiscard]] int64_t                     getPlaytimeSeconds(std::string_view xuid) const;
    [[nodiscard]] bool                        hasConditionEvaluator(std::string_view typeName) const;
    [[nodiscard]] std::optional<std::string>  getNodeFormatted(std::string_view xuid, std::string_view node) const;

private:
    struct CustomEvaluatorEntry {
        std::string     ownerMod;
        ConditionEvalFn evaluator;
    };

    struct CachedPlayerRanks {
        uint64_t                 epoch          = 0;
        bool                     isOnline       = false;
        bool                     isOp           = false;
        std::optional<int32_t>   dimId;
        size_t                   thresholdCount = 0;
        std::vector<std::string> activeRankIds;
    };

    struct PendingEvent {
        std::string      xuid;
        RankChangeAction action = RankChangeAction::Reloaded;
    };

    [[nodiscard]] EvalContext buildEvalContext(std::string_view xuid) const;
    [[nodiscard]] std::vector<RankDef const*> getActiveRanksSnapshot(
        std::string_view      xuid,
        EvalContext const&    ctx,
        std::vector<RankDef>& outCopies
    ) const;
    [[nodiscard]] uint64_t playerEpochLocked(std::string const& xuidStr) const noexcept;
    [[nodiscard]] size_t   countSatisfiedThresholdsLocked(int64_t playtimeSeconds) const noexcept;
    void                   rebuildPlaytimeThresholdsLocked();
    void                   seedBuiltinKnownNodesLocked();
    void                   logTypeMismatch(
        std::string_view rankId,
        std::string_view matchedKey,
        std::string_view requestedNode,
        NodeType         expectedType,
        NodeType         actualType
    ) const;

    static void    publishEvents(std::vector<PendingEvent> const& events);
    static int64_t nowEpochSeconds() noexcept;

    std::filesystem::path mRanksPath;
    RankRepository        mRepo;

    mutable std::shared_mutex                                          mMutex;
    uint64_t                                                           mCacheEpoch = 1;
    mutable std::unordered_map<std::string, uint64_t>                  mPlayerEpoch;
    std::unordered_map<std::string, CustomEvaluatorEntry>              mCustomEvaluators;
    std::unordered_map<std::string, RankDef>                           mRanks;
    std::vector<int64_t>                                               mPlaytimeThresholds;
    std::unordered_map<std::string, std::unordered_set<std::string>>   mAssignmentsByXuid;
    std::unordered_map<std::string, int64_t>                           mPlaytimeSecondsByXuid;
    std::unordered_map<std::string, int64_t>                           mOnlineLastFlushedAt;
    mutable std::unordered_map<std::string, CachedPlayerRanks>         mActiveCache;
    mutable std::unordered_set<std::string>                            mLoggedTypeMismatches;
    std::map<std::string, KnownNodeEntry>                              mKnownNodes;
};

} // namespace sks::ranks
