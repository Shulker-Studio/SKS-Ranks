#pragma once

#include "ll/api/event/ListenerBase.h"

namespace sks::ranks {

class ExternalBridges;
class RankService;
class RanksConfigManager;

class ChatFormatter {
public:
    ChatFormatter(
        RanksConfigManager const& config,
        RankService const&        rankService,
        ExternalBridges const&    bridges
    );
    ~ChatFormatter();

    ChatFormatter(ChatFormatter const&)            = delete;
    ChatFormatter(ChatFormatter&&)                 = delete;
    ChatFormatter& operator=(ChatFormatter const&) = delete;
    ChatFormatter& operator=(ChatFormatter&&)      = delete;

    void enable();
    void disable();

private:
    RanksConfigManager const& mConfig;
    RankService const&        mRankService;
    ExternalBridges const&    mBridges;
    ll::event::ListenerPtr    mChatListener;
};

} // namespace sks::ranks
