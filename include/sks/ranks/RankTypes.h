#pragma once

#include <cstdint>

namespace sks::ranks {

enum class NodeType : uint8_t {
    Bool   = 0,
    Int    = 1,
    String = 2,
};

enum class RankChangeAction : uint8_t {
    Assigned = 0,
    Revoked,
    Deleted,
    Reloaded,
    PlaytimeThreshold,
};

} // namespace sks::ranks
