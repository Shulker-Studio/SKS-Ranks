#pragma once

#include <string>

class Player;

namespace sks::ranks {

void openRankMainMenu(Player& player);
void openCreateRankForm(Player& player);
void openRankDetailForm(Player& player, std::string const& rankId);
void openRankNodesForm(Player& player, std::string const& rankId);
void openEditConditionForm(Player& player, std::string const& rankId);
void openPlayerRanksForm(Player& player);

} // namespace sks::ranks
