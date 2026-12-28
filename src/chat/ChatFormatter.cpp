#include "chat/ChatFormatter.h"

#include "chat/ChatFormatUtil.h"
#include "config/RanksConfig.h"
#include "mod/SksRanks.h"
#include "service/ExternalBridges.h"
#include "service/RankService.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerChatEvent.h"

#include "mc/network/packet/TextPacket.h"
#include "mc/world/actor/player/Player.h"

#include <string>

namespace sks::ranks {

ChatFormatter::ChatFormatter(
    RanksConfigManager const& config,
    RankService const&        rankService,
    ExternalBridges const&    bridges
)
: mConfig(config),
  mRankService(rankService),
  mBridges(bridges) {}

ChatFormatter::~ChatFormatter() { disable(); }

void ChatFormatter::enable() {
    if (mChatListener) {
        return;
    }

    auto& bus = ll::event::EventBus::getInstance();
    // Run at Lowest priority so SKS-Teams (/tc at High) and mute/filter plugins run first.
    mChatListener = bus.emplaceListener<ll::event::PlayerChatEvent>(
        [this](ll::event::PlayerChatEvent& ev) {
            if (ev.isCancelled()) {
                return;
            }
            if (!mConfig.get().enableChatFormat) {
                return;
            }
            auto& player = ev.self();
            if (player.isSimulated()) {
                return;
            }
            auto const xuid = player.getXuid();
            if (xuid.empty()) {
                return;
            }

            std::string const nameFormat = mRankService.getString(xuid, "sks.ranks.name_format").value_or("");
            std::string const prefix     = mRankService.getString(xuid, "sks.ranks.chat.prefix").value_or("");
            std::string const suffix     = mRankService.getString(xuid, "sks.ranks.chat.suffix").value_or("");
            std::string const playerName = player.getRealName();
            std::string const playerNick = mBridges.getPlayerNick(xuid).value_or(playerName);
            std::string const teamTag    = mBridges.formatTeamTag(xuid);

            std::string const line =
                composeChatLine(nameFormat, prefix, suffix, playerName, playerNick, teamTag, ev.message());

            ev.cancel();
            TextPacket::createRawMessage(line).sendToClients();
            SksRanks::getInstance().getSelf().getLogger().info("[Chat] {}", line);
        },
        ll::event::EventPriority::Lowest
    );
}

void ChatFormatter::disable() {
    if (!mChatListener) {
        return;
    }
    try {
        ll::event::EventBus::getInstance().removeListener(mChatListener);
    } catch (...) {}
    mChatListener.reset();
}

} // namespace sks::ranks
