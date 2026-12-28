#pragma once

#include "engine/ConditionEval.h"
#include "model/RankModels.h"
#include "sks/ranks/RankTypes.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sks::ranks {

using TypeMismatchCallback = std::function<void(
    std::string_view rankId,
    std::string_view matchedKey,
    std::string_view requestedNode,
    NodeType         expectedType,
    NodeType         actualType
)>;

struct NodeMatch {
    std::string_view matchedKey;
    NodeValue const* value = nullptr;
};

[[nodiscard]] NodeType    getNodeValueType(NodeValue const& value) noexcept;
[[nodiscard]] char const* nodeTypeToString(NodeType type) noexcept;

[[nodiscard]] std::vector<RankDef const*> collectActiveRanks(
    std::unordered_map<std::string, RankDef> const& allRanks,
    std::unordered_set<std::string> const&          assignedRankIds,
    EvalContext const&                              ctx,
    CustomConditionEvalFn const&                    customEval = {}
);

[[nodiscard]] std::optional<NodeMatch> matchNodeInRank(RankDef const& rank, std::string_view requestedNode);

[[nodiscard]] std::optional<bool> resolveBool(
    std::vector<RankDef const*> const& activeRanks,
    std::string_view                   node,
    TypeMismatchCallback const&        onMismatch = {}
);

[[nodiscard]] std::optional<int32_t> resolveInt(
    std::vector<RankDef const*> const& activeRanks,
    std::string_view                   node,
    TypeMismatchCallback const&        onMismatch = {}
);

[[nodiscard]] std::optional<std::string> resolveString(
    std::vector<RankDef const*> const& activeRanks,
    std::string_view                   node,
    TypeMismatchCallback const&        onMismatch = {}
);

[[nodiscard]] std::string resolvePrimaryRank(std::vector<RankDef const*> const& activeRanks);

} // namespace sks::ranks
