#pragma once

#include "model/RankModels.h"

#include "ll/api/event/ListenerBase.h"

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#if __has_include("sks/teams/ITeamService.h") && __has_include("sks/teams/TeamChangedEvent.h")
#define SKS_RANKS_HAS_TEAMS_API 1
namespace sks::teams {
class ITeamService;
}
#else
#define SKS_RANKS_HAS_TEAMS_API 0
#endif

#if __has_include("sks/essentials/IEssentialsService.h")
#define SKS_RANKS_HAS_ESSENTIALS_API 1
namespace sks::essentials {
class IEssentialsService;
}
#else
#define SKS_RANKS_HAS_ESSENTIALS_API 0
#endif

namespace sks::ranks {

class RankService;

class ExternalBridges {
public:
    ExternalBridges()  = default;
    ~ExternalBridges() = default;

    ExternalBridges(ExternalBridges const&)            = delete;
    ExternalBridges(ExternalBridges&&)                 = delete;
    ExternalBridges& operator=(ExternalBridges const&) = delete;
    ExternalBridges& operator=(ExternalBridges&&)      = delete;

    void subscribe(std::weak_ptr<RankService> rankService);
    void unsubscribe();

    [[nodiscard]] static constexpr bool isTeamsApiAvailable() noexcept { return SKS_RANKS_HAS_TEAMS_API != 0; }
    [[nodiscard]] static constexpr bool isEssentialsApiAvailable() noexcept {
        return SKS_RANKS_HAS_ESSENTIALS_API != 0;
    }

    [[nodiscard]] std::pair<bool, EvalTeamType> getTeamEvalContext(std::string_view xuid) const;
    [[nodiscard]] std::string                   formatTeamTag(std::string_view xuid) const;
    [[nodiscard]] std::optional<std::string>    getPlayerNick(std::string_view xuid) const;

private:
    mutable std::mutex     mMutex;
    ll::event::ListenerPtr mTeamServiceSub;
    ll::event::ListenerPtr mTeamChangedListener;
    ll::event::ListenerPtr mEssentialsServiceSub;
#if SKS_RANKS_HAS_TEAMS_API
    std::shared_ptr<sks::teams::ITeamService> mTeamService;
#endif
#if SKS_RANKS_HAS_ESSENTIALS_API
    std::shared_ptr<sks::essentials::IEssentialsService> mEssentialsService;
#endif
};

} // namespace sks::ranks
