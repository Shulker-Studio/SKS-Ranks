#pragma once

#include "sks/ranks/RankTypes.h"

#include "ll/api/service/Service.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace sks::ranks {

using ConditionEvalFn = std::function<bool(std::string_view playerXuid, std::string_view paramsJson)>;

class IRankService : public ll::service::ServiceImpl<IRankService, 1> {
public:
    using ConditionEvalFn = sks::ranks::ConditionEvalFn;

    ~IRankService() override = default;

    [[nodiscard]] virtual std::optional<bool>        getBool(std::string_view xuid, std::string_view node) const   = 0;
    [[nodiscard]] virtual std::optional<int32_t>     getInt(std::string_view xuid, std::string_view node) const    = 0;
    [[nodiscard]] virtual std::optional<std::string> getString(std::string_view xuid, std::string_view node) const = 0;

    [[nodiscard]] virtual bool        hasRank(std::string_view xuid, std::string_view rankId) const = 0;
    [[nodiscard]] virtual std::string getPrimaryRank(std::string_view xuid) const                   = 0;

    virtual void registerKnownNode(
        std::string_view node,
        NodeType         type,
        std::string_view defaultValue,
        std::string_view ownerMod
    ) = 0;

    // 自定义条件求值 IoC 扩展与外部状态缓存失效
    virtual bool registerConditionEvaluator(
        std::string_view ownerMod,
        std::string_view typeName,
        ConditionEvalFn  evaluator
    ) = 0;
    virtual void unregisterExtensionsByOwner(std::string_view ownerMod) = 0;
    virtual void invalidatePlayer(std::string_view xuid)                = 0;
    virtual void invalidateAll()                                        = 0;
};

} // namespace sks::ranks
