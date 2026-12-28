#pragma once

#include "sks/ranks/RankTypes.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace sks::ranks {

constexpr size_t kMaxConditionDepth = 16;

using NodeValue = std::variant<bool, int32_t, std::string>;

enum class ConditionType : uint8_t {
    None = 0,
    AlwaysActive,
    Op,
    Playtime,
    Dimension,
    InTeam,
    TeamType,
    Not,
    And,
    Or,
};

// ServerTeam cannot be joined by players, so it is intentionally excluded from condition evaluation.
enum class EvalTeamType : uint8_t {
    None = 0,
    Player,
    Party,
};

struct ConditionNode {
    ConditionType                  type       = ConditionType::None;
    int64_t                        minSeconds = 0;
    int32_t                        dimId      = 0;
    EvalTeamType                   teamType   = EvalTeamType::Player;
    std::shared_ptr<ConditionNode> child;
    std::vector<ConditionNode>     children;
};

struct RankDef {
    std::string                               id;
    std::string                               name;
    int32_t                                   power = 0;
    ConditionNode                             condition;
    std::unordered_map<std::string, NodeValue> nodes;
};

struct EvalContext {
    bool                   isOnline        = false;
    bool                   isOp            = false;
    int64_t                playtimeSeconds = 0;
    std::optional<int32_t> dimId;
    bool                   inPartyTeam    = false;
    EvalTeamType           activeTeamType = EvalTeamType::None;
};

struct RankAssignment {
    std::string xuid;
    std::string rankId;
    std::string assignedBy;
    int64_t     assignedAt = 0;
};

struct PlaytimeRecord {
    std::string xuid;
    int64_t     totalSeconds = 0;
    int64_t     updatedAt    = 0;
};

struct LoadedRankData {
    std::vector<RankAssignment> assignments;
    std::vector<PlaytimeRecord> playtimes;
};

struct KnownNodeEntry {
    std::string node;
    NodeType    type = NodeType::Bool;
    std::string defaultValue;
    std::string ownerMod;
};

} // namespace sks::ranks
