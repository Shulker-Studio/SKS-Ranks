#include "mod/SksRanks.h"

#include "ll/api/mod/RegisterHelper.h"

namespace sks::ranks {

SksRanks& SksRanks::getInstance() {
    static SksRanks instance;
    return instance;
}

bool SksRanks::load() {
    getSelf().getLogger().debug("Loading...");
    // Code for loading the mod goes here.
    return true;
}

bool SksRanks::enable() {
    getSelf().getLogger().debug("Enabling...");
    // Code for enabling the mod goes here.
    return true;
}

bool SksRanks::disable() {
    getSelf().getLogger().debug("Disabling...");
    // Code for disabling the mod goes here.
    return true;
}

} // namespace sks::ranks

LL_REGISTER_MOD(sks::ranks::SksRanks, sks::ranks::SksRanks::getInstance());
