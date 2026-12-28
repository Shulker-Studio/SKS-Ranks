#include "service/ExternalBridges.h"

#include "service/RankService.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/service/ServiceManager.h"

#if SKS_RANKS_HAS_TEAMS_API
#include "sks/teams/ITeamService.h"
#include "sks/teams/TeamChangedEvent.h"
#include "sks/teams/TeamTypes.h"
#endif

#if SKS_RANKS_HAS_ESSENTIALS_API
#include "sks/essentials/IEssentialsService.h"
#endif

#include <type_traits>

namespace sks::ranks {

void ExternalBridges::subscribe(std::weak_ptr<RankService> rankService) {
    unsubscribe();

#if SKS_RANKS_HAS_TEAMS_API
    try {
        auto teamSub = ll::service::ServiceManager::getInstance().subscribeService<sks::teams::ITeamService>(
            [this, rankService](std::shared_ptr<sks::teams::ITeamService> const& service) {
                std::shared_ptr<sks::teams::ITeamService> oldService;
                {
                    std::lock_guard lock{mMutex};
                    oldService   = std::move(mTeamService);
                    mTeamService = service;
                }
                oldService.reset();
                if (auto svc = rankService.lock()) {
                    svc->invalidateAll();
                }
            }
        );

        auto teamChanged = ll::event::EventBus::getInstance().emplaceListener<sks::teams::TeamChangedEvent>(
            [rankService](sks::teams::TeamChangedEvent& ev) {
                auto svc = rankService.lock();
                if (!svc) {
                    return;
                }
                if (ev.action() == sks::teams::TeamChangeAction::Disbanded
                    || ev.action() == sks::teams::TeamChangeAction::PropertyChanged || ev.xuid().empty()) {
                    svc->invalidateAll();
                    return;
                }
                svc->invalidatePlayer(ev.xuid());
            }
        );

        std::lock_guard lock{mMutex};
        mTeamServiceSub      = std::move(teamSub);
        mTeamChangedListener = std::move(teamChanged);
    } catch (...) {}
#else
    static_cast<void>(rankService);
#endif

#if SKS_RANKS_HAS_ESSENTIALS_API
    try {
        auto essSub = ll::service::ServiceManager::getInstance().subscribeService<sks::essentials::IEssentialsService>(
            [this](std::shared_ptr<sks::essentials::IEssentialsService> const& service) {
                std::shared_ptr<sks::essentials::IEssentialsService> oldService;
                {
                    std::lock_guard lock{mMutex};
                    oldService         = std::move(mEssentialsService);
                    mEssentialsService = service;
                }
                oldService.reset();
            }
        );

        std::lock_guard lock{mMutex};
        mEssentialsServiceSub = std::move(essSub);
    } catch (...) {}
#endif
}

void ExternalBridges::unsubscribe() {
    ll::event::ListenerPtr teamSub;
    ll::event::ListenerPtr teamChanged;
    ll::event::ListenerPtr essSub;
#if SKS_RANKS_HAS_TEAMS_API
    std::shared_ptr<sks::teams::ITeamService> oldTeamService;
#endif
#if SKS_RANKS_HAS_ESSENTIALS_API
    std::shared_ptr<sks::essentials::IEssentialsService> oldEssService;
#endif

    {
        std::lock_guard lock{mMutex};
        teamSub     = std::move(mTeamServiceSub);
        teamChanged = std::move(mTeamChangedListener);
        essSub      = std::move(mEssentialsServiceSub);
#if SKS_RANKS_HAS_TEAMS_API
        oldTeamService = std::move(mTeamService);
#endif
#if SKS_RANKS_HAS_ESSENTIALS_API
        oldEssService = std::move(mEssentialsService);
#endif
    }

#if SKS_RANKS_HAS_TEAMS_API
    oldTeamService.reset();
#endif
#if SKS_RANKS_HAS_ESSENTIALS_API
    oldEssService.reset();
#endif

    auto& bus = ll::event::EventBus::getInstance();
    if (teamChanged) {
        try {
            bus.removeListener(teamChanged);
        } catch (...) {}
    }
    if (teamSub) {
        try {
            bus.removeListener(teamSub);
        } catch (...) {}
    }
    if (essSub) {
        try {
            bus.removeListener(essSub);
        } catch (...) {}
    }
}

std::pair<bool, EvalTeamType> ExternalBridges::getTeamEvalContext(std::string_view xuid) const {
#if SKS_RANKS_HAS_TEAMS_API
    if (xuid.empty()) {
        return {false, EvalTeamType::None};
    }
    std::shared_ptr<sks::teams::ITeamService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mTeamService;
    }
    if (!svc) {
        return {false, EvalTeamType::None};
    }
    try {
        auto const teamId = svc->getPlayerTeamId(xuid);
        if (teamId.empty()) {
            return {false, EvalTeamType::None};
        }
        auto const teamType = svc->getTeamType(teamId);
        if (teamType == sks::teams::TeamType::Party) {
            return {true, EvalTeamType::Party};
        }
        if (teamType == sks::teams::TeamType::Player) {
            return {false, EvalTeamType::Player};
        }
        return {false, EvalTeamType::None};
    } catch (...) {
        return {false, EvalTeamType::None};
    }
#else
    static_cast<void>(xuid);
    return {false, EvalTeamType::None};
#endif
}

std::string ExternalBridges::formatTeamTag(std::string_view xuid) const {
#if SKS_RANKS_HAS_TEAMS_API
    if (xuid.empty()) {
        return {};
    }
    std::shared_ptr<sks::teams::ITeamService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mTeamService;
    }
    if (!svc) {
        return {};
    }
    try {
        auto const teamId = svc->getPlayerTeamId(xuid);
        if (teamId.empty() || svc->getTeamType(teamId) != sks::teams::TeamType::Party) {
            return {};
        }
        auto const displayName = svc->getTeamDisplayName(teamId);
        if (displayName.empty()) {
            return {};
        }
        auto const color = svc->getTeamColor(teamId);
        std::string tag;
        tag.reserve(color.size() + displayName.size() + 16);
        tag.append("§8[");
        tag.append(color);
        tag.append(displayName);
        tag.append("§8]§r ");
        return tag;
    } catch (...) {
        return {};
    }
#else
    static_cast<void>(xuid);
    return {};
#endif
}

std::optional<std::string> ExternalBridges::getPlayerNick(std::string_view xuid) const {
#if SKS_RANKS_HAS_ESSENTIALS_API
    if (xuid.empty()) {
        return std::nullopt;
    }
    std::shared_ptr<sks::essentials::IEssentialsService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mEssentialsService;
    }
    if (!svc) {
        return std::nullopt;
    }
    try {
        auto nick = svc->getPlayerNick(xuid);
        using Ret = std::decay_t<decltype(nick)>;
        if constexpr (std::is_same_v<Ret, std::optional<std::string>>) {
            if (nick.has_value() && !nick->empty()) {
                return nick;
            }
            return std::nullopt;
        } else {
            if (!nick.empty()) {
                return nick;
            }
            return std::nullopt;
        }
    } catch (...) {
        return std::nullopt;
    }
#else
    static_cast<void>(xuid);
    return std::nullopt;
#endif
}

} // namespace sks::ranks
