#pragma once

#include "Config.h"
#include "FashionPoliceAPI.h"

namespace FashionPoliceSurvival {

    class WarmthHook {
    public:
        static void SetConfig(const BridgeConfig& config) noexcept;
        static void SetFashionPoliceAPI(FashionPolice::IFashionPoliceInterfaceV1* api) noexcept;
        static bool Install() noexcept;
        static void Shutdown() noexcept;
    };

}  // namespace FashionPoliceSurvival
