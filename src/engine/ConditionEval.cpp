#include "engine/ConditionEval.h"

#include <optional>

namespace sks::ranks {

namespace {

std::optional<bool> evalImpl(
    ConditionNode const&         node,
    EvalContext const&           ctx,
    CustomConditionEvalFn const& customEval,
    size_t                       depth,
    size_t                       maxDepth
) noexcept {
    if (depth > maxDepth) {
        return std::nullopt;
    }

    switch (node.type) {
    case ConditionType::None:
        return false;

    case ConditionType::AlwaysActive:
        return true;

    case ConditionType::Op:
        return ctx.isOnline && ctx.isOp;

    case ConditionType::Playtime:
        return ctx.playtimeSeconds >= node.minSeconds;

    case ConditionType::Dimension:
        return ctx.isOnline && ctx.dimId.has_value() && (*ctx.dimId == node.dimId);

    case ConditionType::Custom: {
        if (!customEval || node.customType.empty()) {
            return false;
        }
        std::string_view const params =
            node.customParamsJson.empty() ? std::string_view{"{}"} : std::string_view{node.customParamsJson};
        try {
            return customEval(node.customType, params);
        } catch (...) {
            return false;
        }
    }

    case ConditionType::Not: {
        // Propagate depth/invalid failure as nullopt so outer Not nodes never invert overflow into true.
        if (depth >= maxDepth || !node.child) {
            return std::nullopt;
        }
        auto const inner = evalImpl(*node.child, ctx, customEval, depth + 1, maxDepth);
        if (!inner.has_value()) {
            return std::nullopt;
        }
        return !*inner;
    }

    case ConditionType::And:
        if (depth >= maxDepth || node.children.empty()) {
            return std::nullopt;
        }
        for (auto const& child : node.children) {
            auto const inner = evalImpl(child, ctx, customEval, depth + 1, maxDepth);
            if (!inner.has_value()) {
                return std::nullopt;
            }
            if (!*inner) {
                return false;
            }
        }
        return true;

    case ConditionType::Or:
        if (depth >= maxDepth || node.children.empty()) {
            return std::nullopt;
        }
        for (auto const& child : node.children) {
            auto const inner = evalImpl(child, ctx, customEval, depth + 1, maxDepth);
            if (!inner.has_value()) {
                return std::nullopt;
            }
            if (*inner) {
                return true;
            }
        }
        return false;
    }

    return std::nullopt;
}

void collectThresholdsImpl(
    ConditionNode const&  node,
    std::vector<int64_t>& outThresholds,
    size_t                depth,
    size_t                maxDepth
) {
    if (depth > maxDepth) {
        return;
    }

    switch (node.type) {
    case ConditionType::Playtime:
        outThresholds.push_back(node.minSeconds);
        return;

    case ConditionType::Not:
        if (depth < maxDepth && node.child) {
            collectThresholdsImpl(*node.child, outThresholds, depth + 1, maxDepth);
        }
        return;

    case ConditionType::And:
    case ConditionType::Or:
        if (depth < maxDepth) {
            for (auto const& child : node.children) {
                collectThresholdsImpl(child, outThresholds, depth + 1, maxDepth);
            }
        }
        return;

    case ConditionType::None:
    case ConditionType::AlwaysActive:
    case ConditionType::Op:
    case ConditionType::Dimension:
    case ConditionType::Custom:
        return;
    }
}

void collectCustomTypesImpl(
    ConditionNode const&      node,
    std::vector<std::string>& outTypes,
    size_t                    depth,
    size_t                    maxDepth
) {
    if (depth > maxDepth) {
        return;
    }

    switch (node.type) {
    case ConditionType::Custom:
        if (!node.customType.empty()) {
            outTypes.push_back(node.customType);
        }
        return;

    case ConditionType::Not:
        if (depth < maxDepth && node.child) {
            collectCustomTypesImpl(*node.child, outTypes, depth + 1, maxDepth);
        }
        return;

    case ConditionType::And:
    case ConditionType::Or:
        if (depth < maxDepth) {
            for (auto const& child : node.children) {
                collectCustomTypesImpl(child, outTypes, depth + 1, maxDepth);
            }
        }
        return;

    case ConditionType::None:
    case ConditionType::AlwaysActive:
    case ConditionType::Op:
    case ConditionType::Playtime:
    case ConditionType::Dimension:
        return;
    }
}

} // namespace

bool evaluateCondition(
    ConditionNode const&         node,
    EvalContext const&           ctx,
    CustomConditionEvalFn const& customEval,
    size_t                       maxDepth
) noexcept {
    if (maxDepth == 0) {
        return false;
    }
    return evalImpl(node, ctx, customEval, 1, maxDepth).value_or(false);
}

void collectPlaytimeThresholds(ConditionNode const& node, std::vector<int64_t>& outThresholds, size_t maxDepth) {
    if (maxDepth == 0) {
        return;
    }
    collectThresholdsImpl(node, outThresholds, 1, maxDepth);
}

void collectCustomConditionTypes(ConditionNode const& node, std::vector<std::string>& outTypes, size_t maxDepth) {
    if (maxDepth == 0) {
        return;
    }
    collectCustomTypesImpl(node, outTypes, 1, maxDepth);
}

} // namespace sks::ranks
