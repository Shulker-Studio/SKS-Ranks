#pragma once

#include "ll/api/io/Logger.h"

#include <filesystem>
#include <memory>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace ll::i18n {
class I18n;
}

namespace sks::ranks {

struct RanksConfig {
    int  version                  = 1;
    bool enableChatFormat         = true;
    bool enableCommandPerms       = true;
    bool enableVanillaCommandHook = false;
    int  playtimeFlushIntervalSec = 60;
};

class RanksConfigManager {
public:
    RanksConfigManager();
    ~RanksConfigManager();

    RanksConfigManager(RanksConfigManager const&)            = delete;
    RanksConfigManager(RanksConfigManager&&)                 = delete;
    RanksConfigManager& operator=(RanksConfigManager const&) = delete;
    RanksConfigManager& operator=(RanksConfigManager&&)      = delete;

    bool load(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool reload(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool loadLang(std::filesystem::path const& langDir, ll::io::Logger& logger);

    [[nodiscard]] RanksConfig get() const;
    [[nodiscard]] std::string translate(std::string_view key, std::string_view localeHint = {}) const;

private:
    mutable std::shared_mutex       mMutex;
    RanksConfig                     mConfig;
    std::unique_ptr<ll::i18n::I18n> mI18n;
};

} // namespace sks::ranks
