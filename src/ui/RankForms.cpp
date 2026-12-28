#include "ui/RankForms.h"

#include "config/RanksStore.h"
#include "engine/ConditionEval.h"
#include "engine/RankResolver.h"
#include "mod/SksRanks.h"
#include "service/RankService.h"
#include "sks/core/Core.h"
#include "sks/core/IdentityService.h"
#include "sks/core/UiHubService.h"
#include "sks/ui/FormHelper.hpp"

#include "ll/api/form/CustomForm.h"
#include "ll/api/form/ModalForm.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace sks::ranks {

namespace {

constexpr std::string_view kModName = "SKS-Ranks";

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

Player* findOnlinePlayerByXuid(std::string_view xuid) {
    auto level = ll::service::getLevel();
    if (!level || xuid.empty()) {
        return nullptr;
    }
    auto* player = level->findPlayer([xuid](Player const& candidate) {
        return !candidate.isSimulated() && candidate.getXuid() == xuid;
    });
    return player;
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

std::string getCustomString(ll::form::CustomFormResult const& res, std::string const& key) {
    if (!res) {
        return {};
    }
    auto it = res->find(key);
    if (it == res->end()) {
        return {};
    }
    if (auto const* str = std::get_if<std::string>(&it->second)) {
        return *str;
    }
    return {};
}

uint64_t getCustomIndex(ll::form::CustomFormResult const& res, std::string const& key) {
    if (!res) {
        return 0;
    }
    auto it = res->find(key);
    if (it == res->end()) {
        return 0;
    }
    if (auto const* idx = std::get_if<uint64_t>(&it->second)) {
        return *idx;
    }
    if (auto const* d = std::get_if<double>(&it->second)) {
        return *d >= 0.0 ? static_cast<uint64_t>(*d) : 0;
    }
    return 0;
}

bool tryParseInt32Strict(std::string_view raw, int32_t& out) {
    while (!raw.empty() && raw.front() == ' ') {
        raw.remove_prefix(1);
    }
    while (!raw.empty() && raw.back() == ' ') {
        raw.remove_suffix(1);
    }
    if (raw.empty()) {
        return false;
    }
    auto const* begin = raw.data();
    auto const* end   = raw.data() + raw.size();
    auto const  res   = std::from_chars(begin, end, out, 10);
    return res.ec == std::errc{} && res.ptr == end;
}

bool canOpenRankAdmin(Player const& player) {
    auto const cfg = SksRanks::getInstance().config().get();
    auto       svc = SksRanks::getInstance().rankService();
    bool const op  = player.isOperator();
    if (!cfg.enableCommandPerms || !svc) {
        return op;
    }
    return svc->getBool(player.getXuid(), "sks.ranks.command.rank").value_or(op);
}

template <class FallbackFn>
void popNavOrFallback(Player& player, FallbackFn&& fallback) {
    if (!sks::core::uiHub().popAndOpenNav(player.getXuid())) {
        std::forward<FallbackFn>(fallback)(player);
    }
}

void pushMainReopen(std::string_view playerXuid) {
    sks::core::uiHub().pushNav(kModName, playerXuid, [](std::string_view xuid) {
        if (auto* p = findOnlinePlayerByXuid(xuid)) {
            openRankMainMenu(*p);
        }
    });
}

void pushDetailReopen(std::string_view playerXuid, std::string rankId) {
    sks::core::uiHub().pushNav(kModName, playerXuid, [id = std::move(rankId)](std::string_view xuid) {
        if (auto* p = findOnlinePlayerByXuid(xuid)) {
            openRankDetailForm(*p, id);
        }
    });
}

void openEditNodeForm(Player& player, std::string const& rankId, std::string const& initialKey, std::string const& initialVal) {
    auto const locale = player.getLocaleCode();
    auto       svc    = SksRanks::getInstance().rankService();
    if (!svc) {
        return;
    }

    ll::form::CustomForm form{sks::ui::formatTitle("ranks.node.edit", tr("ranks.ui.node.edit_title", locale))};
    form.appendInput("key", tr("ranks.ui.node.key_label", locale), "sks.essentials.home.max", initialKey);
    form.appendInput("val", tr("ranks.ui.node.val_label", locale), "true / 5 / text", initialVal);
    if (!initialKey.empty()) {
        form.appendToggle("remove", tr("ranks.ui.node.remove_toggle", locale), false);
    }

    form.sendTo(
        player,
        [rankId, initialKey, isExisting = !initialKey.empty()](
            Player&                        p,
            ll::form::CustomFormResult const& res,
            ll::form::FormCancelReason     reason
        ) {
            if (reason.has_value() || !res) {
                return;
            }
            auto const pLocale = p.getLocaleCode();
            if (!canOpenRankAdmin(p)) {
                p.sendMessage(tr("ranks.common.no_permission", pLocale));
                return;
            }
            auto rankSvc = SksRanks::getInstance().rankService();
            if (!rankSvc) {
                return;
            }

            if (isExisting && getCustomIndex(res, "remove") != 0) {
                if (auto r = rankSvc->removeRankNode(rankId, initialKey); !r) {
                    p.sendMessage(fmt1(tr("ranks.common.error", pLocale), r.error().message()));
                    return;
                }
                p.sendMessage(fmt2(tr("ranks.cmd.node.removed", pLocale), rankId, initialKey));
                openRankNodesForm(p, rankId);
                return;
            }

            std::string const nodeKey = getCustomString(res, "key");
            if (nodeKey.empty()) {
                p.sendMessage(tr("ranks.ui.invalid_input", pLocale));
                return;
            }

            std::string const rawVal = getCustomString(res, "val");
            auto const        parsed = parseNodeValueAuto(rawVal);
            if (auto r = rankSvc->setRankNode(rankId, nodeKey, parsed); !r) {
                p.sendMessage(fmt1(tr("ranks.common.error", pLocale), r.error().message()));
                return;
            }
            p.sendMessage(fmt2(tr("ranks.cmd.node.set", pLocale), rankId, nodeKey));
            openRankNodesForm(p, rankId);
        }
    );
}

void openEditPowerForm(Player& player, std::string const& rankId) {
    auto const locale = player.getLocaleCode();
    auto       svc    = SksRanks::getInstance().rankService();
    if (!svc) {
        return;
    }
    auto const snap = svc->getRankSnapshot(rankId);
    if (!snap) {
        player.sendMessage(fmt1(tr("ranks.common.rank_not_found", locale), rankId));
        return;
    }

    ll::form::CustomForm form{sks::ui::formatTitle("ranks.power", fmt1(tr("ranks.ui.power_title", locale), rankId))};
    form.appendInput("power", tr("ranks.ui.power_label", locale), "100", std::to_string(snap->power));

    form.sendTo(
        player,
        [rankId](Player& p, ll::form::CustomFormResult const& res, ll::form::FormCancelReason reason) {
            auto const goBack = [&rankId](Player& pl) { openRankDetailForm(pl, rankId); };
            if (reason.has_value() || !res) {
                popNavOrFallback(p, goBack);
                return;
            }
            auto const pLocale = p.getLocaleCode();
            if (!canOpenRankAdmin(p)) {
                p.sendMessage(tr("ranks.common.no_permission", pLocale));
                popNavOrFallback(p, goBack);
                return;
            }
            auto rankSvc = SksRanks::getInstance().rankService();
            if (!rankSvc) {
                popNavOrFallback(p, goBack);
                return;
            }

            int32_t           power = 0;
            std::string const raw   = getCustomString(res, "power");
            if (!tryParseInt32Strict(raw, power)) {
                p.sendMessage(tr("ranks.ui.invalid_int", pLocale));
                popNavOrFallback(p, goBack);
                return;
            }
            if (auto r = rankSvc->setRankPower(rankId, power); !r) {
                p.sendMessage(fmt1(tr("ranks.common.error", pLocale), r.error().message()));
                popNavOrFallback(p, goBack);
                return;
            }
            p.sendMessage(fmt2(tr("ranks.ui.power_updated", pLocale), rankId, std::to_string(power)));
            popNavOrFallback(p, goBack);
        }
    );
}

void openDeleteConfirmForm(Player& player, std::string const& rankId) {
    auto const locale = player.getLocaleCode();
    ll::form::ModalForm form{
        sks::ui::formatTitle("ranks.delete", tr("ranks.ui.delete_title", locale)),
        fmt1(tr("ranks.ui.delete_confirm", locale), rankId),
        tr("ranks.ui.btn_confirm", locale),
        tr("ranks.ui.btn_cancel", locale),
    };
    form.sendTo(
        player,
        [rankId](Player& p, ll::form::ModalFormResult res, ll::form::FormCancelReason reason) {
            if (reason.has_value() || !res.has_value() || *res != ll::form::ModalFormSelectedButton::Upper) {
                openRankDetailForm(p, rankId);
                return;
            }
            auto const pLocale = p.getLocaleCode();
            if (!canOpenRankAdmin(p)) {
                p.sendMessage(tr("ranks.common.no_permission", pLocale));
                return;
            }
            auto rankSvc = SksRanks::getInstance().rankService();
            if (!rankSvc) {
                return;
            }
            if (auto r = rankSvc->deleteRank(rankId); !r) {
                p.sendMessage(fmt1(tr("ranks.common.error", pLocale), r.error().message()));
                return;
            }
            p.sendMessage(fmt1(tr("ranks.cmd.deleted", pLocale), rankId));
            popNavOrFallback(p, [](Player& pl) { openRankMainMenu(pl); });
        }
    );
}

} // namespace

void openRankMainMenu(Player& player) {
    auto const locale = player.getLocaleCode();
    if (!canOpenRankAdmin(player)) {
        player.sendMessage(tr("ranks.common.no_permission", locale));
        static_cast<void>(sks::core::uiHub().popAndOpenNav(player.getXuid()));
        return;
    }

    auto svc = SksRanks::getInstance().rankService();
    if (!svc) {
        return;
    }

    auto const ranks = svc->listRanks();
    sks::ui::PagedSimpleForm form{
        "ranks.main",
        tr("ranks.ui.main_title", locale),
        fmt1(tr("ranks.ui.main_content", locale), std::to_string(ranks.size())),
    };
    form.setPrevLabel(tr("ranks.ui.btn_prev", locale))
        .setNextLabel(tr("ranks.ui.btn_next", locale))
        .setBackLabel(tr("ranks.ui.btn_back", locale))
        .setShowBack(true);

    form.addItem(tr("ranks.ui.btn_create", locale), [](Player& p) {
        pushMainReopen(p.getXuid());
        openCreateRankForm(p);
    });
    form.addItem(tr("ranks.ui.btn_player_ranks", locale), [](Player& p) {
        pushMainReopen(p.getXuid());
        openPlayerRanksForm(p);
    });
    form.addItem(tr("ranks.ui.btn_reload", locale), [](Player& p) {
        auto const pLocale = p.getLocaleCode();
        if (!canOpenRankAdmin(p)) {
            p.sendMessage(tr("ranks.common.no_permission", pLocale));
            return;
        }
        if (SksRanks::getInstance().reloadAll()) {
            p.sendMessage(tr("ranks.reload.success", pLocale));
        } else {
            p.sendMessage(tr("ranks.reload.failed", pLocale));
        }
        openRankMainMenu(p);
    });
    form.addItem(tr("ranks.ui.btn_export_nodes", locale), [](Player& p) {
        auto const pLocale = p.getLocaleCode();
        if (!canOpenRankAdmin(p)) {
            p.sendMessage(tr("ranks.common.no_permission", pLocale));
            return;
        }
        auto rankSvc = SksRanks::getInstance().rankService();
        if (!rankSvc) {
            return;
        }
        auto const outPath = SksRanks::getInstance().getSelf().getConfigDir() / "known_nodes.txt";
        auto       res     = rankSvc->exportKnownNodes(outPath);
        if (!res) {
            p.sendMessage(fmt1(tr("ranks.common.error", pLocale), res.error().message()));
        } else {
            p.sendMessage(fmt2(tr("ranks.cmd.refresh_nodes.success", pLocale), std::to_string(*res), outPath.string()));
        }
        openRankMainMenu(p);
    });

    for (auto const& rank : ranks) {
        std::string const label =
            "§l" + rank.id + "§r §7(" + rank.name + " | power=" + std::to_string(rank.power) + ")";
        form.addItem(label, [rankId = rank.id](Player& p) {
            pushMainReopen(p.getXuid());
            openRankDetailForm(p, rankId);
        });
    }

    form.sendTo(player);
}

void openCreateRankForm(Player& player) {
    auto const locale = player.getLocaleCode();
    ll::form::CustomForm form{sks::ui::formatTitle("ranks.create", tr("ranks.ui.create_title", locale))};
    form.appendInput("id", tr("ranks.ui.create_id_label", locale), "vip_plus");
    form.appendInput("name", tr("ranks.ui.create_name_label", locale), "VIP+");
    form.appendInput("power", tr("ranks.ui.power_label", locale), "100", "10");

    form.sendTo(player, [](Player& p, ll::form::CustomFormResult const& res, ll::form::FormCancelReason reason) {
        auto const goBack = [](Player& pl) { openRankMainMenu(pl); };
        if (reason.has_value() || !res) {
            popNavOrFallback(p, goBack);
            return;
        }
        auto const pLocale = p.getLocaleCode();
        if (!canOpenRankAdmin(p)) {
            p.sendMessage(tr("ranks.common.no_permission", pLocale));
            popNavOrFallback(p, goBack);
            return;
        }
        auto svc = SksRanks::getInstance().rankService();
        if (!svc) {
            popNavOrFallback(p, goBack);
            return;
        }

        std::string const id    = getCustomString(res, "id");
        std::string const name  = getCustomString(res, "name");
        int32_t           power = 0;
        if (id.empty() || !tryParseInt32Strict(getCustomString(res, "power"), power)) {
            p.sendMessage(tr("ranks.ui.invalid_input", pLocale));
            popNavOrFallback(p, goBack);
            return;
        }
        if (auto r = svc->createRank(id, power, name); !r) {
            p.sendMessage(fmt1(tr("ranks.common.error", pLocale), r.error().message()));
            popNavOrFallback(p, goBack);
            return;
        }
        p.sendMessage(fmt2(tr("ranks.cmd.created", pLocale), id, std::to_string(power)));
        openRankDetailForm(p, id);
    });
}

void openRankDetailForm(Player& player, std::string const& rankId) {
    auto const locale = player.getLocaleCode();
    auto       svc    = SksRanks::getInstance().rankService();
    if (!svc) {
        return;
    }
    auto const snap = svc->getRankSnapshot(rankId);
    if (!snap) {
        player.sendMessage(fmt1(tr("ranks.common.rank_not_found", locale), rankId));
        return;
    }

    std::string content;
    content += "§7ID: §f" + snap->id + "\n";
    content += "§7Name: §f" + snap->name + "\n";
    content += "§7Power: §f" + std::to_string(snap->power) + "\n";
    content += "§7Condition: §f" + serializeConditionJson(snap->condition) + "\n";
    content += "§7Nodes: §f" + std::to_string(snap->nodes.size());

    sks::ui::PagedSimpleForm form{"ranks.detail", fmt1(tr("ranks.ui.detail_title", locale), snap->id), content};
    form.setPrevLabel(tr("ranks.ui.btn_prev", locale))
        .setNextLabel(tr("ranks.ui.btn_next", locale))
        .setBackLabel(tr("ranks.ui.btn_back", locale))
        .setShowBack(true);

    form.addItem(tr("ranks.ui.btn_edit_power", locale), [rankId](Player& p) {
        pushDetailReopen(p.getXuid(), rankId);
        openEditPowerForm(p, rankId);
    });
    form.addItem(tr("ranks.ui.btn_manage_nodes", locale), [rankId](Player& p) {
        pushDetailReopen(p.getXuid(), rankId);
        openRankNodesForm(p, rankId);
    });
    form.addItem(tr("ranks.ui.btn_edit_condition", locale), [rankId](Player& p) {
        pushDetailReopen(p.getXuid(), rankId);
        openEditConditionForm(p, rankId);
    });
    form.addItem(tr("ranks.ui.btn_delete", locale), [rankId](Player& p) { openDeleteConfirmForm(p, rankId); });

    form.sendTo(player);
}

void openRankNodesForm(Player& player, std::string const& rankId) {
    auto const locale = player.getLocaleCode();
    auto       svc    = SksRanks::getInstance().rankService();
    if (!svc) {
        return;
    }
    auto const snap = svc->getRankSnapshot(rankId);
    if (!snap) {
        player.sendMessage(fmt1(tr("ranks.common.rank_not_found", locale), rankId));
        return;
    }

    sks::ui::PagedSimpleForm form{
        "ranks.nodes",
        fmt1(tr("ranks.ui.nodes_title", locale), snap->id),
        fmt1(tr("ranks.ui.nodes_content", locale), std::to_string(snap->nodes.size())),
    };
    form.setPrevLabel(tr("ranks.ui.btn_prev", locale))
        .setNextLabel(tr("ranks.ui.btn_next", locale))
        .setBackLabel(tr("ranks.ui.btn_back", locale))
        .setShowBack(true);

    form.addItem(tr("ranks.ui.btn_add_node", locale), [rankId](Player& p) {
        openEditNodeForm(p, rankId, {}, {});
    });

    std::vector<std::pair<std::string, NodeValue>> sorted(snap->nodes.begin(), snap->nodes.end());
    std::sort(sorted.begin(), sorted.end(), [](auto const& lhs, auto const& rhs) { return lhs.first < rhs.first; });

    for (auto const& [nodeKey, nodeVal] : sorted) {
        std::string const valStr  = formatNodeValue(nodeVal);
        std::string const typeStr = nodeTypeToString(getNodeValueType(nodeVal));
        std::string const label   = "§f" + nodeKey + " §7[" + typeStr + "] = §e" + valStr;
        form.addItem(label, [rankId, nodeKey, valStr](Player& p) { openEditNodeForm(p, rankId, nodeKey, valStr); });
    }

    form.sendTo(player);
}

void openEditConditionForm(Player& player, std::string const& rankId) {
    auto const locale = player.getLocaleCode();
    auto       svc    = SksRanks::getInstance().rankService();
    if (!svc) {
        return;
    }
    auto const snap = svc->getRankSnapshot(rankId);
    if (!snap) {
        player.sendMessage(fmt1(tr("ranks.common.rank_not_found", locale), rankId));
        return;
    }

    ll::form::CustomForm form{
        sks::ui::formatTitle("ranks.condition", fmt1(tr("ranks.ui.cond_title", locale), rankId))
    };
    form.appendLabel(tr("ranks.ui.cond_hint", locale));
    form.appendInput(
        "expr",
        tr("ranks.ui.cond_label", locale),
        "none / op / playtime:3600 / {...}",
        serializeConditionJson(snap->condition)
    );

    form.sendTo(
        player,
        [rankId](Player& p, ll::form::CustomFormResult const& res, ll::form::FormCancelReason reason) {
            auto const goBack = [&rankId](Player& pl) { openRankDetailForm(pl, rankId); };
            if (reason.has_value() || !res) {
                popNavOrFallback(p, goBack);
                return;
            }
            auto const pLocale = p.getLocaleCode();
            if (!canOpenRankAdmin(p)) {
                p.sendMessage(tr("ranks.common.no_permission", pLocale));
                popNavOrFallback(p, goBack);
                return;
            }
            auto rankSvc = SksRanks::getInstance().rankService();
            if (!rankSvc) {
                popNavOrFallback(p, goBack);
                return;
            }

            std::string const expr = getCustomString(res, "expr");
            ConditionNode     cond{};
            std::string       err;
            if (!parseConditionExpression(expr, cond, err)) {
                p.sendMessage(fmt1(tr("ranks.common.error", pLocale), err));
                popNavOrFallback(p, goBack);
                return;
            }
            std::vector<std::string> customTypes;
            collectCustomConditionTypes(cond, customTypes);
            std::sort(customTypes.begin(), customTypes.end());
            customTypes.erase(std::unique(customTypes.begin(), customTypes.end()), customTypes.end());

            std::string missingTypes;
            for (auto const& t : customTypes) {
                if (!rankSvc->hasConditionEvaluator(t)) {
                    if (!missingTypes.empty()) {
                        missingTypes += ", ";
                    }
                    missingTypes += t;
                }
            }

            if (auto r = rankSvc->setRankCondition(rankId, std::move(cond)); !r) {
                p.sendMessage(fmt1(tr("ranks.common.error", pLocale), r.error().message()));
                popNavOrFallback(p, goBack);
                return;
            }
            p.sendMessage(fmt1(tr("ranks.cmd.condition.updated", pLocale), rankId));
            if (!missingTypes.empty()) {
                p.sendMessage(fmt1(tr("ranks.cmd.condition.unregistered_warning", pLocale), missingTypes));
            }
            popNavOrFallback(p, goBack);
        }
    );
}

void openPlayerRanksForm(Player& player) {
    auto const locale = player.getLocaleCode();
    auto       svc    = SksRanks::getInstance().rankService();
    if (!svc) {
        return;
    }

    auto const               ranks = svc->listRanks();
    std::vector<std::string> rankIds;
    rankIds.reserve(ranks.size());
    for (auto const& r : ranks) {
        rankIds.push_back(r.id);
    }

    ll::form::CustomForm form{sks::ui::formatTitle("ranks.player", tr("ranks.ui.player_title", locale))};
    form.appendInput("player", tr("ranks.ui.player_name_label", locale), "Steve");
    form.appendDropdown(
        "action",
        tr("ranks.ui.player_action_label", locale),
        {
            tr("ranks.ui.player_action_inspect", locale),
            tr("ranks.ui.player_action_assign", locale),
            tr("ranks.ui.player_action_revoke", locale),
        },
        0
    );
    if (!rankIds.empty()) {
        form.appendDropdown("rank", tr("ranks.ui.player_rank_label", locale), rankIds, 0);
    }

    form.sendTo(
        player,
        [rankIds](Player& p, ll::form::CustomFormResult const& res, ll::form::FormCancelReason reason) {
            auto const goBack = [](Player& pl) { openRankMainMenu(pl); };
            if (reason.has_value() || !res) {
                popNavOrFallback(p, goBack);
                return;
            }
            auto const pLocale = p.getLocaleCode();
            if (!canOpenRankAdmin(p)) {
                p.sendMessage(tr("ranks.common.no_permission", pLocale));
                popNavOrFallback(p, goBack);
                return;
            }
            auto rankSvc = SksRanks::getInstance().rankService();
            if (!rankSvc) {
                popNavOrFallback(p, goBack);
                return;
            }

            std::string const targetName = getCustomString(res, "player");
            auto const        targetXuid = resolveTargetXuid(targetName);
            if (!targetXuid.has_value()) {
                p.sendMessage(fmt1(tr("ranks.common.player_not_found", pLocale), targetName));
                popNavOrFallback(p, goBack);
                return;
            }

            auto const action = getCustomIndex(res, "action");
            if (action == 0) {
                auto const assigned = rankSvc->getAssignedRankIds(*targetXuid);
                auto const active   = rankSvc->getActiveRankIds(*targetXuid);
                std::string assignedStr;
                for (size_t i = 0; i < assigned.size(); ++i) {
                    if (i > 0) assignedStr += ", ";
                    assignedStr += assigned[i];
                }
                std::string activeStr;
                for (size_t i = 0; i < active.size(); ++i) {
                    if (i > 0) activeStr += ", ";
                    activeStr += active[i];
                }
                p.sendMessage(
                    fmt2(tr("ranks.ui.player_inspect_assigned", pLocale), targetName, assignedStr.empty() ? "-" : assignedStr)
                );
                p.sendMessage(
                    fmt2(tr("ranks.ui.player_inspect_active", pLocale), targetName, activeStr.empty() ? "-" : activeStr)
                );
                popNavOrFallback(p, goBack);
                return;
            }

            if (rankIds.empty()) {
                popNavOrFallback(p, goBack);
                return;
            }
            auto const rankIdx = getCustomIndex(res, "rank");
            if (rankIdx >= rankIds.size()) {
                popNavOrFallback(p, goBack);
                return;
            }
            std::string const& rankId = rankIds[rankIdx];

            if (action == 1) {
                if (auto r = rankSvc->assignRank(*targetXuid, rankId, p.getXuid()); !r) {
                    p.sendMessage(fmt1(tr("ranks.common.error", pLocale), r.error().message()));
                    popNavOrFallback(p, goBack);
                    return;
                }
                p.sendMessage(fmt2(tr("ranks.cmd.added", pLocale), targetName, rankId));
            } else {
                if (auto r = rankSvc->revokeRank(*targetXuid, rankId); !r) {
                    p.sendMessage(fmt1(tr("ranks.common.error", pLocale), r.error().message()));
                    popNavOrFallback(p, goBack);
                    return;
                }
                p.sendMessage(fmt2(tr("ranks.cmd.removed", pLocale), targetName, rankId));
            }
            popNavOrFallback(p, goBack);
        }
    );
}

} // namespace sks::ranks
