#pragma once

#include "Config.h"
#include "FashionPoliceAPI.h"

namespace FashionPoliceSurvival {

    class WarmthHook {
    public:
        static void SetConfig(const BridgeConfig& config) noexcept;
        static void SetFashionPoliceAPI(
            FashionPolice::IFashionPoliceInterfaceV1* apiV1,
            FashionPolice::IFashionPoliceInterfaceV2* apiV2) noexcept;
        static void OnDataLoaded() noexcept;
        static bool Install() noexcept;
        static void Shutdown() noexcept;
    };

}  // namespace FashionPoliceSurvival
