#pragma once

#include <filesystem>
#include <string>

namespace FashionPoliceSurvival {

    struct BridgeConfig {
        bool enableNativeWarmthHook{true};
        bool enableItemCardWarmth{true};
        bool forceShowItemCardWarmth{false};
        bool playerOnly{false};
        float maxArmorWarmth{131.0f};
        std::string logLevel{"info"};
    };

    BridgeConfig LoadBridgeConfig(const std::filesystem::path& dataRoot);

}  // namespace FashionPoliceSurvival
