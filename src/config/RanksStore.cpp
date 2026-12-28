#include "config/RanksStore.h"

#include "nlohmann/json.hpp"

#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <exception>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace sks::ranks {

namespace {

using Json = nlohmann::ordered_json;

constexpr size_t kMaxJsonNestingDepth = 64;

std::atomic<uint64_t> gTempFileCounter{0};

class DepthGuardSax : public nlohmann::json_sax<Json> {
public:
    explicit DepthGuardSax(size_t maxDepth) : mMaxDepth(maxDepth) {}

    [[nodiscard]] bool        exceeded() const noexcept { return mExceeded; }
    [[nodiscard]] std::string const& errorMessage() const noexcept { return mError; }

    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t) override { return true; }
    bool number_unsigned(number_unsigned_t) override { return true; }
    bool number_float(number_float_t, string_t const&) override { return true; }
    bool string(string_t&) override { return true; }
    bool binary(binary_t&) override { return true; }
    bool key(string_t&) override { return true; }

    bool start_object(std::size_t) override { return enter(); }
    bool end_object() override { return leave(); }
    bool start_array(std::size_t) override { return enter(); }
    bool end_array() override { return leave(); }

    bool parse_error(std::size_t, std::string const&, nlohmann::detail::exception const& ex) override {
        mError = ex.what();
        return false;
    }

private:
    bool enter() {
        ++mDepth;
        if (mDepth > mMaxDepth) {
            mExceeded = true;
            mError    = "JSON nesting depth exceeds maximum allowed limit";
            return false;
        }
        return true;
    }

    bool leave() noexcept {
        if (mDepth > 0) {
            --mDepth;
        }
        return true;
    }

    size_t      mMaxDepth = 0;
    size_t      mDepth    = 0;
    bool        mExceeded = false;
    std::string mError;
};

std::string toLowerAscii(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

std::string_view trimAscii(std::string_view input) noexcept {
    while (!input.empty() && std::isspace(static_cast<unsigned char>(input.front())) != 0) {
        input.remove_prefix(1);
    }
    while (!input.empty() && std::isspace(static_cast<unsigned char>(input.back())) != 0) {
        input.remove_suffix(1);
    }
    return input;
}

bool isValidCustomConditionType(std::string_view input) noexcept {
    if (input.empty()) {
        return false;
    }
    for (char const c : input) {
        bool const ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool isBuiltinConditionType(std::string_view input) noexcept {
    return input == "none" || input == "always_active" || input == "op" || input == "playtime" || input == "dimension"
        || input == "not" || input == "and" || input == "or";
}

bool tryParseInt32(Json const& value, int32_t& out) {
    if (value.is_number_integer()) {
        auto const raw = value.get<int64_t>();
        if (raw < std::numeric_limits<int32_t>::min() || raw > std::numeric_limits<int32_t>::max()) {
            return false;
        }
        out = static_cast<int32_t>(raw);
        return true;
    }
    if (value.is_number_unsigned()) {
        auto const raw = value.get<uint64_t>();
        if (raw > static_cast<uint64_t>(std::numeric_limits<int32_t>::max())) {
            return false;
        }
        out = static_cast<int32_t>(raw);
        return true;
    }
    return false;
}

bool tryParseNonNegativeInt64(Json const& value, int64_t& out) {
    if (value.is_number_unsigned()) {
        auto const raw = value.get<uint64_t>();
        if (raw > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return false;
        }
        out = static_cast<int64_t>(raw);
        return true;
    }
    if (value.is_number_integer()) {
        auto const raw = value.get<int64_t>();
        if (raw < 0) {
            return false;
        }
        out = raw;
        return true;
    }
    return false;
}

bool parseDimensionId(Json const& value, int32_t& outDimId, std::string& outError) {
    if (tryParseInt32(value, outDimId)) {
        return true;
    }
    if (value.is_string()) {
        std::string const lowered = toLowerAscii(value.get<std::string>());
        if (lowered == "overworld" || lowered == "minecraft:overworld") {
            outDimId = 0;
            return true;
        }
        if (lowered == "nether" || lowered == "the_nether" || lowered == "minecraft:nether") {
            outDimId = 1;
            return true;
        }
        if (lowered == "end" || lowered == "the_end" || lowered == "minecraft:the_end") {
            outDimId = 2;
            return true;
        }
        outError = "unknown dimension name '" + value.get<std::string>() + "'";
        return false;
    }
    outError = "'dim_id' must be an integer or one of overworld/nether/end";
    return false;
}

bool parseCondition(
    Json const&        obj,
    size_t             depth,
    ConditionNode&     outNode,
    std::string&       outError,
    std::string const& path
) {
    if (depth > kMaxConditionDepth) {
        outError = path + ": condition recursion depth exceeds limit of " + std::to_string(kMaxConditionDepth);
        return false;
    }
    if (!obj.is_object()) {
        outError = path + ": condition must be an object";
        return false;
    }

    auto typeIt = obj.find("type");
    if (typeIt == obj.end() || !typeIt->is_string()) {
        outError = path + ": condition must contain string field 'type'";
        return false;
    }

    std::string const typeStr = toLowerAscii(typeIt->get<std::string>());
    ConditionNode     node{};

    if (typeStr == "none") {
        node.type = ConditionType::None;
    } else if (typeStr == "always_active") {
        node.type = ConditionType::AlwaysActive;
    } else if (typeStr == "op") {
        node.type = ConditionType::Op;
    } else if (typeStr == "playtime") {
        node.type = ConditionType::Playtime;
        auto secIt = obj.find("min_seconds");
        if (secIt == obj.end() || !tryParseNonNegativeInt64(*secIt, node.minSeconds)) {
            outError = path + ": 'playtime' condition requires non-negative integer 'min_seconds'";
            return false;
        }
    } else if (typeStr == "dimension") {
        node.type  = ConditionType::Dimension;
        auto dimIt = obj.find("dim_id");
        if (dimIt == obj.end()) {
            outError = path + ": 'dimension' condition requires field 'dim_id'";
            return false;
        }
        std::string dimErr;
        if (!parseDimensionId(*dimIt, node.dimId, dimErr)) {
            outError = path + ": " + dimErr;
            return false;
        }
    } else if (typeStr == "not") {
        node.type    = ConditionType::Not;
        auto childIt = obj.find("child");
        if (childIt == obj.end() || !childIt->is_object()) {
            outError = path + ": 'not' condition requires object field 'child'";
            return false;
        }
        auto child = std::make_shared<ConditionNode>();
        if (!parseCondition(*childIt, depth + 1, *child, outError, path + ".child")) {
            return false;
        }
        node.child = std::move(child);
    } else if (typeStr == "and" || typeStr == "or") {
        node.type       = (typeStr == "and") ? ConditionType::And : ConditionType::Or;
        auto childrenIt = obj.find("children");
        if (childrenIt == obj.end() || !childrenIt->is_array() || childrenIt->empty()) {
            outError = path + ": '" + typeStr + "' condition requires non-empty array field 'children'";
            return false;
        }
        node.children.reserve(childrenIt->size());
        for (size_t i = 0; i < childrenIt->size(); ++i) {
            ConditionNode childNode{};
            if (!parseCondition(
                    (*childrenIt)[i],
                    depth + 1,
                    childNode,
                    outError,
                    path + ".children[" + std::to_string(i) + "]"
                )) {
                return false;
            }
            node.children.push_back(std::move(childNode));
        }
    } else {
        if (!isValidCustomConditionType(typeStr)) {
            outError = path + ": invalid custom condition type '" + typeIt->get<std::string>()
                     + "' (must match [a-z0-9_.-]+)";
            return false;
        }
        node.type       = ConditionType::Custom;
        node.customType = typeStr;
        Json paramsObj  = Json::object();
        for (auto const& [k, v] : obj.items()) {
            if (k != "type") {
                paramsObj[k] = v;
            }
        }
        node.customParamsJson = paramsObj.dump();
    }

    outNode = std::move(node);
    return true;
}

Json serializeCondition(ConditionNode const& node) {
    Json obj = Json::object();
    switch (node.type) {
    case ConditionType::None:
        obj["type"] = "none";
        break;
    case ConditionType::AlwaysActive:
        obj["type"] = "always_active";
        break;
    case ConditionType::Op:
        obj["type"] = "op";
        break;
    case ConditionType::Playtime:
        obj["type"]        = "playtime";
        obj["min_seconds"] = node.minSeconds;
        break;
    case ConditionType::Dimension:
        obj["type"]   = "dimension";
        obj["dim_id"] = node.dimId;
        break;
    case ConditionType::Custom:
        obj["type"] = node.customType;
        if (!node.customParamsJson.empty()) {
            try {
                Json paramsObj = Json::parse(node.customParamsJson, nullptr, true, false);
                if (paramsObj.is_object()) {
                    for (auto const& [k, v] : paramsObj.items()) {
                        if (k != "type") {
                            obj[k] = v;
                        }
                    }
                }
            } catch (...) {}
        }
        break;
    case ConditionType::Not:
        obj["type"] = "not";
        if (node.child) {
            obj["child"] = serializeCondition(*node.child);
        }
        break;
    case ConditionType::And:
    case ConditionType::Or: {
        obj["type"]     = (node.type == ConditionType::And) ? "and" : "or";
        Json children   = Json::array();
        for (auto const& child : node.children) {
            children.push_back(serializeCondition(child));
        }
        obj["children"] = std::move(children);
        break;
    }
    }
    return obj;
}

std::string formatWinError(DWORD errorCode) {
    return "Win32 error " + std::to_string(errorCode);
}

} // namespace

std::unordered_map<std::string, RankDef> createDefaultRanks() {
    std::unordered_map<std::string, RankDef> ranks;

    RankDef member{};
    member.id             = "member";
    member.name           = "Member";
    member.power          = 1;
    member.condition.type = ConditionType::AlwaysActive;
    member.nodes          = {
        {"sks.ranks.name_format", std::string{"%sks_team_tag%%sks_rank_prefix%<%sks_nick|player_name%>%sks_rank_suffix%"}},
        {"sks.ranks.chat.prefix", std::string{""}},
        {"sks.ranks.chat.suffix", std::string{""}},
        {"sks.essentials.home.max", int32_t{1}},
    };
    ranks.emplace(member.id, std::move(member));

    RankDef vip{};
    vip.id             = "vip";
    vip.name           = "VIP";
    vip.power          = 50;
    vip.condition.type = ConditionType::None;
    vip.nodes          = {
        {"sks.ranks.name_format", std::string{"%sks_team_tag%%sks_rank_prefix%<&bVIP %sks_nick|player_name%&r>%sks_rank_suffix%"}},
        {"sks.essentials.home.max", int32_t{5}},
        {"sks.essentials.home.cooldown", int32_t{5}},
    };
    ranks.emplace(vip.id, std::move(vip));

    RankDef admin{};
    admin.id             = "admin";
    admin.name           = "Admin";
    admin.power          = 1000;
    admin.condition.type = ConditionType::Op;
    admin.nodes          = {
        {"sks.ranks.name_format", std::string{"%sks_team_tag%%sks_rank_prefix%<&c[Admin] %sks_nick|player_name%&r>%sks_rank_suffix%"}},
        {"sks.*", true},
        {"command.*", true},
    };
    ranks.emplace(admin.id, std::move(admin));

    return ranks;
}

RanksParseResult parseRanksJson(std::string_view jsonText) {
    RanksParseResult result{};
    if (jsonText.empty()) {
        result.error = "ranks.json is empty";
        return result;
    }

    try {
        // First pass: guard raw JSON nesting depth so deeply nested payloads cannot overflow the parser stack.
        DepthGuardSax guard{kMaxJsonNestingDepth};
        if (!Json::sax_parse(jsonText.begin(), jsonText.end(), &guard, nlohmann::detail::input_format_t::json, false)) {
            result.error = guard.errorMessage().empty() ? "invalid JSON syntax" : guard.errorMessage();
            return result;
        }

        Json root = Json::parse(jsonText, nullptr, true, false);
        if (!root.is_object()) {
            result.error = "root JSON value must be an object";
            return result;
        }

        std::unordered_map<std::string, RankDef> parsed;
        for (auto const& [rankId, rankObj] : root.items()) {
            if (rankId.empty()) {
                result.error = "rank id must not be empty";
                return result;
            }
            if (!rankObj.is_object()) {
                result.error = "rank '" + rankId + "' must be an object";
                return result;
            }

            RankDef def{};
            def.id   = rankId;
            def.name = rankId;

            if (auto nameIt = rankObj.find("name"); nameIt != rankObj.end()) {
                if (!nameIt->is_string()) {
                    result.error = "rank '" + rankId + "': field 'name' must be a string";
                    return result;
                }
                def.name = nameIt->get<std::string>();
            }

            if (auto powerIt = rankObj.find("power"); powerIt != rankObj.end()) {
                if (!tryParseInt32(*powerIt, def.power)) {
                    result.error = "rank '" + rankId + "': field 'power' must be a 32-bit integer";
                    return result;
                }
            }

            if (auto condIt = rankObj.find("condition"); condIt != rankObj.end() && !condIt->is_null()) {
                if (!parseCondition(*condIt, 1, def.condition, result.error, "rank '" + rankId + "'.condition")) {
                    return result;
                }
            }

            if (auto nodesIt = rankObj.find("nodes"); nodesIt != rankObj.end()) {
                if (!nodesIt->is_object()) {
                    result.error = "rank '" + rankId + "': field 'nodes' must be an object";
                    return result;
                }
                for (auto const& [nodeKey, nodeVal] : nodesIt->items()) {
                    if (nodeKey.empty()) {
                        result.error = "rank '" + rankId + "': node key must not be empty";
                        return result;
                    }
                    if (nodeVal.is_boolean()) {
                        def.nodes.emplace(nodeKey, nodeVal.get<bool>());
                    } else if (nodeVal.is_string()) {
                        def.nodes.emplace(nodeKey, nodeVal.get<std::string>());
                    } else {
                        int32_t intVal = 0;
                        if (!tryParseInt32(nodeVal, intVal)) {
                            result.error = "rank '" + rankId + "': node '" + nodeKey
                                         + "' must be a bool, 32-bit integer, or string";
                            return result;
                        }
                        def.nodes.emplace(nodeKey, intVal);
                    }
                }
            }

            parsed.emplace(rankId, std::move(def));
        }

        result.ok    = true;
        result.ranks = std::move(parsed);
        return result;
    } catch (std::exception const& e) {
        result.error = e.what();
        return result;
    } catch (...) {
        result.error = "unknown error while parsing ranks.json";
        return result;
    }
}

bool parseSingleConditionJson(std::string_view jsonText, ConditionNode& outNode, std::string& outError) {
    auto const trimmed = trimAscii(jsonText);
    if (trimmed.empty()) {
        outError = "condition JSON is empty";
        return false;
    }

    try {
        DepthGuardSax guard{kMaxJsonNestingDepth};
        if (!Json::sax_parse(trimmed.begin(), trimmed.end(), &guard, nlohmann::detail::input_format_t::json, false)) {
            outError = guard.errorMessage().empty() ? "invalid condition JSON syntax" : guard.errorMessage();
            return false;
        }

        Json root = Json::parse(trimmed, nullptr, true, false);
        return parseCondition(root, 1, outNode, outError, "condition");
    } catch (std::exception const& e) {
        outError = e.what();
        return false;
    } catch (...) {
        outError = "unknown error while parsing condition JSON";
        return false;
    }
}

bool parseConditionExpression(std::string_view expr, ConditionNode& outNode, std::string& outError) {
    auto const trimmed = trimAscii(expr);
    if (trimmed.empty()) {
        outError = "condition expression must not be empty";
        return false;
    }

    if (trimmed.front() == '{') {
        return parseSingleConditionJson(trimmed, outNode, outError);
    }

    std::string const lowered = toLowerAscii(trimmed);
    size_t const      sepPos  = trimmed.find_first_of(": \t");
    if (sepPos == std::string_view::npos) {
        if (lowered == "none") {
            outNode      = ConditionNode{};
            outNode.type = ConditionType::None;
            return true;
        }
        if (lowered == "always_active") {
            outNode      = ConditionNode{};
            outNode.type = ConditionType::AlwaysActive;
            return true;
        }
        if (lowered == "op") {
            outNode      = ConditionNode{};
            outNode.type = ConditionType::Op;
            return true;
        }
        if (lowered == "playtime" || lowered == "dimension") {
            outError = "condition '" + lowered + "' requires a value";
            return false;
        }
        if (lowered == "not" || lowered == "and" || lowered == "or") {
            outError = "condition '" + lowered + "' requires a JSON object";
            return false;
        }
        if (isValidCustomConditionType(lowered)) {
            outNode                  = ConditionNode{};
            outNode.type             = ConditionType::Custom;
            outNode.customType       = lowered;
            outNode.customParamsJson = "{}";
            return true;
        }
        outError = "invalid condition expression '" + std::string{trimmed} + "'";
        return false;
    }

    std::string const key = toLowerAscii(trimmed.substr(0, sepPos));
    auto const        arg = trimAscii(trimmed.substr(sepPos + 1));
    if (arg.empty()) {
        outError = "condition '" + key + "' requires a value";
        return false;
    }

    if (key == "playtime") {
        int64_t     seconds = 0;
        auto const* begin   = arg.data();
        auto const* end     = arg.data() + arg.size();
        auto const  res     = std::from_chars(begin, end, seconds, 10);
        if (res.ec != std::errc{} || res.ptr != end || seconds < 0) {
            outError = "'playtime' requires a non-negative integer number of seconds";
            return false;
        }
        outNode            = ConditionNode{};
        outNode.type       = ConditionType::Playtime;
        outNode.minSeconds = seconds;
        return true;
    }

    if (key == "dimension") {
        int32_t           dimId    = 0;
        std::string const argLower = toLowerAscii(arg);
        if (argLower == "overworld" || argLower == "minecraft:overworld") {
            dimId = 0;
        } else if (argLower == "nether" || argLower == "the_nether" || argLower == "minecraft:nether") {
            dimId = 1;
        } else if (argLower == "end" || argLower == "the_end" || argLower == "minecraft:the_end") {
            dimId = 2;
        } else {
            auto const* begin = arg.data();
            auto const* end   = arg.data() + arg.size();
            auto const  res   = std::from_chars(begin, end, dimId, 10);
            if (res.ec != std::errc{} || res.ptr != end) {
                outError = "invalid dimension '" + std::string{arg} + "' (use 0/1/2 or overworld/nether/end)";
                return false;
            }
        }
        outNode       = ConditionNode{};
        outNode.type  = ConditionType::Dimension;
        outNode.dimId = dimId;
        return true;
    }

    if (isBuiltinConditionType(key)) {
        outError = "condition '" + key + "' does not accept a shorthand value";
        return false;
    }

    if (isValidCustomConditionType(key)) {
        Json paramsObj           = Json::object();
        paramsObj["value"]       = std::string{arg};
        outNode                  = ConditionNode{};
        outNode.type             = ConditionType::Custom;
        outNode.customType       = key;
        outNode.customParamsJson = paramsObj.dump();
        return true;
    }

    outError = "invalid custom condition key '" + key + "' (must match [a-z0-9_.-]+)";
    return false;
}

std::string serializeConditionJson(ConditionNode const& node) {
    return serializeCondition(node).dump();
}

NodeValue parseNodeValueAuto(std::string_view raw) {
    auto const trimmed = trimAscii(raw);
    if (trimmed.size() >= 2 && trimmed.front() == '"' && trimmed.back() == '"') {
        return std::string{trimmed.substr(1, trimmed.size() - 2)};
    }

    std::string const lowered = toLowerAscii(trimmed);
    if (lowered == "true") {
        return true;
    }
    if (lowered == "false") {
        return false;
    }

    if (!trimmed.empty()) {
        int32_t     intVal = 0;
        auto const* begin  = trimmed.data();
        auto const* end    = trimmed.data() + trimmed.size();
        auto const  res    = std::from_chars(begin, end, intVal, 10);
        if (res.ec == std::errc{} && res.ptr == end) {
            return intVal;
        }
    }

    return std::string{raw};
}

std::string formatNodeValue(NodeValue const& value) {
    if (auto const* b = std::get_if<bool>(&value)) {
        return *b ? "true" : "false";
    }
    if (auto const* i = std::get_if<int32_t>(&value)) {
        return std::to_string(*i);
    }
    if (auto const* s = std::get_if<std::string>(&value)) {
        return *s;
    }
    return {};
}

std::string serializeRanksJson(std::unordered_map<std::string, RankDef> const& ranks) {
    std::vector<RankDef const*> sorted;
    sorted.reserve(ranks.size());
    for (auto const& [_, def] : ranks) {
        sorted.push_back(&def);
    }
    std::sort(sorted.begin(), sorted.end(), [](RankDef const* lhs, RankDef const* rhs) {
        if (lhs->power != rhs->power) {
            return lhs->power < rhs->power;
        }
        return lhs->id < rhs->id;
    });

    Json root = Json::object();
    for (auto const* def : sorted) {
        Json rankObj    = Json::object();
        rankObj["name"] = def->name;
        rankObj["power"] = def->power;
        if (def->condition.type != ConditionType::None) {
            rankObj["condition"] = serializeCondition(def->condition);
        }

        std::vector<std::string const*> nodeKeys;
        nodeKeys.reserve(def->nodes.size());
        for (auto const& [key, _] : def->nodes) {
            nodeKeys.push_back(&key);
        }
        std::sort(nodeKeys.begin(), nodeKeys.end(), [](std::string const* lhs, std::string const* rhs) {
            return *lhs < *rhs;
        });

        Json nodesObj = Json::object();
        for (auto const* key : nodeKeys) {
            auto const& val = def->nodes.at(*key);
            if (auto const* b = std::get_if<bool>(&val)) {
                nodesObj[*key] = *b;
            } else if (auto const* i = std::get_if<int32_t>(&val)) {
                nodesObj[*key] = *i;
            } else if (auto const* s = std::get_if<std::string>(&val)) {
                nodesObj[*key] = *s;
            }
        }
        rankObj["nodes"] = std::move(nodesObj);
        root[def->id]    = std::move(rankObj);
    }

    return root.dump(2) + "\n";
}

bool saveRanksFileAtomic(
    std::filesystem::path const&                    path,
    std::unordered_map<std::string, RankDef> const& ranks,
    std::string&                                    outError
) {
    try {
        std::error_code ec;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
            if (ec) {
                outError = "failed to create parent directory: " + ec.message();
                return false;
            }
        }

        std::string const serialized = serializeRanksJson(ranks);
        auto const        tmpSuffix  = ".tmp." + std::to_string(gTempFileCounter.fetch_add(1, std::memory_order_relaxed));
        auto const        tmpPath    = std::filesystem::path{path.native() + std::wstring{tmpSuffix.begin(), tmpSuffix.end()}};

        {
            std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                outError = "failed to open temporary file for writing";
                return false;
            }
            ofs.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
            ofs.flush();
            if (!ofs.good()) {
                ofs.close();
                std::filesystem::remove(tmpPath, ec);
                outError = "failed to write temporary file";
                return false;
            }
        }

        if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DWORD const err = GetLastError();
            std::filesystem::remove(tmpPath, ec);
            outError = "atomic replace failed: " + formatWinError(err);
            return false;
        }

        return true;
    } catch (std::exception const& e) {
        outError = e.what();
        return false;
    } catch (...) {
        outError = "unknown error while saving ranks.json";
        return false;
    }
}

RanksParseResult loadOrCreateRanksFile(std::filesystem::path const& path) {
    RanksParseResult result{};
    try {
        if (!std::filesystem::exists(path)) {
            auto        defaults = createDefaultRanks();
            std::string saveErr;
            if (!saveRanksFileAtomic(path, defaults, saveErr)) {
                result.error = "failed to create default ranks.json: " + saveErr;
                return result;
            }
            result.ok    = true;
            result.ranks = std::move(defaults);
            return result;
        }

        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) {
            result.error = "failed to open ranks.json for reading";
            return result;
        }
        std::ostringstream oss;
        oss << ifs.rdbuf();
        if (!ifs.good() && !ifs.eof()) {
            result.error = "failed to read ranks.json";
            return result;
        }
        return parseRanksJson(oss.str());
    } catch (std::exception const& e) {
        result.error = e.what();
        return result;
    } catch (...) {
        result.error = "unknown error while loading ranks.json";
        return result;
    }
}

} // namespace sks::ranks
