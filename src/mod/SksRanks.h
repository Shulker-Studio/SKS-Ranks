#pragma once

#include "config/RanksConfig.h"

#include "ll/api/coro/ConditionVariable.h"
#include "ll/api/event/ListenerBase.h"
#include "ll/api/mod/NativeMod.h"

#include <atomic>
#include <memory>

namespace sks::ranks {

class RankService;

class SksRanks {
public:
    static SksRanks& getInstance();

    SksRanks();
    ~SksRanks();

    SksRanks(SksRanks const&)            = delete;
    SksRanks(SksRanks&&)                 = delete;
    SksRanks& operator=(SksRanks const&) = delete;
    SksRanks& operator=(SksRanks&&)      = delete;

    [[nodiscard]] ll::mod::NativeMod&         getSelf() const { return mSelf; }
    [[nodiscard]] RanksConfigManager&         config() noexcept { return mConfig; }
    [[nodiscard]] RanksConfigManager const&   config() const noexcept { return mConfig; }
    [[nodiscard]] std::shared_ptr<RankService> rankService() const noexcept { return mRankService; }

    /// @return True if the mod is loaded successfully.
    bool load();

    /// @return True if the mod is enabled successfully.
    bool enable();

    /// @return True if the mod is disabled successfully.
    bool disable();

private:
    void startPlaytimeFlushCoro();
    void stopPlaytimeFlushCoro();

    ll::mod::NativeMod&                        mSelf;
    RanksConfigManager                         mConfig;
    std::shared_ptr<RankService>               mRankService;
    ll::event::ListenerPtr                     mCoreReloadListener;
    ll::event::ListenerPtr                     mPlayerJoinListener;
    ll::event::ListenerPtr                     mPlayerDisconnectListener;
    ll::event::ListenerPtr                     mPlayerPermListener;
    std::shared_ptr<std::atomic_bool>          mStopPlaytime;
    std::shared_ptr<ll::coro::ConditionVariable> mPlaytimeCv;
};

} // namespace sks::ranks
