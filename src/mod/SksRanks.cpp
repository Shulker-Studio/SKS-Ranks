#include "mod/SksRanks.h"

#include "event/RankChangedEventEmitter.h"
#include "service/RankService.h"
#include "sks/core/Core.h"
#include "sks/core/CoreReloadEvent.h"
#include "sks/core/DbService.h"

#include "ll/api/coro/CoroTask.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerChangePermEvent.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/world/actor/player/Player.h"

#include <chrono>

namespace sks::ranks {

namespace {

constexpr std::string_view kModName = "SKS-Ranks";

} // namespace

SksRanks& SksRanks::getInstance() {
    static SksRanks instance;
    return instance;
}

SksRanks::SksRanks() : mSelf(*ll::mod::NativeMod::current()) {}

SksRanks::~SksRanks() = default;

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

    auto& bus = ll::event::EventBus::getInstance();

    mCoreReloadListener = bus.emplaceListener<sks::core::CoreReloadEvent>(
        [this, &logger](sks::core::CoreReloadEvent&) {
            auto const configPath = getSelf().getConfigDir() / "config.json";
            static_cast<void>(mConfig.reload(configPath, logger));
            static_cast<void>(mConfig.loadLang(getSelf().getLangDir(), logger));
            if (mRankService) {
                static_cast<void>(mRankService->reloadRanks());
            }
            startPlaytimeFlushCoro();
            logger.info("Reloaded SKS-Ranks configuration, language files, and ranks.");
        }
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

    startPlaytimeFlushCoro();
    return true;
}

bool SksRanks::disable() {
    getSelf().getLogger().debug("Disabling...");

    stopPlaytimeFlushCoro();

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

    if (mRankService) {
        mRankService->shutdown();
        mRankService.reset();
    }

    sks::core::db().cancelByOwner(kModName);
    return true;
}

} // namespace sks::ranks

LL_REGISTER_MOD(sks::ranks::SksRanks, sks::ranks::SksRanks::getInstance());
