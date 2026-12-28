#pragma once

#include "ll/api/event/ListenerBase.h"

#include <string_view>

class CommandOrigin;

namespace sks::ranks {

class RankService;
class RanksConfigManager;

class CommandPermAdapter {
public:
    CommandPermAdapter(RanksConfigManager const& config, RankService const& rankService);
    ~CommandPermAdapter();

    CommandPermAdapter(CommandPermAdapter const&)            = delete;
    CommandPermAdapter(CommandPermAdapter&&)                 = delete;
    CommandPermAdapter& operator=(CommandPermAdapter const&) = delete;
    CommandPermAdapter& operator=(CommandPermAdapter&&)      = delete;

    // Layer 1: zero-hook permission check used by SKS commands.
    [[nodiscard]] bool checkSksCommandPermission(
        CommandOrigin const& origin,
        std::string_view     node,
        bool                 defaultOpOnly = true
    ) const;

    // Layer 2: optional vanilla/third-party command hook (default OFF in RanksConfig).
    void syncWithConfig();
    void disable();

private:
    RanksConfigManager const& mConfig;
    RankService const&        mRankService;
    ll::event::ListenerPtr    mExecCmdListener;
};

} // namespace sks::ranks
