#pragma once

#include "model/RankModels.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sks::ranks {

[[nodiscard]] bool evaluateCondition(
    ConditionNode const& node,
    EvalContext const&   ctx,
    size_t               maxDepth = kMaxConditionDepth
) noexcept;

void collectPlaytimeThresholds(
    ConditionNode const&  node,
    std::vector<int64_t>& outThresholds,
    size_t                maxDepth = kMaxConditionDepth
);

} // namespace sks::ranks
