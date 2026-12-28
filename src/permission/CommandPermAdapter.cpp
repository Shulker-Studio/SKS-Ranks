#include "permission/CommandPermAdapter.h"

#include "config/RanksConfig.h"
#include "service/RankService.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/command/ExecuteCommandEvent.h"

#include "mc/server/commands/CommandContext.h"
#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/world/actor/player/Player.h"

#include <cctype>
#include <string>

namespace sks::ranks {

namespace {

std::string extractCommandNameLower(std::string_view rawCmd) {
    size_t pos = 0;
    while (pos < rawCmd.size() && (std::isspace(static_cast<unsigned char>(rawCmd[pos])) != 0 || rawCmd[pos] == '/')) {
        ++pos;
    }
    size_t end = pos;
    while (end < rawCmd.size() && std::isspace(static_cast<unsigned char>(rawCmd[end])) == 0) {
        ++end;
    }
    std::string out;
    out.reserve(end - pos);
    for (size_t i = pos; i < end; ++i) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(rawCmd[i]))));
    }
    return out;
}

} // namespace

CommandPermAdapter::CommandPermAdapter(RanksConfigManager const& config, RankService const& rankService)
: mConfig(config),
  mRankService(rankService) {}

CommandPermAdapter::~CommandPermAdapter() { disable(); }

bool CommandPermAdapter::checkSksCommandPermission(
    CommandOrigin const& origin,
    std::string_view     node,
    bool                 defaultOpOnly
) const {
    if (origin.getOriginType() != CommandOriginType::Player) {
        return origin.getPermissionsLevel() >= CommandPermissionLevel::GameDirectors;
    }

    auto* entity = origin.getEntity();
    if (entity == nullptr) {
        return false;
    }
    auto* player = static_cast<Player*>(entity);
    if (player->isSimulated()) {
        return false;
    }

    bool const fallback = defaultOpOnly ? player->isOperator() : true;
    if (!mConfig.get().enableCommandPerms || node.empty()) {
        return fallback;
    }
    auto const xuid = player->getXuid();
    if (xuid.empty()) {
        return fallback;
    }
    return mRankService.getBool(xuid, node).value_or(fallback);
}

void CommandPermAdapter::syncWithConfig() {
    auto const cfg        = mConfig.get();
    bool const shouldHook = cfg.enableCommandPerms && cfg.enableVanillaCommandHook;
    if (!shouldHook) {
        disable();
        return;
    }
    if (mExecCmdListener) {
        return;
    }

    try {
        mExecCmdListener = ll::event::EventBus::getInstance().emplaceListener<ll::event::ExecutingCommandEvent>(
            [this](ll::event::ExecutingCommandEvent& ev) {
                if (ev.isCancelled()) {
                    return;
                }
                auto const& ctx = ev.commandContext();
                if (!ctx.mOrigin || ctx.mOrigin->getOriginType() != CommandOriginType::Player) {
                    return;
                }
                auto* entity = ctx.mOrigin->getEntity();
                if (entity == nullptr) {
                    return;
                }
                auto* player = static_cast<Player*>(entity);
                if (player->isSimulated()) {
                    return;
                }
                auto const cmdName = extractCommandNameLower(ctx.mCommand);
                if (cmdName.empty()) {
                    return;
                }
                auto const xuid = player->getXuid();
                if (xuid.empty()) {
                    return;
                }
                std::string const node   = "command." + cmdName;
                auto const        result = mRankService.getBool(xuid, node);
                if (result.has_value() && !*result) {
                    ev.cancel();
                    player->sendMessage(mConfig.translate("ranks.common.no_permission", player->getLocaleCode()));
                }
            },
            ll::event::EventPriority::High
        );
    } catch (...) {}
}

void CommandPermAdapter::disable() {
    if (!mExecCmdListener) {
        return;
    }
    try {
        ll::event::EventBus::getInstance().removeListener(mExecCmdListener);
    } catch (...) {}
    mExecCmdListener.reset();
}

} // namespace sks::ranks
