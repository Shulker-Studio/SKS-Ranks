#pragma once

#include "sks/ranks/RankTypes.h"

#include "ll/api/service/Service.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sks::ranks {

class IRankService : public ll::service::ServiceImpl<IRankService, 1> {
public:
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
};

} // namespace sks::ranks
