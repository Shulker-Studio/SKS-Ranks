#include "config/RanksConfig.h"

#include "ll/api/Config.h"
#include "ll/api/i18n/I18n.h"
#include "ll/api/io/FileUtils.h"

#include "nlohmann/json.hpp"

#include <exception>
#include <mutex>
#include <string>
#include <utility>

namespace sks::ranks {

namespace {

constexpr int kDefaultPlaytimeFlushIntervalSec = 60;

bool validateJsonFile(std::filesystem::path const& path, std::string& outError) {
    auto content = ll::file_utils::readFile(path);
    if (!content) {
        outError = "failed to read file";
        return false;
    }
    if (content->empty()) {
        outError = "file is empty";
        return false;
    }

    try {
        auto parsed = nlohmann::ordered_json::parse(*content, nullptr, true, true);
        if (!parsed.is_object()) {
            outError = "root JSON value must be an object";
            return false;
        }
        return true;
    } catch (std::exception const& e) {
        outError = e.what();
        return false;
    } catch (...) {
        outError = "unknown JSON parse error";
        return false;
    }
}

void sanitizeConfig(RanksConfig& config, ll::io::Logger& logger) {
    if (config.playtimeFlushIntervalSec < 1) {
        logger.warn(
            "Invalid playtimeFlushIntervalSec ({}); falling back to {}.",
            config.playtimeFlushIntervalSec,
            kDefaultPlaytimeFlushIntervalSec
        );
        config.playtimeFlushIntervalSec = kDefaultPlaytimeFlushIntervalSec;
    }
}

bool loadConfigFile(std::filesystem::path const& configPath, RanksConfig& outConfig, ll::io::Logger& logger) {
    std::error_code ec;
    if (configPath.has_parent_path()) {
        std::filesystem::create_directories(configPath.parent_path(), ec);
        if (ec) {
            logger.warn(
                "Failed to create config directory '{}': {}",
                configPath.parent_path().string(),
                ec.message()
            );
        }
    }

    if (std::filesystem::exists(configPath)) {
        std::string parseErr;
        if (!validateJsonFile(configPath, parseErr)) {
            logger.error(
                "Invalid JSON in config '{}' ({}); leaving file untouched.",
                configPath.string(),
                parseErr
            );
            return false;
        }
    }

    RanksConfig loaded{};
    bool const  upToDate = ll::config::loadConfig(loaded, configPath);
    if (!upToDate) {
        if (!ll::config::saveConfig(loaded, configPath)) {
            logger.warn("Failed to save migrated config to '{}'", configPath.string());
        }
    }

    sanitizeConfig(loaded, logger);
    outConfig = std::move(loaded);
    return true;
}

} // namespace

RanksConfigManager::RanksConfigManager() : mI18n(std::make_unique<ll::i18n::I18n>()) {}

RanksConfigManager::~RanksConfigManager() = default;

bool RanksConfigManager::load(std::filesystem::path const& configPath, ll::io::Logger& logger) {
    try {
        RanksConfig loaded{};
        if (!loadConfigFile(configPath, loaded, logger)) {
            return false;
        }
        std::unique_lock lock{mMutex};
        mConfig = std::move(loaded);
        return true;
    } catch (std::exception const& e) {
        logger.error("Failed to load config '{}': {}", configPath.string(), e.what());
        return false;
    } catch (...) {
        logger.error("Failed to load config '{}': unknown error", configPath.string());
        return false;
    }
}

bool RanksConfigManager::reload(std::filesystem::path const& configPath, ll::io::Logger& logger) {
    try {
        RanksConfig next{};
        if (!loadConfigFile(configPath, next, logger)) {
            return false;
        }
        std::unique_lock lock{mMutex};
        mConfig = std::move(next);
        return true;
    } catch (std::exception const& e) {
        logger.error("Failed to reload config '{}': {}", configPath.string(), e.what());
        return false;
    } catch (...) {
        logger.error("Failed to reload config '{}': unknown error", configPath.string());
        return false;
    }
}

bool RanksConfigManager::loadLang(std::filesystem::path const& langDir, ll::io::Logger& logger) {
    try {
        if (!std::filesystem::exists(langDir)) {
            return true;
        }
        auto next = std::make_unique<ll::i18n::I18n>();
        if (auto res = next->load(langDir); !res) {
            logger.warn("Failed to load i18n directory '{}': {}", langDir.string(), res.error().message());
            return false;
        }
        std::unique_lock lock{mMutex};
        mI18n = std::move(next);
        return true;
    } catch (std::exception const& e) {
        logger.warn("Exception while loading i18n directory '{}': {}", langDir.string(), e.what());
        return false;
    } catch (...) {
        logger.warn("Unknown exception while loading i18n directory '{}'", langDir.string());
        return false;
    }
}

RanksConfig RanksConfigManager::get() const {
    std::shared_lock lock{mMutex};
    return mConfig;
}

std::string RanksConfigManager::translate(std::string_view key, std::string_view localeHint) const {
    std::shared_lock lock{mMutex};
    std::string_view effectiveLocale = !localeHint.empty() ? localeHint : ll::i18n::getDefaultLocaleCode();
    if (!mI18n) {
        return std::string{key};
    }
    auto value = mI18n->get(key, effectiveLocale);
    if (value.empty()) {
        return std::string{key};
    }
    return std::string{value};
}

} // namespace sks::ranks
