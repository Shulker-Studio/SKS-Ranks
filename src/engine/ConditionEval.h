#pragma once

#include "model/RankModels.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace sks::ranks {

using CustomConditionEvalFn = std::function<bool(std::string_view customType, std::string_view paramsJson)>;

[[nodiscard]] bool evaluateCondition(
    ConditionNode const&         node,
    EvalContext const&           ctx,
    CustomConditionEvalFn const& customEval = {},
    size_t                       maxDepth   = kMaxConditionDepth
) noexcept;

void collectPlaytimeThresholds(
    ConditionNode const&  node,
    std::vector<int64_t>& outThresholds,
    size_t                maxDepth = kMaxConditionDepth
);

void collectCustomConditionTypes(
    ConditionNode const&      node,
    std::vector<std::string>& outTypes,
    size_t                    maxDepth = kMaxConditionDepth
);

} // namespace sks::ranks
