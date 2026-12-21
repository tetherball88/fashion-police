#include "PCH.h"

#include "WarmthHook.h"

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>

#include <spdlog/spdlog.h>

namespace FashionPoliceSurvival {

    namespace {

        using GetWarmthRatingFn = float (*)(const RE::Actor*);
        using WarmthCalcVisitFn = RE::BSContainer::ForEachResult (*)(void*, RE::InventoryEntryData*);

        std::atomic<FashionPolice::IFashionPoliceInterfaceV1*> g_fpApi{nullptr};
        std::atomic<bool> g_enableHook{true};
        std::atomic<bool> g_playerOnly{false};
        std::atomic<float> g_maxArmorWarmth{131.0f};
        std::atomic<bool> g_installed{false};

        GetWarmthRatingFn g_origGetWarmthRating{nullptr};
        WarmthCalcVisitFn g_origWarmthCalcVisit{nullptr};
        void* g_getWarmthTarget{nullptr};

        thread_local bool g_inWarmthHook = false;
        thread_local bool g_suppressVanillaArmorWarmth = false;

        struct ScopedFlag {
            bool& flag;
            explicit ScopedFlag(bool& target) noexcept : flag(target) { flag = true; }
            ~ScopedFlag() noexcept { flag = false; }
            ScopedFlag(const ScopedFlag&) = delete;
            ScopedFlag& operator=(const ScopedFlag&) = delete;
        };

        RE::BSContainer::ForEachResult WarmthCalcFuncVisitHook(
            void* a_visitor,
            RE::InventoryEntryData* a_entryData) {
            if (g_suppressVanillaArmorWarmth &&
                a_entryData &&
                a_entryData->object &&
                a_entryData->object->Is(RE::FormType::Armor)) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            return g_origWarmthCalcVisit(a_visitor, a_entryData);
        }

        float GetWarmthRatingHook(const RE::Actor* a_actor) {
            if (g_inWarmthHook || !g_origGetWarmthRating) {
                return g_origGetWarmthRating ? g_origGetWarmthRating(a_actor) : 0.0f;
            }

            ScopedFlag reentrancyGuard(g_inWarmthHook);

            try {
                if (!g_enableHook.load(std::memory_order_acquire) || !a_actor || a_actor->IsDeleted()) {
                    return g_origGetWarmthRating(a_actor);
                }

                auto* fpApi = g_fpApi.load(std::memory_order_acquire);
                if (!fpApi) {
                    return g_origGetWarmthRating(a_actor);
                }

                if (g_playerOnly.load(std::memory_order_acquire) && !a_actor->IsPlayerRef()) {
                    return g_origGetWarmthRating(a_actor);
                }

                const std::uint32_t formID = a_actor->GetFormID();
                if (formID == 0u) {
                    return g_origGetWarmthRating(a_actor);
                }

                FashionPolice::ActorCoverageReport report{};
                if (!fpApi->GetActorCoverage(formID, &report)) {
                    // Actor is ineligible (creature, child, beast form, mannequin, excluded) or not yet ready:
                    // preserve vanilla engine warmth calculation completely untouched.
                    return g_origGetWarmthRating(a_actor);
                }

                // Invoke vanilla Actor::GetWarmthRating while suppressing ONLY the armor items inside
                // WarmthCalcFunc::Visit. This preserves 100% of non-armor warmth bonuses (Nord/Khajiit
                // racials, torches, hot soups, Flame Cloak, SunHelm kVariable09 frost-resist warmth,
                // Starfrost meal/drunk/werewolf bonuses, etc.) without hardcoding any magic effects.
                float nonArmorWarmth = 0.0f;
                {
                    ScopedFlag suppressArmor(g_suppressVanillaArmorWarmth);
                    nonArmorWarmth = g_origGetWarmthRating(a_actor);
                }

                const float fpWarmth0to100 = std::clamp(FashionPolice::ComputeOutfitWarmth(report), 0.0f, 100.0f);
                const float maxArmorWarmth = g_maxArmorWarmth.load(std::memory_order_acquire);
                const float fpArmorWarmth = (fpWarmth0to100 / 100.0f) * maxArmorWarmth;
                const float totalWarmth = std::max(0.0f, nonArmorWarmth + fpArmorWarmth);

                spdlog::trace(
                    "[WarmthHook] Actor {:08X}: fpWarmth={:.1f}/100 -> armor={:.1f} + nonArmor={:.1f} = {:.1f}",
                    formID,
                    fpWarmth0to100,
                    fpArmorWarmth,
                    nonArmorWarmth,
                    totalWarmth);

                return totalWarmth;
            } catch (const std::exception& e) {
                spdlog::error("[WarmthHook] Exception in GetWarmthRatingHook: {}", e.what());
                return g_origGetWarmthRating(a_actor);
            } catch (...) {
                spdlog::error("[WarmthHook] Unknown exception in GetWarmthRatingHook");
                return g_origGetWarmthRating(a_actor);
            }
        }

    }  // namespace

    void WarmthHook::SetConfig(const BridgeConfig& config) noexcept {
        g_enableHook.store(config.enableNativeWarmthHook, std::memory_order_release);
        g_playerOnly.store(config.playerOnly, std::memory_order_release);
        g_maxArmorWarmth.store(config.maxArmorWarmth, std::memory_order_release);
    }

    void WarmthHook::SetFashionPoliceAPI(FashionPolice::IFashionPoliceInterfaceV1* api) noexcept {
        g_fpApi.store(api, std::memory_order_release);
    }

    bool WarmthHook::Install() noexcept {
        if (g_installed.load(std::memory_order_acquire)) {
            return true;
        }

        if (REL::Module::IsVR()) {
            spdlog::info(
                "[WarmthHook] Skyrim VR detected: native Actor::GetWarmthRating() does not exist in VR. "
                "Native hook skipped (use Papyrus FOMOD overrides for SunHelm VR / Frostfall / Frostbite / Hypothermia Plus).");
            return true;
        }

        try {
            const REL::RelocationID getWarmthId{25834, 26394};
            const std::uintptr_t getWarmthAddr = getWarmthId.address();
            if (getWarmthAddr == 0u) {
                spdlog::error("[WarmthHook] Failed to resolve Actor::GetWarmthRating Address Library ID.");
                return false;
            }

            const std::uintptr_t vtableAddr = RE::VTABLE___WarmthCalcFunc[0].address();
            if (vtableAddr == 0u) {
                spdlog::error("[WarmthHook] Failed to resolve VTABLE___WarmthCalcFunc Address Library ID.");
                return false;
            }

            const MH_STATUS initStatus = MH_Initialize();
            if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
                spdlog::error("[WarmthHook] MH_Initialize failed with status {}", static_cast<int>(initStatus));
                return false;
            }

            // 1. Hook WarmthCalcFunc::Visit (vfunc index 1 of InventoryChanges::IItemChangeVisitor)
            REL::Relocation<std::uintptr_t> warmthCalcVtbl{RE::VTABLE___WarmthCalcFunc[0]};
            const std::uintptr_t prevVisit = warmthCalcVtbl.write_vfunc(1, &WarmthCalcFuncVisitHook);
            if (prevVisit == 0u) {
                spdlog::error("[WarmthHook] Failed to hook VTABLE___WarmthCalcFunc::Visit.");
                return false;
            }
            g_origWarmthCalcVisit = reinterpret_cast<WarmthCalcVisitFn>(prevVisit);

            // 2. Detour Actor::GetWarmthRating() via MinHook
            g_getWarmthTarget = reinterpret_cast<void*>(getWarmthAddr);
            const MH_STATUS createStatus = MH_CreateHook(
                g_getWarmthTarget,
                reinterpret_cast<void*>(&GetWarmthRatingHook),
                reinterpret_cast<void**>(&g_origGetWarmthRating));
            if (createStatus != MH_OK) {
                warmthCalcVtbl.write_vfunc(1, g_origWarmthCalcVisit);
                g_origWarmthCalcVisit = nullptr;
                spdlog::error("[WarmthHook] MH_CreateHook failed with status {}", static_cast<int>(createStatus));
                return false;
            }

            const MH_STATUS enableStatus = MH_EnableHook(g_getWarmthTarget);
            if (enableStatus != MH_OK) {
                MH_RemoveHook(g_getWarmthTarget);
                warmthCalcVtbl.write_vfunc(1, g_origWarmthCalcVisit);
                g_origWarmthCalcVisit = nullptr;
                g_origGetWarmthRating = nullptr;
                spdlog::error("[WarmthHook] MH_EnableHook failed with status {}", static_cast<int>(enableStatus));
                return false;
            }

            g_installed.store(true, std::memory_order_release);
            spdlog::info(
                "[WarmthHook] Installed native warmth hooks (Actor::GetWarmthRating=0x{:X}, VTABLE___WarmthCalcFunc=0x{:X}).",
                getWarmthAddr,
                vtableAddr);
            return true;
        } catch (const std::exception& e) {
            spdlog::error("[WarmthHook] Exception during Install(): {}", e.what());
            return false;
        } catch (...) {
            spdlog::error("[WarmthHook] Unknown exception during Install().");
            return false;
        }
    }

    void WarmthHook::Shutdown() noexcept {
        if (!g_installed.exchange(false, std::memory_order_acq_rel)) {
            return;
        }
        g_fpApi.store(nullptr, std::memory_order_release);
        if (g_getWarmthTarget) {
            MH_DisableHook(g_getWarmthTarget);
            MH_RemoveHook(g_getWarmthTarget);
            g_getWarmthTarget = nullptr;
        }
        MH_Uninitialize();
    }

}  // namespace FashionPoliceSurvival
