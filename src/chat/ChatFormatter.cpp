#include "chat/ChatFormatter.h"

#include "chat/ChatFormatUtil.h"
#include "config/RanksConfig.h"
#include "mod/SksRanks.h"
#include "service/RankService.h"
#include "sks/core/Core.h"
#include "sks/core/PlaceholderService.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerChatEvent.h"

#include "mc/network/packet/TextPacket.h"
#include "mc/world/actor/player/Player.h"

#include <string>
#include <string_view>

namespace sks::ranks {

ChatFormatter::ChatFormatter(RanksConfigManager const& config, RankService const& rankService)
: mConfig(config),
  mRankService(rankService) {}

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

            std::string const rawFormat = mRankService.getString(xuid, "sks.ranks.name_format").value_or("");
            std::string_view const effectiveFormat =
                rawFormat.empty() ? kDefaultNameFormat : std::string_view{rawFormat};
            std::string const translated = translateColorCodes(effectiveFormat);

            // Single-pass PAPI resolution on template only; append rawMessage verbatim (no color, PAPI, or fmt).
            std::string line = sks::core::placeholder().resolve(translated, xuid);
            line.push_back(' ');
            line.append(ev.message());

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
