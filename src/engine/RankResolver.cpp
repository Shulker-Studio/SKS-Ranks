#include "engine/RankResolver.h"

#include "engine/ConditionEval.h"

#include <algorithm>
#include <variant>

namespace sks::ranks {

namespace {

template <class T>
std::optional<T> resolveTyped(
    std::vector<RankDef const*> const& activeRanks,
    std::string_view                   node,
    NodeType                           expectedType,
    TypeMismatchCallback const&        onMismatch
) {
    if (node.empty()) {
        return std::nullopt;
    }

    for (auto const* rank : activeRanks) {
        if (rank == nullptr) {
            continue;
        }
        auto match = matchNodeInRank(*rank, node);
        if (!match || match->value == nullptr) {
            continue;
        }
        if (auto const* typed = std::get_if<T>(match->value)) {
            return *typed;
        }
        if (onMismatch) {
            onMismatch(rank->id, match->matchedKey, node, expectedType, getNodeValueType(*match->value));
        }
    }

    return std::nullopt;
}

} // namespace

NodeType getNodeValueType(NodeValue const& value) noexcept {
    if (std::holds_alternative<bool>(value)) {
        return NodeType::Bool;
    }
    if (std::holds_alternative<int32_t>(value)) {
        return NodeType::Int;
    }
    return NodeType::String;
}

char const* nodeTypeToString(NodeType type) noexcept {
    switch (type) {
    case NodeType::Bool:
        return "bool";
    case NodeType::Int:
        return "int";
    case NodeType::String:
        return "string";
    }
    return "unknown";
}

std::vector<RankDef const*> collectActiveRanks(
    std::unordered_map<std::string, RankDef> const& allRanks,
    std::unordered_set<std::string> const&          assignedRankIds,
    EvalContext const&                              ctx,
    CustomConditionEvalFn const&                    customEval
) {
    std::vector<RankDef const*> active;
    active.reserve(allRanks.size());

    // Iterate over defined ranks so orphan rank_id assignments are safely ignored.
    for (auto const& [rankId, rankDef] : allRanks) {
        if (assignedRankIds.contains(rankId) || evaluateCondition(rankDef.condition, ctx, customEval)) {
            active.push_back(&rankDef);
        }
    }

    std::sort(active.begin(), active.end(), [](RankDef const* lhs, RankDef const* rhs) {
        if (lhs->power != rhs->power) {
            return lhs->power > rhs->power;
        }
        return lhs->id < rhs->id;
    });

    return active;
}

std::optional<NodeMatch> matchNodeInRank(RankDef const& rank, std::string_view requestedNode) {
    if (requestedNode.empty() || rank.nodes.empty()) {
        return std::nullopt;
    }

    std::string lookup{requestedNode};
    if (auto it = rank.nodes.find(lookup); it != rank.nodes.end()) {
        return NodeMatch{it->first, &it->second};
    }

    // Check longest-prefix dot-delimited wildcards within the same rank before falling back to "*".
    size_t searchEnd = requestedNode.size();
    while (searchEnd > 0) {
        size_t const dotPos = requestedNode.rfind('.', searchEnd - 1);
        if (dotPos == std::string_view::npos) {
            break;
        }
        lookup.assign(requestedNode.substr(0, dotPos + 1));
        lookup.push_back('*');
        if (auto it = rank.nodes.find(lookup); it != rank.nodes.end()) {
            return NodeMatch{it->first, &it->second};
        }
        searchEnd = dotPos;
    }

    if (auto it = rank.nodes.find("*"); it != rank.nodes.end()) {
        return NodeMatch{it->first, &it->second};
    }

    return std::nullopt;
}

std::optional<bool> resolveBool(
    std::vector<RankDef const*> const& activeRanks,
    std::string_view                   node,
    TypeMismatchCallback const&        onMismatch
) {
    return resolveTyped<bool>(activeRanks, node, NodeType::Bool, onMismatch);
}

std::optional<int32_t> resolveInt(
    std::vector<RankDef const*> const& activeRanks,
    std::string_view                   node,
    TypeMismatchCallback const&        onMismatch
) {
    return resolveTyped<int32_t>(activeRanks, node, NodeType::Int, onMismatch);
}

std::optional<std::string> resolveString(
    std::vector<RankDef const*> const& activeRanks,
    std::string_view                   node,
    TypeMismatchCallback const&        onMismatch
) {
    return resolveTyped<std::string>(activeRanks, node, NodeType::String, onMismatch);
}

std::string resolvePrimaryRank(std::vector<RankDef const*> const& activeRanks) {
    if (activeRanks.empty() || activeRanks.front() == nullptr) {
        return {};
    }
    return activeRanks.front()->id;
}

} // namespace sks::ranks
