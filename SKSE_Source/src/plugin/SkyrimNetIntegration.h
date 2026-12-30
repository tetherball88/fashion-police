#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace FashionPolice {

    struct ActorCoverageReport;

    struct SkyrimNetDiagnosticsSnapshot {
        bool initialized = false;
        bool active = false;
        bool eventsEnabled = false;
        bool customSchemaRegistered = false;
        int apiVersion = 0;
        std::size_t suppressionFactionCount = 0;
        bool resolvedOStimFaction = false;
        std::size_t activeOStimThreadCount = 0;
        bool globalSceneActive = false;
        std::size_t cachedOutfitJsonCount = 0;
        std::size_t pendingTransitionCount = 0;
    };

    // Soft-links SkyrimNet.dll if present in the current process, registers Fashion Police's
    // structured JSON outfit decorator (`fp_get_outfit_state`), registers the custom outfit-change
    // event schema (`fashion_police_outfit_change`), and subscribes to CoverageChangedCallback.
    // Safe no-op when SkyrimNet is not installed.
    void InitializeSkyrimNetIntegration() noexcept;

    // Resets per-actor cached JSON, transition baselines, and cooldowns on save load / new game
    // so initial post-load actor evaluations establish baselines without emitting spurious events.
    void OnSkyrimNetGameTransition() noexcept;

    // Refreshes the thread-safe cached SkyrimNet decorator JSON whenever an actor's coverage report
    // is committed or confirmed current (even when equipment signature is unchanged and listeners do
    // not fire), without emitting outfit-change events.
    void UpdateSkyrimNetActorOutfitState(
        std::uint32_t actorFormID,
        const ActorCoverageReport& report) noexcept;

    // Clears cached SkyrimNet state when an actor becomes ineligible (e.g. beast form),
    // excluded, or deleted.
    void OnSkyrimNetActorErased(std::uint32_t actorFormID) noexcept;

    // Resets an actor's outfit-change transition baseline when their 3D unloads so offscreen
    // outfit changes establish a fresh baseline on reload rather than firing false live events.
    void OnSkyrimNetActorUnloaded(std::uint32_t actorFormID) noexcept;

    // Returns true if SkyrimNet.dll was detected and at least one integration feature is active.
    [[nodiscard]] bool IsSkyrimNetIntegrationActive() noexcept;

    // Read-only diagnostics helpers for `fashionpolice debug` / `fashionpolice status`.
    [[nodiscard]] SkyrimNetDiagnosticsSnapshot GetSkyrimNetDiagnostics() noexcept;
    [[nodiscard]] std::string GetCachedOutfitStateJson(std::uint32_t actorFormID);

}  // namespace FashionPolice
