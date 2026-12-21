#include "PCH.h"

#include "Config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <string>
#include <string_view>

#include <spdlog/spdlog.h>

namespace FashionPoliceSurvival {

    namespace {

        std::string PathToUtf8(const std::filesystem::path& path) noexcept {
            try {
                const auto u8 = path.u8string();
                return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
            } catch (...) {
                return "<path>";
            }
        }

        std::string Trim(std::string_view sv) {
            std::size_t start = 0;
            while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
                ++start;
            }
            std::size_t end = sv.size();
            while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
                --end;
            }
            return std::string(sv.substr(start, end - start));
        }

        std::string ToLower(std::string s) {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return s;
        }

        bool ParseBool(std::string_view value, bool fallback) {
            const std::string lower = ToLower(Trim(value));
            if (lower == "1" || lower == "true" || lower == "yes" || lower == "on") {
                return true;
            }
            if (lower == "0" || lower == "false" || lower == "no" || lower == "off") {
                return false;
            }
            return fallback;
        }

        float ParseFloat(std::string_view value, float fallback) {
            try {
                const float parsed = std::stof(Trim(value));
                if (std::isfinite(parsed)) {
                    return parsed;
                }
            } catch (...) {
            }
            return fallback;
        }

    }  // namespace

    BridgeConfig LoadBridgeConfig(const std::filesystem::path& dataRoot) {
        BridgeConfig cfg{};
        const auto iniPath = dataRoot / L"SKSE" / L"Plugins" / L"FashionPoliceSurvivalBridge.ini";

        std::ifstream file(iniPath);
        if (!file.is_open()) {
            spdlog::info(
                "[Config] INI not found at '{}'; using defaults (bEnableNativeWarmthHook={}, bPlayerOnly={}, fMaxArmorWarmth={:.1f})",
                PathToUtf8(iniPath),
                cfg.enableNativeWarmthHook,
                cfg.playerOnly,
                cfg.maxArmorWarmth);
            return cfg;
        }

        std::string line;
        while (std::getline(file, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            const auto commentPos = line.find_first_of(";#");
            if (commentPos != std::string::npos) {
                line.erase(commentPos);
            }
            const std::string trimmed = Trim(line);
            if (trimmed.empty() || trimmed.front() == '[') {
                continue;
            }
            const auto eqPos = trimmed.find('=');
            if (eqPos == std::string::npos) {
                continue;
            }
            const std::string key = ToLower(Trim(std::string_view(trimmed).substr(0, eqPos)));
            const std::string val = Trim(std::string_view(trimmed).substr(eqPos + 1));

            if (key == "benablenativewarmthhook") {
                cfg.enableNativeWarmthHook = ParseBool(val, cfg.enableNativeWarmthHook);
            } else if (key == "benableitemcardwarmth") {
                cfg.enableItemCardWarmth = ParseBool(val, cfg.enableItemCardWarmth);
            } else if (key == "bforceshowitemcardwarmth") {
                cfg.forceShowItemCardWarmth = ParseBool(val, cfg.forceShowItemCardWarmth);
            } else if (key == "bplayeronly") {
                cfg.playerOnly = ParseBool(val, cfg.playerOnly);
            } else if (key == "fmaxarmorwarmth") {
                cfg.maxArmorWarmth = std::clamp(ParseFloat(val, cfg.maxArmorWarmth), 0.0f, 1000.0f);
            } else if (key == "sloglevel") {
                cfg.logLevel = ToLower(val);
            }
        }

        spdlog::info(
            "[Config] Loaded '{}': bEnableNativeWarmthHook={}, bEnableItemCardWarmth={}, bForceShowItemCardWarmth={}, bPlayerOnly={}, fMaxArmorWarmth={:.1f}, sLogLevel={}",
            PathToUtf8(iniPath),
            cfg.enableNativeWarmthHook,
            cfg.enableItemCardWarmth,
            cfg.forceShowItemCardWarmth,
            cfg.playerOnly,
            cfg.maxArmorWarmth,
            cfg.logLevel);
        return cfg;
    }

}  // namespace FashionPoliceSurvival
