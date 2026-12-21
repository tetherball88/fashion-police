#include "PCH.h"

#include "WarmthHook.h"

#include <MinHook.h>
#ifdef GetObject
#undef GetObject
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <exception>

#include <spdlog/spdlog.h>

namespace FashionPoliceSurvival {

    namespace {

        using GetWarmthRatingFn = float (*)(const RE::Actor*);
        using WarmthCalcVisitFn = RE::BSContainer::ForEachResult (*)(void*, RE::InventoryEntryData*);
        using ItemCardSetItemFn = void (*)(RE::ItemCard*, const RE::InventoryEntryData*, bool);
        using ItemCardSetFormFn = void (*)(RE::ItemCard*, const RE::TESForm*);

        std::atomic<FashionPolice::IFashionPoliceInterfaceV1*> g_fpApiV1{nullptr};
        std::atomic<FashionPolice::IFashionPoliceInterfaceV2*> g_fpApiV2{nullptr};
        std::atomic<RE::TESGlobal*> g_sunHelmColdActive{nullptr};

        std::atomic<bool> g_enableHook{true};
        std::atomic<bool> g_enableItemCard{true};
        std::atomic<bool> g_forceShowItemCard{false};
        std::atomic<bool> g_playerOnly{false};
        std::atomic<float> g_maxArmorWarmth{131.0f};
        std::atomic<bool> g_installed{false};

        GetWarmthRatingFn g_origGetWarmthRating{nullptr};
        WarmthCalcVisitFn g_origWarmthCalcVisit{nullptr};
        ItemCardSetItemFn g_origItemCardSetItem{nullptr};
        ItemCardSetFormFn g_origItemCardSetForm{nullptr};

        void* g_getWarmthTarget{nullptr};
        void* g_itemCardSetItemTarget{nullptr};
        void* g_itemCardSetFormTarget{nullptr};

        thread_local bool g_inWarmthHook = false;
        thread_local bool g_suppressVanillaArmorWarmth = false;
        thread_local std::uint32_t g_itemCardHookDepth = 0u;

        struct ScopedFlag {
            bool& flag;
            explicit ScopedFlag(bool& target) noexcept : flag(target) { flag = true; }
            ~ScopedFlag() noexcept { flag = false; }
            ScopedFlag(const ScopedFlag&) = delete;
            ScopedFlag& operator=(const ScopedFlag&) = delete;
        };

        struct ScopedDepth {
            std::uint32_t& depth;
            explicit ScopedDepth(std::uint32_t& target) noexcept : depth(target) { ++depth; }
            ~ScopedDepth() noexcept { --depth; }
            ScopedDepth(const ScopedDepth&) = delete;
            ScopedDepth& operator=(const ScopedDepth&) = delete;
        };

        bool IsCcSurvivalModeEnabled() noexcept {
            if (auto* dobj = RE::BGSDefaultObjectManager::GetSingleton()) {
                if (auto** smEnabled = dobj->GetObject<RE::TESGlobal>(RE::DefaultObjectID::kSurvivalModeEnabled);
                    smEnabled && *smEnabled && (*smEnabled)->value != 0.0f) {
                    return true;
                }
            }
            return false;
        }

        bool IsSurvivalWarmthUiActive() noexcept {
            if (g_forceShowItemCard.load(std::memory_order_acquire)) {
                return true;
            }
            if (IsCcSurvivalModeEnabled()) {
                return true;
            }
            if (const auto* shCold = g_sunHelmColdActive.load(std::memory_order_acquire);
                shCold && shCold->value != 0.0f) {
                return true;
            }
            return false;
        }

        // ItemCard::obj is reused across hovers for the lifetime of a menu. When CC Survival Mode
        // is off (e.g., SunHelm or bForceShowItemCardWarmth), Skyrim's native ItemCard::SetItem does
        // not reset "warmth" or "warmthChange", so we must clear any previously injected members
        // whenever hovering a non-armor, shield, or non-garment item.
        void ClearStaleCustomItemCardWarmth(RE::ItemCard* a_card) noexcept {
            if (!a_card || !a_card->obj.IsObject() || IsCcSurvivalModeEnabled()) {
                return;
            }
            try {
                if (a_card->obj.HasMember("warmth")) {
                    a_card->obj.DeleteMember("warmth");
                }
                if (a_card->obj.HasMember("warmthChange")) {
                    a_card->obj.DeleteMember("warmthChange");
                }
            } catch (...) {
            }
        }

        void ApplyItemCardWarmth(RE::ItemCard* a_card, const RE::TESForm* a_form) noexcept {
            if (!g_enableItemCard.load(std::memory_order_acquire) || !a_card || !a_card->obj.IsObject()) {
                return;
            }
            if (!a_form || !a_form->Is(RE::FormType::Armor)) {
                ClearStaleCustomItemCardWarmth(a_card);
                return;
            }

            try {
                auto* fpApiV2 = g_fpApiV2.load(std::memory_order_acquire);
                if (!fpApiV2) {
                    return;
                }
                const auto* armor = a_form->As<RE::TESObjectARMO>();
                if (!armor || armor->IsShield() || !IsSurvivalWarmthUiActive()) {
                    ClearStaleCustomItemCardWarmth(a_card);
                    return;
                }

                const auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || player->IsDeleted()) {
                    ClearStaleCustomItemCardWarmth(a_card);
                    return;
                }

                FashionPolice::ArmorWarmthPreview preview{};
                if (!fpApiV2->PreviewArmorWarmth(player->GetFormID(), armor->GetFormID(), &preview)) {
                    ClearStaleCustomItemCardWarmth(a_card);
                    return;
                }

                const double maxArmorWarmth =
                    static_cast<double>(g_maxArmorWarmth.load(std::memory_order_acquire));
                const double standaloneWarmth =
                    std::round((static_cast<double>(preview.standaloneWarmth0to100) / 100.0) * maxArmorWarmth);
                // Match Skyrim & SkyUI armorChange/damageChange equip-comparison semantics: if the
                // player is already wearing this base TESObjectARMO (either hovering the equipped item
                // itself or an unequipped duplicate in a shop, chest, or smithing recipe), equipping
                // it in place of its conflicting slots produces zero net warmth change.
                const double deltaWarmth = preview.alreadyEquipped
                    ? 0.0
                    : std::round(
                          ((static_cast<double>(preview.swappedOutfitWarmth0to100) -
                            static_cast<double>(preview.currentOutfitWarmth0to100)) /
                           100.0) *
                          maxArmorWarmth);

                a_card->obj.SetMember("warmth", RE::GFxValue(standaloneWarmth));
                a_card->obj.SetMember("warmthChange", RE::GFxValue(deltaWarmth));

                spdlog::trace(
                    "[ItemCard] Armor {:08X}: standalone={:.0f} (fp={:.1f}), delta={:+.0f} ({:.1f} -> {:.1f}, equipped={})",
                    armor->GetFormID(),
                    standaloneWarmth,
                    preview.standaloneWarmth0to100,
                    deltaWarmth,
                    preview.currentOutfitWarmth0to100,
                    preview.swappedOutfitWarmth0to100,
                    preview.alreadyEquipped);
            } catch (const std::exception& e) {
                spdlog::error("[ItemCard] Exception in ApplyItemCardWarmth: {}", e.what());
            } catch (...) {
                spdlog::error("[ItemCard] Unknown exception in ApplyItemCardWarmth");
            }
        }

        void ItemCardSetItemHook(
            RE::ItemCard* a_card,
            const RE::InventoryEntryData* a_item,
            bool a_ignoreStolen) {
            ScopedDepth depthGuard(g_itemCardHookDepth);
            if (g_origItemCardSetItem) {
                g_origItemCardSetItem(a_card, a_item, a_ignoreStolen);
            }
            if (g_itemCardHookDepth == 1u) {
                ApplyItemCardWarmth(a_card, a_item ? a_item->object : nullptr);
            }
        }

        void ItemCardSetFormHook(RE::ItemCard* a_card, const RE::TESForm* a_form) {
            ScopedDepth depthGuard(g_itemCardHookDepth);
            if (g_origItemCardSetForm) {
                g_origItemCardSetForm(a_card, a_form);
            }
            if (g_itemCardHookDepth == 1u) {
                ApplyItemCardWarmth(a_card, a_form);
            }
        }

        RE::BSContainer::ForEachResult WarmthCalcFuncVisitHook(
            void* a_visitor,
            RE::InventoryEntryData* a_entryData) {
            if (g_suppressVanillaArmorWarmth &&
                a_entryData &&
                a_entryData->object &&
                a_entryData->object->Is(RE::FormType::Armor)) {
                if (const auto* armo = a_entryData->object->As<RE::TESObjectARMO>(); armo && !armo->IsShield()) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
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

                auto* fpApi = g_fpApiV1.load(std::memory_order_acquire);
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
                    return g_origGetWarmthRating(a_actor);
                }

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

        bool InstallOptionalDetour(void* target, void* detour, void** origOut, const char* label) {
            if (!target) {
                spdlog::warn("[WarmthHook] Address unavailable for {}; skipping.", label);
                return false;
            }
            const MH_STATUS createSt = MH_CreateHook(target, detour, origOut);
            if (createSt != MH_OK) {
                spdlog::warn("[WarmthHook] MH_CreateHook({}) failed: {}", label, static_cast<int>(createSt));
                return false;
            }
            const MH_STATUS enableSt = MH_EnableHook(target);
            if (enableSt != MH_OK) {
                MH_RemoveHook(target);
                *origOut = nullptr;
                spdlog::warn("[WarmthHook] MH_EnableHook({}) failed: {}", label, static_cast<int>(enableSt));
                return false;
            }
            return true;
        }

    }  // namespace

    void WarmthHook::SetConfig(const BridgeConfig& config) noexcept {
        g_enableHook.store(config.enableNativeWarmthHook, std::memory_order_release);
        g_enableItemCard.store(config.enableItemCardWarmth, std::memory_order_release);
        g_forceShowItemCard.store(config.forceShowItemCardWarmth, std::memory_order_release);
        g_playerOnly.store(config.playerOnly, std::memory_order_release);
        g_maxArmorWarmth.store(config.maxArmorWarmth, std::memory_order_release);
    }

    void WarmthHook::SetFashionPoliceAPI(
        FashionPolice::IFashionPoliceInterfaceV1* apiV1,
        FashionPolice::IFashionPoliceInterfaceV2* apiV2) noexcept {
        g_fpApiV1.store(apiV1, std::memory_order_release);
        g_fpApiV2.store(apiV2, std::memory_order_release);
    }

    void WarmthHook::OnDataLoaded() noexcept {
        try {
            // TESGlobal records always retain their runtime EditorID in memory in vanilla Skyrim,
            // so resolving "_SHColdActive" by EditorID works even if SunHelmSurvival.esp is
            // ESL-compacted (ESPFE) or merged.
            RE::TESGlobal* shCold = RE::TESForm::LookupByEditorID<RE::TESGlobal>("_SHColdActive");
            if (!shCold) {
                if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                    for (RE::TESGlobal* candidate : dh->GetFormArray<RE::TESGlobal>()) {
                        if (!candidate) {
                            continue;
                        }
                        const char* edid = candidate->GetFormEditorID();
                        if (edid && std::string_view{edid} == "_SHColdActive") {
                            shCold = candidate;
                            break;
                        }
                    }
                }
            }
            if (shCold) {
                g_sunHelmColdActive.store(shCold, std::memory_order_release);
                spdlog::info("[WarmthHook] Detected SunHelm _SHColdActive global ({:08X}).", shCold->GetFormID());
            }
        } catch (...) {
        }
    }

    bool WarmthHook::Install() noexcept {
        if (g_installed.load(std::memory_order_acquire)) {
            return true;
        }

        if (REL::Module::IsVR()) {
            spdlog::info(
                "[WarmthHook] Skyrim VR detected: native Actor::GetWarmthRating() and SE/AE ItemCard warmth hooks skipped "
                "(use Papyrus FOMOD overrides for SunHelm VR / Frostfall / Frostbite / Hypothermia Plus).");
            return true;
        }

        try {
            const MH_STATUS initStatus = MH_Initialize();
            if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
                spdlog::error("[WarmthHook] MH_Initialize failed with status {}", static_cast<int>(initStatus));
                return false;
            }

            if (g_enableHook.load(std::memory_order_acquire)) {
                const std::uintptr_t getWarmthAddr = REL::RelocationID{25834, 26394}.address();
                const std::uintptr_t vtableAddr = RE::VTABLE___WarmthCalcFunc[0].address();
                if (getWarmthAddr != 0u && vtableAddr != 0u) {
                    REL::Relocation<std::uintptr_t> warmthCalcVtbl{RE::VTABLE___WarmthCalcFunc[0]};
                    const std::uintptr_t prevVisit = warmthCalcVtbl.write_vfunc(1, &WarmthCalcFuncVisitHook);
                    if (prevVisit != 0u) {
                        g_origWarmthCalcVisit = reinterpret_cast<WarmthCalcVisitFn>(prevVisit);
                        g_getWarmthTarget = reinterpret_cast<void*>(getWarmthAddr);
                        if (InstallOptionalDetour(
                                g_getWarmthTarget,
                                reinterpret_cast<void*>(&GetWarmthRatingHook),
                                reinterpret_cast<void**>(&g_origGetWarmthRating),
                                "Actor::GetWarmthRating")) {
                            spdlog::info(
                                "[WarmthHook] Installed Actor::GetWarmthRating (0x{:X}) + WarmthCalcFunc (0x{:X}).",
                                getWarmthAddr,
                                vtableAddr);
                        } else {
                            warmthCalcVtbl.write_vfunc(1, g_origWarmthCalcVisit);
                            g_origWarmthCalcVisit = nullptr;
                            g_getWarmthTarget = nullptr;
                        }
                    }
                } else {
                    spdlog::error("[WarmthHook] Failed to resolve Actor::GetWarmthRating or VTABLE___WarmthCalcFunc.");
                }
            }

            if (g_enableItemCard.load(std::memory_order_acquire)) {
                const std::uintptr_t setItemAddr = REL::RelocationID{51019, 51897}.address();
                const std::uintptr_t setFormAddr = REL::RelocationID{51020, 51898}.address();

                g_itemCardSetItemTarget = reinterpret_cast<void*>(setItemAddr);
                if (InstallOptionalDetour(
                        g_itemCardSetItemTarget,
                        reinterpret_cast<void*>(&ItemCardSetItemHook),
                        reinterpret_cast<void**>(&g_origItemCardSetItem),
                        "ItemCard::SetItem")) {
                    spdlog::info("[WarmthHook] Installed ItemCard::SetItem hook (0x{:X}).", setItemAddr);
                } else {
                    g_itemCardSetItemTarget = nullptr;
                }

                g_itemCardSetFormTarget = reinterpret_cast<void*>(setFormAddr);
                if (InstallOptionalDetour(
                        g_itemCardSetFormTarget,
                        reinterpret_cast<void*>(&ItemCardSetFormHook),
                        reinterpret_cast<void**>(&g_origItemCardSetForm),
                        "ItemCard::SetForm")) {
                    spdlog::info("[WarmthHook] Installed ItemCard::SetForm hook (0x{:X}).", setFormAddr);
                } else {
                    g_itemCardSetFormTarget = nullptr;
                }
            }

            g_installed.store(true, std::memory_order_release);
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
        g_fpApiV1.store(nullptr, std::memory_order_release);
        g_fpApiV2.store(nullptr, std::memory_order_release);
        for (void** targetPtr : {&g_getWarmthTarget, &g_itemCardSetItemTarget, &g_itemCardSetFormTarget}) {
            if (*targetPtr) {
                MH_DisableHook(*targetPtr);
                MH_RemoveHook(*targetPtr);
                *targetPtr = nullptr;
            }
        }
        if (g_origWarmthCalcVisit != nullptr && !REL::Module::IsVR()) {
            const std::uintptr_t vtableAddr = RE::VTABLE___WarmthCalcFunc[0].address();
            if (vtableAddr != 0u) {
                const auto* slots = reinterpret_cast<const std::uintptr_t*>(vtableAddr);
                if (slots[1] == reinterpret_cast<std::uintptr_t>(&WarmthCalcFuncVisitHook)) {
                    REL::Relocation<std::uintptr_t> warmthCalcVtbl{RE::VTABLE___WarmthCalcFunc[0]};
                    warmthCalcVtbl.write_vfunc(1, g_origWarmthCalcVisit);
                }
            }
            g_origWarmthCalcVisit = nullptr;
        }
        MH_Uninitialize();
    }

}  // namespace FashionPoliceSurvival
