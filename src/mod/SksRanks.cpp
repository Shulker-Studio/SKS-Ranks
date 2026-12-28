#include "mod/SksRanks.h"

#include "chat/ChatFormatter.h"
#include "command/RankCommand.h"
#include "event/RankChangedEventEmitter.h"
#include "permission/CommandPermAdapter.h"
#include "service/ExternalBridges.h"
#include "service/RankService.h"
#include "sks/core/Core.h"
#include "sks/core/CoreReloadEvent.h"
#include "sks/core/DbService.h"
#include "sks/core/Types.h"
#include "sks/core/UiHubService.h"
#include "ui/RankForms.h"

#include "ll/api/coro/CoroTask.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerChangePermEvent.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/service/ServiceManager.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <string_view>

namespace sks::ranks {

namespace {

constexpr std::string_view kModName   = "SKS-Ranks";
constexpr std::string_view kHubItemId = "ranks.main";

} // namespace

SksRanks& SksRanks::getInstance() {
    static SksRanks instance;
    return instance;
}

SksRanks::SksRanks() : mSelf(*ll::mod::NativeMod::current()) {}

SksRanks::~SksRanks() = default;

void SksRanks::registerHubEntry() {
    sks::core::HubEntry entry{};
    entry.ownerMod = std::string{kModName};
    entry.id       = std::string{kHubItemId};
    entry.labelKey = mConfig.translate("ranks.hub.entry");
    entry.order    = 20;
    entry.onClick  = [](std::string_view playerXuid) {
        auto level = ll::service::getLevel();
        if (!level) {
            return;
        }
        auto* player = level->findPlayer([playerXuid](Player const& candidate) {
            return !candidate.isSimulated() && candidate.getXuid() == playerXuid;
        });
        if (player != nullptr) {
            openRankMainMenu(*player);
        }
    };
    static_cast<void>(sks::core::uiHub().registerEntry(std::move(entry)));
}

void SksRanks::startPlaytimeFlushCoro() {
    stopPlaytimeFlushCoro();

    mStopPlaytime = std::make_shared<std::atomic_bool>(false);
    mPlaytimeCv   = std::make_shared<ll::coro::ConditionVariable>();

    std::weak_ptr<RankService> weakService = mRankService;
    auto                       stopFlag    = mStopPlaytime;
    auto                       cv          = mPlaytimeCv;
    auto const                 intervalSec = std::max(1, mConfig.get().playtimeFlushIntervalSec);

    [](std::weak_ptr<RankService>                  weakSvc,
       std::shared_ptr<std::atomic_bool>           stop,
       std::shared_ptr<ll::coro::ConditionVariable> cond,
       int                                         intervalSeconds) -> ll::coro::CoroTask<> {
        while (!stop->load(std::memory_order_acquire)) {
            co_await cond->waitFor(
                std::chrono::seconds{intervalSeconds},
                [&stop] { return stop->load(std::memory_order_acquire); }
            );
            if (stop->load(std::memory_order_acquire)) {
                co_return;
            }
            if (auto svc = weakSvc.lock()) {
                svc->flushOnlinePlaytime(false);
            } else {
                co_return;
            }
        }
        co_return;
    }(std::move(weakService), std::move(stopFlag), std::move(cv), intervalSec)
        .launch(ll::thread::ServerThreadExecutor::getDefault());
}

void SksRanks::stopPlaytimeFlushCoro() {
    if (mStopPlaytime) {
        mStopPlaytime->store(true, std::memory_order_release);
    }
    if (mPlaytimeCv) {
        mPlaytimeCv->notifyAll(true);
    }
    mPlaytimeCv.reset();
    mStopPlaytime.reset();
}

bool SksRanks::reloadAll() {
    auto&      logger     = getSelf().getLogger();
    auto const configPath = getSelf().getConfigDir() / "config.json";
    bool const cfgOk      = mConfig.reload(configPath, logger);
    static_cast<void>(mConfig.loadLang(getSelf().getLangDir(), logger));

    bool ranksOk = true;
    if (mRankService) {
        if (auto res = mRankService->reloadRanks(); !res) {
            ranksOk = false;
        }
    }
    if (mCommandPermAdapter) {
        mCommandPermAdapter->syncWithConfig();
    }
    registerHubEntry();
    startPlaytimeFlushCoro();

    if (cfgOk && ranksOk) {
        logger.info("Reloaded SKS-Ranks configuration, language files, and ranks.");
        return true;
    }
    return false;
}

bool SksRanks::load() {
    auto& logger = getSelf().getLogger();
    logger.debug("Loading...");

    auto const configPath = getSelf().getConfigDir() / "config.json";
    if (!mConfig.load(configPath, logger)) {
        logger.error("Failed to initialize SKS-Ranks configuration.");
        return false;
    }

    static_cast<void>(mConfig.loadLang(getSelf().getLangDir(), logger));
    registerRankChangedEventEmitter();
    return true;
}

bool SksRanks::enable() {
    auto& logger = getSelf().getLogger();
    logger.debug("Enabling...");

    auto const ranksPath = getSelf().getConfigDir() / "ranks.json";
    mRankService         = std::make_shared<RankService>(ranksPath);
    if (auto res = mRankService->initialize(); !res) {
        logger.error("Failed to initialize RankService: {}", res.error().message());
        mRankService.reset();
        return false;
    }

    mExternalBridges = std::make_shared<ExternalBridges>();
    mExternalBridges->subscribe(mRankService);
    if (!ExternalBridges::isTeamsApiAvailable()) {
        logger.info("sks-teams-api header not present; team conditions and {team} tag disabled.");
    }
    if (!ExternalBridges::isEssentialsApiAvailable()) {
        logger.info("sks-essentials-api header not present; {nick} falls back to player real name.");
    }

    std::weak_ptr<ExternalBridges> weakBridges = mExternalBridges;
    mRankService->setTeamContextProvider([weakBridges](std::string_view xuid) -> std::pair<bool, EvalTeamType> {
        if (auto bridges = weakBridges.lock()) {
            return bridges->getTeamEvalContext(xuid);
        }
        return {false, EvalTeamType::None};
    });

    mChatFormatter = std::make_shared<ChatFormatter>(mConfig, *mRankService, *mExternalBridges);
    mChatFormatter->enable();

    mCommandPermAdapter = std::make_shared<CommandPermAdapter>(mConfig, *mRankService);
    mCommandPermAdapter->syncWithConfig();

    if (!ll::service::ServiceManager::getInstance().registerService(mRankService)) {
        logger.warn("Failed to register IRankService with ServiceManager.");
    }

    registerHubEntry();

    auto& bus = ll::event::EventBus::getInstance();

    mCoreReloadListener = bus.emplaceListener<sks::core::CoreReloadEvent>(
        [this](sks::core::CoreReloadEvent&) { static_cast<void>(reloadAll()); }
    );

    mPlayerJoinListener = bus.emplaceListener<ll::event::PlayerJoinEvent>(
        [this](ll::event::PlayerJoinEvent& ev) {
            auto& player = ev.self();
            if (player.isSimulated() || !mRankService) {
                return;
            }
            mRankService->onPlayerJoin(player.getXuid());
        },
        ll::event::EventPriority::Normal
    );

    mPlayerDisconnectListener = bus.emplaceListener<ll::event::PlayerDisconnectEvent>(
        [this](ll::event::PlayerDisconnectEvent& ev) {
            auto& player = ev.self();
            if (player.isSimulated() || !mRankService) {
                return;
            }
            mRankService->onPlayerDisconnect(player.getXuid());
        },
        ll::event::EventPriority::Normal
    );

    mPlayerPermListener = bus.emplaceListener<ll::event::PlayerChangePermEvent>(
        [this](ll::event::PlayerChangePermEvent& ev) {
            if (ev.isCancelled()) {
                return;
            }
            auto& player = ev.self();
            if (player.isSimulated() || !mRankService) {
                return;
            }
            mRankService->onPlayerPermChanged(player.getXuid());
        },
        ll::event::EventPriority::Lowest
    );

    registerRankCommands();
    startPlaytimeFlushCoro();
    return true;
}

bool SksRanks::disable() {
    getSelf().getLogger().debug("Disabling...");

    stopPlaytimeFlushCoro();

    if (mChatFormatter) {
        mChatFormatter->disable();
        mChatFormatter.reset();
    }
    if (mCommandPermAdapter) {
        mCommandPermAdapter->disable();
        mCommandPermAdapter.reset();
    }

    auto& bus = ll::event::EventBus::getInstance();
    if (mPlayerPermListener) {
        bus.removeListener(mPlayerPermListener);
        mPlayerPermListener.reset();
    }
    if (mPlayerDisconnectListener) {
        bus.removeListener(mPlayerDisconnectListener);
        mPlayerDisconnectListener.reset();
    }
    if (mPlayerJoinListener) {
        bus.removeListener(mPlayerJoinListener);
        mPlayerJoinListener.reset();
    }
    if (mCoreReloadListener) {
        bus.removeListener(mCoreReloadListener);
        mCoreReloadListener.reset();
    }

    if (mExternalBridges) {
        mExternalBridges->unsubscribe();
        mExternalBridges.reset();
    }

    ll::service::ServiceManager::getInstance().unregisterService(getSelf());
    sks::core::uiHub().unregisterByOwner(kModName);

    if (mRankService) {
        mRankService->shutdown();
        mRankService.reset();
    }

    sks::core::db().cancelByOwner(kModName);
    return true;
}

} // namespace sks::ranks

LL_REGISTER_MOD(sks::ranks::SksRanks, sks::ranks::SksRanks::getInstance());
