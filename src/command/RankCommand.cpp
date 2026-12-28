#include "command/RankCommand.h"

#include "config/RanksStore.h"
#include "engine/ConditionEval.h"
#include "engine/RankResolver.h"
#include "mod/SksRanks.h"
#include "permission/CommandPermAdapter.h"
#include "service/RankService.h"
#include "sks/core/Core.h"
#include "sks/core/IdentityService.h"
#include "sks/core/UiHubService.h"
#include "ui/RankForms.h"

#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/service/Bedrock.h"

#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/server/commands/CommandRawText.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sks::ranks {

struct RankCreateParam {
    std::string id;
    int32_t     power = 0;
};

struct RankIdParam {
    std::string rank;
};

enum class RankAssignAction : int { give, take };
struct RankAssignParam {
    RankAssignAction action{};
    std::string      player;
    std::string      rank;
};

struct RankNodeSetParam {
    std::string    rank;
    std::string    node;
    CommandRawText value;
};

struct RankNodeDelParam {
    std::string rank;
    std::string node;
};

struct RankConditionParam {
    std::string    rank;
    CommandRawText expr;
};

namespace {

constexpr std::string_view kRankCommandNode = "sks.ranks.command.rank";

std::string tr(std::string_view key, std::string_view locale) {
    return SksRanks::getInstance().config().translate(key, locale);
}

std::string fmt1(std::string_view tmpl, std::string const& a) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string fmt2(std::string_view tmpl, std::string const& a, std::string const& b) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string fmt3(std::string_view tmpl, std::string const& a, std::string const& b, std::string const& c) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string fmt4(
    std::string_view   tmpl,
    std::string const& a,
    std::string const& b,
    std::string const& c,
    std::string const& d
) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c, d));
    } catch (...) {
        return std::string{tmpl};
    }
}

bool checkAdmin(CommandOrigin const& origin, CommandOutput& output) {
    auto const permAdapter = SksRanks::getInstance().commandPermAdapter();
    if (!permAdapter || !permAdapter->checkSksCommandPermission(origin, kRankCommandNode, true)) {
        output.error(tr("ranks.common.no_permission", origin.getLocaleCode()));
        return false;
    }
    return true;
}

std::string getActorId(CommandOrigin const& origin) {
    if (origin.getOriginType() == CommandOriginType::Player) {
        if (auto* entity = origin.getEntity(); entity != nullptr) {
            auto* player = static_cast<Player*>(entity);
            if (!player->isSimulated()) {
                return player->getXuid();
            }
        }
    }
    return "console";
}

std::optional<std::string> resolveTargetXuid(std::string_view nameOrXuid) {
    if (nameOrXuid.empty()) {
        return std::nullopt;
    }
    if (auto level = ll::service::getLevel(); level) {
        if (auto* online = level->getPlayer(std::string{nameOrXuid}); online != nullptr && !online->isSimulated()) {
            return online->getXuid();
        }
    }
    if (auto cached = sks::core::identity().resolveXuidByName(nameOrXuid); cached.has_value() && !cached->empty()) {
        return cached;
    }
    return std::nullopt;
}

} // namespace

void registerRankCommands() {
    auto& app       = SksRanks::getInstance();
    auto& registrar = ll::command::CommandRegistrar::getServerInstance();
    auto& rankCmd =
        registrar.getOrCreateCommand("rank", app.config().translate("ranks.cmd.desc"), CommandPermissionLevel::Any);

    // /rank
    rankCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto const locale = origin.getLocaleCode();
        if (!checkAdmin(origin, output)) {
            return;
        }
        if (origin.getOriginType() != CommandOriginType::Player) {
            output.error(tr("ranks.common.player_only", locale));
            return;
        }
        auto* entity = origin.getEntity();
        if (entity == nullptr) {
            output.error(tr("ranks.common.player_only", locale));
            return;
        }
        auto* player = static_cast<Player*>(entity);
        if (player->isSimulated()) {
            return;
        }
        sks::core::uiHub().clearNav(player->getXuid());
        openRankMainMenu(*player);
    });

    // /rank list
    rankCmd.overload().text("list").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto const locale = origin.getLocaleCode();
        if (!checkAdmin(origin, output)) {
            return;
        }
        auto svc = SksRanks::getInstance().rankService();
        if (!svc) {
            return;
        }
        auto const ranks = svc->listRanks();
        if (ranks.empty()) {
            output.success(tr("ranks.cmd.list.empty", locale));
            return;
        }
        std::string msg = fmt1(tr("ranks.cmd.list.header", locale), std::to_string(ranks.size()));
        for (auto const& def : ranks) {
            msg.push_back('\n');
            msg.append(fmt4(
                tr("ranks.cmd.list.item", locale),
                def.id,
                def.name,
                std::to_string(def.power),
                std::to_string(def.nodes.size())
            ));
        }
        output.success(msg);
    });

    // /rank create <id> <power>
    rankCmd.overload<RankCreateParam>()
        .text("create")
        .required("id")
        .required("power")
        .execute([](CommandOrigin const& origin, CommandOutput& output, RankCreateParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (!checkAdmin(origin, output)) {
                return;
            }
            auto svc = SksRanks::getInstance().rankService();
            if (!svc) {
                return;
            }
            if (auto res = svc->createRank(params.id, params.power); !res) {
                output.error(fmt1(tr("ranks.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt2(tr("ranks.cmd.created", locale), params.id, std::to_string(params.power)));
        });

    // /rank del <rank>
    rankCmd.overload<RankIdParam>()
        .text("del")
        .required("rank")
        .execute([](CommandOrigin const& origin, CommandOutput& output, RankIdParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (!checkAdmin(origin, output)) {
                return;
            }
            auto svc = SksRanks::getInstance().rankService();
            if (!svc) {
                return;
            }
            if (auto res = svc->deleteRank(params.rank); !res) {
                output.error(fmt1(tr("ranks.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("ranks.cmd.deleted", locale), params.rank));
        });

    // /rank <give|take> <player> <rank>
    rankCmd.overload<RankAssignParam>().required("action").required("player").required("rank").execute(
        [](CommandOrigin const& origin, CommandOutput& output, RankAssignParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (!checkAdmin(origin, output)) {
                return;
            }
            auto svc = SksRanks::getInstance().rankService();
            if (!svc) {
                return;
            }
            auto const targetXuid = resolveTargetXuid(params.player);
            if (!targetXuid.has_value()) {
                output.error(fmt1(tr("ranks.common.player_not_found", locale), params.player));
                return;
            }
            switch (params.action) {
            case RankAssignAction::give:
                if (auto res = svc->assignRank(*targetXuid, params.rank, getActorId(origin)); !res) {
                    output.error(fmt1(tr("ranks.common.error", locale), res.error().message()));
                    return;
                }
                output.success(fmt2(tr("ranks.cmd.added", locale), params.player, params.rank));
                break;
            case RankAssignAction::take:
                if (auto res = svc->revokeRank(*targetXuid, params.rank); !res) {
                    output.error(fmt1(tr("ranks.common.error", locale), res.error().message()));
                    return;
                }
                output.success(fmt2(tr("ranks.cmd.removed", locale), params.player, params.rank));
                break;
            }
        }
    );

    // /rank node set <rank> <node> <value>
    rankCmd.overload<RankNodeSetParam>()
        .text("node")
        .text("set")
        .required("rank")
        .required("node")
        .required("value")
        .execute([](CommandOrigin const& origin, CommandOutput& output, RankNodeSetParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (!checkAdmin(origin, output)) {
                return;
            }
            auto svc = SksRanks::getInstance().rankService();
            if (!svc) {
                return;
            }
            auto const value = parseNodeValueAuto(params.value.mText);
            if (auto res = svc->setRankNode(params.rank, params.node, value); !res) {
                output.error(fmt1(tr("ranks.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt2(tr("ranks.cmd.node.set", locale), params.rank, params.node));
        });

    // /rank node del <rank> <node>
    rankCmd.overload<RankNodeDelParam>()
        .text("node")
        .text("del")
        .required("rank")
        .required("node")
        .execute([](CommandOrigin const& origin, CommandOutput& output, RankNodeDelParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (!checkAdmin(origin, output)) {
                return;
            }
            auto svc = SksRanks::getInstance().rankService();
            if (!svc) {
                return;
            }
            if (auto res = svc->removeRankNode(params.rank, params.node); !res) {
                output.error(fmt1(tr("ranks.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt2(tr("ranks.cmd.node.removed", locale), params.rank, params.node));
        });

    // /rank node list <rank>
    rankCmd.overload<RankIdParam>()
        .text("node")
        .text("list")
        .required("rank")
        .execute([](CommandOrigin const& origin, CommandOutput& output, RankIdParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (!checkAdmin(origin, output)) {
                return;
            }
            auto svc = SksRanks::getInstance().rankService();
            if (!svc) {
                return;
            }
            auto const snap = svc->getRankSnapshot(params.rank);
            if (!snap) {
                output.error(fmt1(tr("ranks.common.rank_not_found", locale), params.rank));
                return;
            }
            std::vector<std::pair<std::string, NodeValue>> sorted(snap->nodes.begin(), snap->nodes.end());
            std::sort(sorted.begin(), sorted.end(), [](auto const& lhs, auto const& rhs) {
                return lhs.first < rhs.first;
            });

            std::string body = fmt2(tr("ranks.cmd.node.list_header", locale), snap->id, std::to_string(sorted.size()));
            for (auto const& [k, v] : sorted) {
                body += "\n  - " + k + " (" + nodeTypeToString(getNodeValueType(v)) + ") = " + formatNodeValue(v);
            }
            output.success(body);
        });

    // /rank condition <rank> <expr>
    rankCmd.overload<RankConditionParam>()
        .text("condition")
        .required("rank")
        .required("expr")
        .execute([](CommandOrigin const& origin, CommandOutput& output, RankConditionParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (!checkAdmin(origin, output)) {
                return;
            }
            auto svc = SksRanks::getInstance().rankService();
            if (!svc) {
                return;
            }
            ConditionNode cond{};
            std::string   err;
            if (!parseConditionExpression(params.expr.mText, cond, err)) {
                output.error(fmt1(tr("ranks.common.error", locale), err));
                return;
            }
            std::vector<std::string> customTypes;
            collectCustomConditionTypes(cond, customTypes);
            std::sort(customTypes.begin(), customTypes.end());
            customTypes.erase(std::unique(customTypes.begin(), customTypes.end()), customTypes.end());

            std::string missingTypes;
            for (auto const& t : customTypes) {
                if (!svc->hasConditionEvaluator(t)) {
                    if (!missingTypes.empty()) {
                        missingTypes += ", ";
                    }
                    missingTypes += t;
                }
            }

            if (auto res = svc->setRankCondition(params.rank, std::move(cond)); !res) {
                output.error(fmt1(tr("ranks.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("ranks.cmd.condition.updated", locale), params.rank));
            if (!missingTypes.empty()) {
                output.success(fmt1(tr("ranks.cmd.condition.unregistered_warning", locale), missingTypes));
            }
        });

    // /rank info <rank>
    rankCmd.overload<RankIdParam>()
        .text("info")
        .required("rank")
        .execute([](CommandOrigin const& origin, CommandOutput& output, RankIdParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (!checkAdmin(origin, output)) {
                return;
            }
            auto svc = SksRanks::getInstance().rankService();
            if (!svc) {
                return;
            }
            auto const snap = svc->getRankSnapshot(params.rank);
            if (!snap) {
                output.error(fmt1(tr("ranks.common.rank_not_found", locale), params.rank));
                return;
            }
            std::string msg = fmt3(
                tr("ranks.cmd.info", locale),
                snap->id,
                snap->name,
                std::to_string(snap->power)
            );
            msg += "\n  condition: " + serializeConditionJson(snap->condition);
            msg += "\n  nodes: " + std::to_string(snap->nodes.size());
            output.success(msg);
        });

    // /rank reload
    rankCmd.overload().text("reload").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto const locale = origin.getLocaleCode();
        if (!checkAdmin(origin, output)) {
            return;
        }
        if (SksRanks::getInstance().reloadAll()) {
            output.success(tr("ranks.reload.success", locale));
        } else {
            output.error(tr("ranks.reload.failed", locale));
        }
    });

    // /rank export
    rankCmd.overload().text("export").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto const locale = origin.getLocaleCode();
        if (!checkAdmin(origin, output)) {
            return;
        }
        auto svc = SksRanks::getInstance().rankService();
        if (!svc) {
            return;
        }
        auto const outPath = SksRanks::getInstance().getSelf().getConfigDir() / "known_nodes.txt";
        auto       res     = svc->exportKnownNodes(outPath);
        if (!res) {
            output.error(fmt1(tr("ranks.common.error", locale), res.error().message()));
            return;
        }
        output.success(fmt2(tr("ranks.cmd.export.success", locale), std::to_string(*res), outPath.string()));
    });
}

} // namespace sks::ranks
