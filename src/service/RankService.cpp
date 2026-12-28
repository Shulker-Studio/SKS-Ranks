#include "service/RankService.h"

#include "chat/ChatFormatUtil.h"
#include "config/RanksStore.h"
#include "engine/ConditionEval.h"
#include "engine/RankResolver.h"
#include "mod/SksRanks.h"
#include "sks/ranks/RankChangedEvent.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

namespace sks::ranks {

namespace {

constexpr std::string_view kModName = "SKS-Ranks";

std::atomic<uint64_t> gNodesExportTempCounter{0};

std::optional<std::string> normalizeCustomConditionType(std::string_view input) {
    if (input.empty()) {
        return std::nullopt;
    }
    std::string out;
    out.reserve(input.size());
    for (char const c : input) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-') {
            out.push_back(c);
        } else {
            return std::nullopt;
        }
    }
    return out;
}

bool isBuiltinConditionType(std::string_view input) noexcept {
    return input == "none" || input == "always_active" || input == "op" || input == "playtime" || input == "dimension"
        || input == "not" || input == "and" || input == "or";
}

} // namespace

RankService::RankService(std::filesystem::path ranksPath) : mRanksPath(std::move(ranksPath)) {}

int64_t RankService::nowEpochSeconds() noexcept {
    auto const now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
}

void RankService::seedBuiltinKnownNodesLocked() {
    auto addNode = [this](std::string_view node, NodeType type, std::string_view defaultVal) {
        KnownNodeEntry entry{};
        entry.node         = std::string{node};
        entry.type         = type;
        entry.defaultValue = std::string{defaultVal};
        entry.ownerMod     = std::string{kModName};
        mKnownNodes.insert_or_assign(entry.node, std::move(entry));
    };

    addNode("sks.ranks.name_format", NodeType::String, kDefaultNameFormat);
    addNode("sks.ranks.chat.prefix", NodeType::String, "");
    addNode("sks.ranks.chat.suffix", NodeType::String, "");
    addNode("sks.ranks.command.rank", NodeType::Bool, "false");
}

void RankService::rebuildPlaytimeThresholdsLocked() {
    mPlaytimeThresholds.clear();
    for (auto const& [_, rank] : mRanks) {
        collectPlaytimeThresholds(rank.condition, mPlaytimeThresholds);
    }
    std::sort(mPlaytimeThresholds.begin(), mPlaytimeThresholds.end());
    auto const last = std::unique(mPlaytimeThresholds.begin(), mPlaytimeThresholds.end());
    mPlaytimeThresholds.erase(last, mPlaytimeThresholds.end());
}

size_t RankService::countSatisfiedThresholdsLocked(int64_t playtimeSeconds) const noexcept {
    size_t count = 0;
    for (int64_t const threshold : mPlaytimeThresholds) {
        if (playtimeSeconds >= threshold) {
            ++count;
        } else {
            break;
        }
    }
    return count;
}

ll::Expected<> RankService::initialize() {
    auto parsed = loadOrCreateRanksFile(mRanksPath);
    if (!parsed.ok) {
        return ll::makeStringError("Failed to load ranks.json: " + parsed.error);
    }

    if (auto res = mRepo.migrate(); !res) {
        return ll::forwardError(res.error());
    }

    auto loaded = mRepo.loadAll();
    if (!loaded) {
        return ll::forwardError(loaded.error());
    }

    auto& logger = SksRanks::getInstance().getSelf().getLogger();
    size_t orphanCount = 0;

    {
        std::unique_lock lock{mMutex};
        mRanks = std::move(parsed.ranks);
        rebuildPlaytimeThresholdsLocked();
        mAssignmentsByXuid.clear();
        mPlaytimeSecondsByXuid.clear();
        mOnlineLastFlushedAt.clear();
        mActiveCache.clear();
        mPlayerEpoch.clear();
        mLoggedTypeMismatches.clear();
        ++mCacheEpoch;

        for (auto& assign : loaded->assignments) {
            if (!mRanks.contains(assign.rankId)) {
                ++orphanCount;
            }
            mAssignmentsByXuid[std::move(assign.xuid)].insert(std::move(assign.rankId));
        }
        for (auto const& pt : loaded->playtimes) {
            mPlaytimeSecondsByXuid[pt.xuid] = pt.totalSeconds;
        }

        seedBuiltinKnownNodesLocked();

        if (auto level = ll::service::getLevel()) {
            int64_t const now = nowEpochSeconds();
            level->forEachPlayer([this, now](Player& player) {
                if (!player.isSimulated()) {
                    auto const xuid = player.getXuid();
                    if (!xuid.empty()) {
                        mOnlineLastFlushedAt[xuid] = now;
                    }
                }
                return true;
            });
        }
    }

    if (orphanCount > 0) {
        logger.warn(
            "Loaded {} orphan rank assignment(s) referencing removed rank IDs; they will be safely ignored.",
            orphanCount
        );
    }

    return {};
}

void RankService::shutdown() {
    try {
        flushOnlinePlaytime(true);
        std::vector<ConditionEvalFn> toDestroy;
        {
            std::unique_lock lock{mMutex};
            toDestroy.reserve(mCustomEvaluators.size());
            for (auto& [_, entry] : mCustomEvaluators) {
                toDestroy.push_back(std::move(entry.evaluator));
            }
            mCustomEvaluators.clear();
            mOnlineLastFlushedAt.clear();
            mActiveCache.clear();
            mPlayerEpoch.clear();
            ++mCacheEpoch;
        }
        toDestroy.clear();
    } catch (...) {}
}

uint64_t RankService::playerEpochLocked(std::string const& xuidStr) const noexcept {
    if (auto const it = mPlayerEpoch.find(xuidStr); it != mPlayerEpoch.end()) {
        return it->second;
    }
    return 0;
}

bool RankService::registerConditionEvaluator(
    std::string_view ownerMod,
    std::string_view typeName,
    ConditionEvalFn  evaluator
) {
    try {
        if (ownerMod.empty() || !evaluator) {
            return false;
        }
        auto normalized = normalizeCustomConditionType(typeName);
        if (!normalized.has_value() || isBuiltinConditionType(*normalized)) {
            return false;
        }

        std::vector<ConditionEvalFn> toDestroy;
        {
            std::unique_lock lock{mMutex};
            if (auto it = mCustomEvaluators.find(*normalized); it != mCustomEvaluators.end()) {
                toDestroy.push_back(std::move(it->second.evaluator));
                it->second.ownerMod  = std::string{ownerMod};
                it->second.evaluator = std::move(evaluator);
            } else {
                mCustomEvaluators.emplace(
                    std::move(*normalized),
                    CustomEvaluatorEntry{.ownerMod = std::string{ownerMod}, .evaluator = std::move(evaluator)}
                );
            }
            mActiveCache.clear();
            mPlayerEpoch.clear();
            ++mCacheEpoch;
        }
        toDestroy.clear();
        return true;
    } catch (...) {
        return false;
    }
}

void RankService::unregisterExtensionsByOwner(std::string_view ownerMod) {
    try {
        if (ownerMod.empty()) {
            return;
        }

        std::vector<ConditionEvalFn> toDestroy;
        {
            std::unique_lock lock{mMutex};
            for (auto it = mCustomEvaluators.begin(); it != mCustomEvaluators.end();) {
                if (it->second.ownerMod == ownerMod) {
                    toDestroy.push_back(std::move(it->second.evaluator));
                    it = mCustomEvaluators.erase(it);
                    continue;
                }
                ++it;
            }
        }
        toDestroy.clear();
        invalidateAll();
    } catch (...) {}
}

EvalContext RankService::buildEvalContext(std::string_view xuid) const {
    EvalContext ctx{};
    if (xuid.empty()) {
        return ctx;
    }

    if (auto level = ll::service::getLevel()) {
        auto* player = level->findPlayer([xuid](Player const& candidate) {
            return !candidate.isSimulated() && candidate.getXuid() == xuid;
        });
        if (player != nullptr) {
            ctx.isOnline = true;
            ctx.isOp     = player->isOperator();
            ctx.dimId    = player->getDimensionId().mValue;
        }
    }

    return ctx;
}

std::vector<RankDef const*> RankService::getActiveRanksSnapshot(
    std::string_view      xuid,
    EvalContext const&    ctx,
    std::vector<RankDef>& outCopies
) const {
    std::string const xuidStr{xuid};

    uint64_t                                             snapshotEpoch       = 0;
    uint64_t                                             snapshotPlayerEpoch = 0;
    size_t                                               thresholdCount      = 0;
    EvalContext                                          evalCtx             = ctx;
    std::unordered_map<std::string, RankDef>             ranksSnapshot;
    std::unordered_set<std::string>                      assignedSnapshot;
    std::unordered_map<std::string, ConditionEvalFn>     evaluatorsSnapshot;

    {
        std::shared_lock lock{mMutex};
        snapshotEpoch       = mCacheEpoch;
        snapshotPlayerEpoch = playerEpochLocked(xuidStr);

        if (auto ptIt = mPlaytimeSecondsByXuid.find(xuidStr); ptIt != mPlaytimeSecondsByXuid.end()) {
            evalCtx.playtimeSeconds = ptIt->second;
        }
        thresholdCount = countSatisfiedThresholdsLocked(evalCtx.playtimeSeconds);

        if (auto it = mActiveCache.find(xuidStr); it != mActiveCache.end()) {
            auto const& entry = it->second;
            if (entry.epoch == snapshotEpoch && entry.isOnline == evalCtx.isOnline && entry.isOp == evalCtx.isOp
                && entry.dimId == evalCtx.dimId && entry.thresholdCount == thresholdCount) {
                outCopies.clear();
                outCopies.reserve(entry.activeRankIds.size());
                for (auto const& rankId : entry.activeRankIds) {
                    if (auto rankIt = mRanks.find(rankId); rankIt != mRanks.end()) {
                        outCopies.push_back(rankIt->second);
                    }
                }
                std::vector<RankDef const*> ptrs;
                ptrs.reserve(outCopies.size());
                for (auto const& copy : outCopies) {
                    ptrs.push_back(&copy);
                }
                return ptrs;
            }
        }

        ranksSnapshot = mRanks;
        if (auto aIt = mAssignmentsByXuid.find(xuidStr); aIt != mAssignmentsByXuid.end()) {
            assignedSnapshot = aIt->second;
        }
        evaluatorsSnapshot.reserve(mCustomEvaluators.size());
        for (auto const& [typeName, entry] : mCustomEvaluators) {
            if (entry.evaluator) {
                evaluatorsSnapshot.emplace(typeName, entry.evaluator);
            }
        }
    }

    // Evaluate custom conditions completely outside mMutex to prevent re-entrancy deadlocks.
    CustomConditionEvalFn customEval;
    if (!evaluatorsSnapshot.empty()) {
        customEval = [&evaluatorsSnapshot, &xuidStr](std::string_view customType, std::string_view paramsJson) {
            auto const it = evaluatorsSnapshot.find(std::string{customType});
            if (it == evaluatorsSnapshot.end() || !it->second) {
                return false;
            }
            try {
                return it->second(xuidStr, paramsJson);
            } catch (...) {
                return false;
            }
        };
    }

    auto const resolved = collectActiveRanks(ranksSnapshot, assignedSnapshot, evalCtx, customEval);

    CachedPlayerRanks cacheEntry{};
    cacheEntry.epoch          = snapshotEpoch;
    cacheEntry.isOnline       = evalCtx.isOnline;
    cacheEntry.isOp           = evalCtx.isOp;
    cacheEntry.dimId          = evalCtx.dimId;
    cacheEntry.thresholdCount = thresholdCount;
    cacheEntry.activeRankIds.reserve(resolved.size());

    outCopies.clear();
    outCopies.reserve(resolved.size());
    for (auto const* rank : resolved) {
        cacheEntry.activeRankIds.push_back(rank->id);
        outCopies.push_back(*rank);
    }

    {
        std::unique_lock lock{mMutex};
        if (mCacheEpoch == snapshotEpoch && playerEpochLocked(xuidStr) == snapshotPlayerEpoch) {
            mActiveCache.insert_or_assign(xuidStr, std::move(cacheEntry));
        }
    }

    // evaluatorsSnapshot is destroyed here, outside any lock.
    std::vector<RankDef const*> ptrs;
    ptrs.reserve(outCopies.size());
    for (auto const& copy : outCopies) {
        ptrs.push_back(&copy);
    }
    return ptrs;
}

void RankService::logTypeMismatch(
    std::string_view rankId,
    std::string_view matchedKey,
    std::string_view requestedNode,
    NodeType         expectedType,
    NodeType         actualType
) const {
    std::string dedupKey;
    dedupKey.reserve(rankId.size() + matchedKey.size() + requestedNode.size() + 8);
    dedupKey.append(rankId);
    dedupKey.push_back('|');
    dedupKey.append(matchedKey);
    dedupKey.push_back('|');
    dedupKey.append(requestedNode);
    dedupKey.push_back('|');
    dedupKey.append(nodeTypeToString(expectedType));

    bool shouldLog = false;
    {
        std::unique_lock lock{mMutex};
        shouldLog = mLoggedTypeMismatches.insert(std::move(dedupKey)).second;
    }
    if (shouldLog) {
        auto& logger = SksRanks::getInstance().getSelf().getLogger();
        if (matchedKey.ends_with('*')) {
            logger.debug(
                "Rank '{}' wildcard node '{}' (matched for '{}') type mismatch: expected {}, got {}; falling back to "
                "lower-power ranks.",
                rankId,
                matchedKey,
                requestedNode,
                nodeTypeToString(expectedType),
                nodeTypeToString(actualType)
            );
        } else {
            logger.warn(
                "Rank '{}' node '{}' (matched for '{}') type mismatch: expected {}, got {}; falling back to "
                "lower-power ranks.",
                rankId,
                matchedKey,
                requestedNode,
                nodeTypeToString(expectedType),
                nodeTypeToString(actualType)
            );
        }
    }
}

std::optional<bool> RankService::getBool(std::string_view xuid, std::string_view node) const {
    try {
        if (xuid.empty() || node.empty()) {
            return std::nullopt;
        }
        auto const           ctx = buildEvalContext(xuid);
        std::vector<RankDef> copies;
        auto const           active = getActiveRanksSnapshot(xuid, ctx, copies);
        return resolveBool(
            active,
            node,
            [this](
                std::string_view rankId,
                std::string_view matchedKey,
                std::string_view requestedNode,
                NodeType         expectedType,
                NodeType         actualType
            ) { logTypeMismatch(rankId, matchedKey, requestedNode, expectedType, actualType); }
        );
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<int32_t> RankService::getInt(std::string_view xuid, std::string_view node) const {
    try {
        if (xuid.empty() || node.empty()) {
            return std::nullopt;
        }
        auto const           ctx = buildEvalContext(xuid);
        std::vector<RankDef> copies;
        auto const           active = getActiveRanksSnapshot(xuid, ctx, copies);
        return resolveInt(
            active,
            node,
            [this](
                std::string_view rankId,
                std::string_view matchedKey,
                std::string_view requestedNode,
                NodeType         expectedType,
                NodeType         actualType
            ) { logTypeMismatch(rankId, matchedKey, requestedNode, expectedType, actualType); }
        );
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<std::string> RankService::getString(std::string_view xuid, std::string_view node) const {
    try {
        if (xuid.empty() || node.empty()) {
            return std::nullopt;
        }
        auto const           ctx = buildEvalContext(xuid);
        std::vector<RankDef> copies;
        auto const           active = getActiveRanksSnapshot(xuid, ctx, copies);
        return resolveString(
            active,
            node,
            [this](
                std::string_view rankId,
                std::string_view matchedKey,
                std::string_view requestedNode,
                NodeType         expectedType,
                NodeType         actualType
            ) { logTypeMismatch(rankId, matchedKey, requestedNode, expectedType, actualType); }
        );
    } catch (...) {
        return std::nullopt;
    }
}

bool RankService::hasRank(std::string_view xuid, std::string_view rankId) const {
    try {
        if (xuid.empty() || rankId.empty()) {
            return false;
        }
        auto const           ctx = buildEvalContext(xuid);
        std::vector<RankDef> copies;
        auto const           active = getActiveRanksSnapshot(xuid, ctx, copies);
        for (auto const* rank : active) {
            if (rank != nullptr && rank->id == rankId) {
                return true;
            }
        }
        return false;
    } catch (...) {
        return false;
    }
}

std::string RankService::getPrimaryRank(std::string_view xuid) const {
    try {
        if (xuid.empty()) {
            return {};
        }
        auto const           ctx = buildEvalContext(xuid);
        std::vector<RankDef> copies;
        auto const           active = getActiveRanksSnapshot(xuid, ctx, copies);
        return resolvePrimaryRank(active);
    } catch (...) {
        return {};
    }
}

void RankService::registerKnownNode(
    std::string_view node,
    NodeType         type,
    std::string_view defaultValue,
    std::string_view ownerMod
) {
    try {
        if (node.empty()) {
            return;
        }
        KnownNodeEntry entry{};
        entry.node         = std::string{node};
        entry.type         = type;
        entry.defaultValue = std::string{defaultValue};
        entry.ownerMod     = std::string{ownerMod};

        std::unique_lock lock{mMutex};
        mKnownNodes.insert_or_assign(entry.node, std::move(entry));
    } catch (...) {}
}

void RankService::onPlayerJoin(std::string_view xuid) {
    try {
        if (xuid.empty()) {
            return;
        }
        std::string const xuidStr{xuid};
        int64_t const     now = nowEpochSeconds();
        std::unique_lock  lock{mMutex};
        mOnlineLastFlushedAt[xuidStr] = now;
        mActiveCache.erase(xuidStr);
        ++mPlayerEpoch[xuidStr];
    } catch (...) {}
}

void RankService::onPlayerDisconnect(std::string_view xuid) {
    try {
        if (xuid.empty()) {
            return;
        }
        std::string const           xuidStr{xuid};
        int64_t const               now = nowEpochSeconds();
        std::vector<PlaytimeRecord> batch;
        std::vector<PendingEvent>   events;

        {
            std::unique_lock lock{mMutex};
            if (auto it = mOnlineLastFlushedAt.find(xuidStr); it != mOnlineLastFlushedAt.end()) {
                int64_t const prevTotal   = mPlaytimeSecondsByXuid[xuidStr];
                int64_t const delta       = std::max<int64_t>(0, now - it->second);
                int64_t const newTotal    = prevTotal + delta;
                it->second                = now;
                mPlaytimeSecondsByXuid[xuidStr] = newTotal;

                bool crossed = false;
                for (int64_t const threshold : mPlaytimeThresholds) {
                    if (prevTotal < threshold && newTotal >= threshold) {
                        crossed = true;
                        break;
                    }
                }
                if (crossed) {
                    events.push_back(PendingEvent{xuidStr, RankChangeAction::PlaytimeThreshold});
                }
                batch.push_back(PlaytimeRecord{xuidStr, newTotal, now});
                mOnlineLastFlushedAt.erase(it);
            }
            mActiveCache.erase(xuidStr);
            ++mPlayerEpoch[xuidStr];
        }

        if (!batch.empty()) {
            mRepo.upsertPlaytimeBatchAsync(batch);
        }
        publishEvents(events);
    } catch (...) {}
}

void RankService::onPlayerPermChanged(std::string_view xuid) {
    invalidatePlayer(xuid);
}

void RankService::invalidatePlayer(std::string_view xuid) {
    try {
        if (xuid.empty()) {
            return;
        }
        std::string const xuidStr{xuid};
        std::unique_lock  lock{mMutex};
        mActiveCache.erase(xuidStr);
        ++mPlayerEpoch[xuidStr];
    } catch (...) {}
}

void RankService::invalidateAll() {
    try {
        std::unique_lock lock{mMutex};
        mActiveCache.clear();
        mPlayerEpoch.clear();
        ++mCacheEpoch;
    } catch (...) {}
}

void RankService::flushOnlinePlaytime(bool synchronous) {
    try {
        int64_t const               now = nowEpochSeconds();
        std::vector<PlaytimeRecord> batch;
        std::vector<PendingEvent>   events;

        {
            std::unique_lock lock{mMutex};
            batch.reserve(mOnlineLastFlushedAt.size());
            for (auto& [xuid, lastFlushedAt] : mOnlineLastFlushedAt) {
                int64_t const delta = std::max<int64_t>(0, now - lastFlushedAt);
                if (delta <= 0) {
                    continue;
                }
                int64_t const prevTotal = mPlaytimeSecondsByXuid[xuid];
                int64_t const newTotal  = prevTotal + delta;
                lastFlushedAt           = now;
                mPlaytimeSecondsByXuid[xuid] = newTotal;

                bool crossed = false;
                for (int64_t const threshold : mPlaytimeThresholds) {
                    if (prevTotal < threshold && newTotal >= threshold) {
                        crossed = true;
                        break;
                    }
                }
                if (crossed) {
                    mActiveCache.erase(xuid);
                    ++mPlayerEpoch[xuid];
                    events.push_back(PendingEvent{xuid, RankChangeAction::PlaytimeThreshold});
                }
                batch.push_back(PlaytimeRecord{xuid, newTotal, now});
            }
        }

        if (!batch.empty()) {
            if (synchronous) {
                if (auto res = mRepo.upsertPlaytimeBatchSync(batch); !res) {
                    SksRanks::getInstance().getSelf().getLogger().warn(
                        "Failed to flush online playtime synchronously: {}",
                        res.error().message()
                    );
                }
            } else {
                mRepo.upsertPlaytimeBatchAsync(batch);
            }
        }
        publishEvents(events);
    } catch (...) {}
}

ll::Expected<> RankService::reloadRanks() {
    auto parsed = loadOrCreateRanksFile(mRanksPath);
    if (!parsed.ok) {
        SksRanks::getInstance().getSelf().getLogger().error(
            "Failed to reload ranks.json ({}); keeping current in-memory ranks.",
            parsed.error
        );
        return ll::makeStringError(parsed.error);
    }

    size_t orphanCount = 0;
    {
        std::unique_lock lock{mMutex};
        mRanks = std::move(parsed.ranks);
        rebuildPlaytimeThresholdsLocked();
        mActiveCache.clear();
        mLoggedTypeMismatches.clear();
        ++mCacheEpoch;

        for (auto const& [_, assignedSet] : mAssignmentsByXuid) {
            for (auto const& rankId : assignedSet) {
                if (!mRanks.contains(rankId)) {
                    ++orphanCount;
                }
            }
        }
    }

    if (orphanCount > 0) {
        SksRanks::getInstance().getSelf().getLogger().warn(
            "After reload, {} orphan rank assignment(s) reference removed rank IDs; they will be safely ignored.",
            orphanCount
        );
    }

    publishEvents({PendingEvent{"", RankChangeAction::Reloaded}});
    return {};
}

ll::Expected<> RankService::createRank(std::string_view rankId, int32_t power, std::string_view displayName) {
    if (rankId.empty()) {
        return ll::makeStringError("rankId must not be empty");
    }

    std::string const                        rankStr{rankId};
    std::unordered_map<std::string, RankDef> nextRanks;
    {
        std::shared_lock lock{mMutex};
        if (mRanks.contains(rankStr)) {
            return ll::makeStringError("rank '" + rankStr + "' already exists");
        }
        nextRanks = mRanks;
    }

    RankDef def{};
    def.id             = rankStr;
    def.name           = displayName.empty() ? rankStr : std::string{displayName};
    def.power          = power;
    def.condition.type = ConditionType::None;
    nextRanks.emplace(rankStr, std::move(def));

    std::string saveErr;
    if (!saveRanksFileAtomic(mRanksPath, nextRanks, saveErr)) {
        return ll::makeStringError("failed to save ranks.json: " + saveErr);
    }

    {
        std::unique_lock lock{mMutex};
        mRanks = std::move(nextRanks);
        rebuildPlaytimeThresholdsLocked();
        mActiveCache.clear();
        mLoggedTypeMismatches.clear();
        ++mCacheEpoch;
    }

    publishEvents({PendingEvent{"", RankChangeAction::Reloaded}});
    return {};
}

ll::Expected<> RankService::setRankPower(std::string_view rankId, int32_t power) {
    if (rankId.empty()) {
        return ll::makeStringError("rankId must not be empty");
    }

    std::string const                        rankStr{rankId};
    std::unordered_map<std::string, RankDef> nextRanks;
    {
        std::shared_lock lock{mMutex};
        if (!mRanks.contains(rankStr)) {
            return ll::makeStringError("rank '" + rankStr + "' does not exist");
        }
        nextRanks                 = mRanks;
        nextRanks.at(rankStr).power = power;
    }

    std::string saveErr;
    if (!saveRanksFileAtomic(mRanksPath, nextRanks, saveErr)) {
        return ll::makeStringError("failed to save ranks.json: " + saveErr);
    }

    {
        std::unique_lock lock{mMutex};
        mRanks = std::move(nextRanks);
        mActiveCache.clear();
        mLoggedTypeMismatches.clear();
        ++mCacheEpoch;
    }

    publishEvents({PendingEvent{"", RankChangeAction::Reloaded}});
    return {};
}

ll::Expected<> RankService::setRankNode(std::string_view rankId, std::string_view nodeKey, NodeValue value) {
    if (rankId.empty() || nodeKey.empty()) {
        return ll::makeStringError("rankId and nodeKey must not be empty");
    }

    std::string const                        rankStr{rankId};
    std::unordered_map<std::string, RankDef> nextRanks;
    {
        std::shared_lock lock{mMutex};
        if (!mRanks.contains(rankStr)) {
            return ll::makeStringError("rank '" + rankStr + "' does not exist");
        }
        nextRanks = mRanks;
        nextRanks.at(rankStr).nodes.insert_or_assign(std::string{nodeKey}, std::move(value));
    }

    std::string saveErr;
    if (!saveRanksFileAtomic(mRanksPath, nextRanks, saveErr)) {
        return ll::makeStringError("failed to save ranks.json: " + saveErr);
    }

    {
        std::unique_lock lock{mMutex};
        mRanks = std::move(nextRanks);
        mActiveCache.clear();
        mLoggedTypeMismatches.clear();
        ++mCacheEpoch;
    }

    publishEvents({PendingEvent{"", RankChangeAction::Reloaded}});
    return {};
}

ll::Expected<> RankService::removeRankNode(std::string_view rankId, std::string_view nodeKey) {
    if (rankId.empty() || nodeKey.empty()) {
        return ll::makeStringError("rankId and nodeKey must not be empty");
    }

    std::string const                        rankStr{rankId};
    std::string const                        keyStr{nodeKey};
    std::unordered_map<std::string, RankDef> nextRanks;
    {
        std::shared_lock lock{mMutex};
        auto const       it = mRanks.find(rankStr);
        if (it == mRanks.end()) {
            return ll::makeStringError("rank '" + rankStr + "' does not exist");
        }
        if (!it->second.nodes.contains(keyStr)) {
            return ll::makeStringError("node '" + keyStr + "' not found in rank '" + rankStr + "'");
        }
        nextRanks = mRanks;
        nextRanks.at(rankStr).nodes.erase(keyStr);
    }

    std::string saveErr;
    if (!saveRanksFileAtomic(mRanksPath, nextRanks, saveErr)) {
        return ll::makeStringError("failed to save ranks.json: " + saveErr);
    }

    {
        std::unique_lock lock{mMutex};
        mRanks = std::move(nextRanks);
        mActiveCache.clear();
        mLoggedTypeMismatches.clear();
        ++mCacheEpoch;
    }

    publishEvents({PendingEvent{"", RankChangeAction::Reloaded}});
    return {};
}

ll::Expected<> RankService::setRankCondition(std::string_view rankId, ConditionNode condition) {
    if (rankId.empty()) {
        return ll::makeStringError("rankId must not be empty");
    }

    std::string const                        rankStr{rankId};
    std::unordered_map<std::string, RankDef> nextRanks;
    {
        std::shared_lock lock{mMutex};
        if (!mRanks.contains(rankStr)) {
            return ll::makeStringError("rank '" + rankStr + "' does not exist");
        }
        nextRanks                         = mRanks;
        nextRanks.at(rankStr).condition   = std::move(condition);
    }

    std::string saveErr;
    if (!saveRanksFileAtomic(mRanksPath, nextRanks, saveErr)) {
        return ll::makeStringError("failed to save ranks.json: " + saveErr);
    }

    {
        std::unique_lock lock{mMutex};
        mRanks = std::move(nextRanks);
        rebuildPlaytimeThresholdsLocked();
        mActiveCache.clear();
        mLoggedTypeMismatches.clear();
        ++mCacheEpoch;
    }

    publishEvents({PendingEvent{"", RankChangeAction::Reloaded}});
    return {};
}

ll::Expected<> RankService::assignRank(std::string_view xuid, std::string_view rankId, std::string_view assignedBy) {
    if (xuid.empty() || rankId.empty()) {
        return ll::makeStringError("xuid and rankId must not be empty");
    }

    {
        std::shared_lock lock{mMutex};
        if (!mRanks.contains(std::string{rankId})) {
            return ll::makeStringError("rank '" + std::string{rankId} + "' does not exist");
        }
    }

    int64_t const now = nowEpochSeconds();
    if (auto res = mRepo.upsertAssignment(xuid, rankId, assignedBy, now); !res) {
        return ll::forwardError(res.error());
    }

    std::string const xuidStr{xuid};
    {
        std::unique_lock lock{mMutex};
        mAssignmentsByXuid[xuidStr].insert(std::string{rankId});
        mActiveCache.erase(xuidStr);
        ++mPlayerEpoch[xuidStr];
    }

    publishEvents({PendingEvent{xuidStr, RankChangeAction::Assigned}});
    return {};
}

ll::Expected<> RankService::revokeRank(std::string_view xuid, std::string_view rankId) {
    if (xuid.empty() || rankId.empty()) {
        return ll::makeStringError("xuid and rankId must not be empty");
    }

    if (auto res = mRepo.deleteAssignment(xuid, rankId); !res) {
        return ll::forwardError(res.error());
    }

    std::string const xuidStr{xuid};
    std::string const rankStr{rankId};
    {
        std::unique_lock lock{mMutex};
        if (auto it = mAssignmentsByXuid.find(xuidStr); it != mAssignmentsByXuid.end()) {
            it->second.erase(rankStr);
            if (it->second.empty()) {
                mAssignmentsByXuid.erase(it);
            }
        }
        mActiveCache.erase(xuidStr);
        ++mPlayerEpoch[xuidStr];
    }

    publishEvents({PendingEvent{xuidStr, RankChangeAction::Revoked}});
    return {};
}

ll::Expected<> RankService::deleteRank(std::string_view rankId) {
    if (rankId.empty()) {
        return ll::makeStringError("rankId must not be empty");
    }

    std::string const                        rankStr{rankId};
    std::unordered_map<std::string, RankDef> nextRanks;
    {
        std::shared_lock lock{mMutex};
        if (!mRanks.contains(rankStr)) {
            return ll::makeStringError("rank '" + rankStr + "' does not exist");
        }
        nextRanks = mRanks;
        nextRanks.erase(rankStr);
    }

    std::string saveErr;
    if (!saveRanksFileAtomic(mRanksPath, nextRanks, saveErr)) {
        return ll::makeStringError("failed to save ranks.json: " + saveErr);
    }

    if (auto res = mRepo.deleteAssignmentsByRankId(rankStr); !res) {
        return ll::forwardError(res.error());
    }

    {
        std::unique_lock lock{mMutex};
        mRanks = std::move(nextRanks);
        rebuildPlaytimeThresholdsLocked();
        for (auto it = mAssignmentsByXuid.begin(); it != mAssignmentsByXuid.end();) {
            it->second.erase(rankStr);
            if (it->second.empty()) {
                it = mAssignmentsByXuid.erase(it);
                continue;
            }
            ++it;
        }
        mActiveCache.clear();
        mLoggedTypeMismatches.clear();
        ++mCacheEpoch;
    }

    publishEvents({PendingEvent{"", RankChangeAction::Deleted}});
    return {};
}

std::optional<RankDef> RankService::getRankSnapshot(std::string_view rankId) const {
    std::shared_lock lock{mMutex};
    if (auto it = mRanks.find(std::string{rankId}); it != mRanks.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<RankDef> RankService::listRanks() const {
    std::shared_lock     lock{mMutex};
    std::vector<RankDef> out;
    out.reserve(mRanks.size());
    for (auto const& [_, def] : mRanks) {
        out.push_back(def);
    }
    std::sort(out.begin(), out.end(), [](RankDef const& lhs, RankDef const& rhs) {
        if (lhs.power != rhs.power) {
            return lhs.power > rhs.power;
        }
        return lhs.id < rhs.id;
    });
    return out;
}

std::vector<std::string> RankService::getAssignedRankIds(std::string_view xuid) const {
    std::shared_lock         lock{mMutex};
    std::vector<std::string> out;
    if (auto it = mAssignmentsByXuid.find(std::string{xuid}); it != mAssignmentsByXuid.end()) {
        out.reserve(it->second.size());
        for (auto const& rankId : it->second) {
            out.push_back(rankId);
        }
        std::sort(out.begin(), out.end());
    }
    return out;
}

std::vector<KnownNodeEntry> RankService::getKnownNodes() const {
    std::shared_lock            lock{mMutex};
    std::vector<KnownNodeEntry> out;
    out.reserve(mKnownNodes.size());
    for (auto const& [_, entry] : mKnownNodes) {
        out.push_back(entry);
    }
    return out;
}

ll::Expected<size_t> RankService::exportKnownNodes(std::filesystem::path const& outPath) const {
    auto const nodes = getKnownNodes();
    try {
        std::error_code ec;
        if (outPath.has_parent_path()) {
            std::filesystem::create_directories(outPath.parent_path(), ec);
            if (ec) {
                return ll::makeStringError("failed to create directory: " + ec.message());
            }
        }

        std::ostringstream oss;
        oss << "# SKS-Ranks Known Nodes Export\n";
        oss << "# Format: <node> | <type> | <default> | <owner>\n\n";
        for (auto const& entry : nodes) {
            oss << entry.node << " | " << nodeTypeToString(entry.type) << " | " << entry.defaultValue << " | "
                << entry.ownerMod << "\n";
        }
        std::string const content = oss.str();

        auto const tmpSuffix =
            ".tmp." + std::to_string(gNodesExportTempCounter.fetch_add(1, std::memory_order_relaxed));
        auto const tmpPath = std::filesystem::path{outPath.native() + std::wstring{tmpSuffix.begin(), tmpSuffix.end()}};

        {
            std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                return ll::makeStringError("failed to open temporary file for writing");
            }
            ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
            ofs.flush();
            if (!ofs.good()) {
                ofs.close();
                std::filesystem::remove(tmpPath, ec);
                return ll::makeStringError("failed to write known_nodes.txt");
            }
        }

        if (!MoveFileExW(tmpPath.c_str(), outPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DWORD const err = GetLastError();
            std::filesystem::remove(tmpPath, ec);
            return ll::makeStringError("failed to replace known_nodes.txt (Win32 error " + std::to_string(err) + ")");
        }

        return nodes.size();
    } catch (std::exception const& e) {
        return ll::makeStringError(e.what());
    } catch (...) {
        return ll::makeStringError("unknown error while exporting known_nodes.txt");
    }
}

std::vector<std::string> RankService::getActiveRankIds(std::string_view xuid) const {
    if (xuid.empty()) {
        return {};
    }
    auto const               ctx = buildEvalContext(xuid);
    std::vector<RankDef>     copies;
    auto const               active = getActiveRanksSnapshot(xuid, ctx, copies);
    std::vector<std::string> ids;
    ids.reserve(active.size());
    for (auto const* rank : active) {
        if (rank != nullptr) {
            ids.push_back(rank->id);
        }
    }
    return ids;
}

int64_t RankService::getPlaytimeSeconds(std::string_view xuid) const {
    std::shared_lock lock{mMutex};
    auto const       it = mPlaytimeSecondsByXuid.find(std::string{xuid});
    return it != mPlaytimeSecondsByXuid.end() ? it->second : 0;
}

bool RankService::hasConditionEvaluator(std::string_view typeName) const {
    try {
        auto normalized = normalizeCustomConditionType(typeName);
        if (!normalized.has_value()) {
            return false;
        }
        std::shared_lock lock{mMutex};
        return mCustomEvaluators.contains(*normalized);
    } catch (...) {
        return false;
    }
}

std::optional<std::string> RankService::getNodeFormatted(std::string_view xuid, std::string_view node) const {
    try {
        if (xuid.empty() || node.empty()) {
            return std::nullopt;
        }
        auto const           ctx = buildEvalContext(xuid);
        std::vector<RankDef> copies;
        auto const           active = getActiveRanksSnapshot(xuid, ctx, copies);
        for (auto const* rank : active) {
            if (rank == nullptr) {
                continue;
            }
            if (auto match = matchNodeInRank(*rank, node); match && match->value != nullptr) {
                return formatNodeValue(*match->value);
            }
        }
        return std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}

void RankService::publishEvents(std::vector<PendingEvent> const& events) {
    if (events.empty()) {
        return;
    }
    auto& bus = ll::event::EventBus::getInstance();
    for (auto const& ev : events) {
        try {
            RankChangedEvent eventObj{ev.xuid, ev.action};
            bus.publish(eventObj);
        } catch (...) {}
    }
}

} // namespace sks::ranks
