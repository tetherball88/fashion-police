#pragma once

#include <cstdint>

namespace FashionPolice {

    // Soft-links SkyrimNet.dll if present in the current process, registers Fashion Police's
    // structured JSON outfit decorator (`fp_get_outfit_state`), registers the custom outfit-change
    // event schema (`fashion_police_outfit_change`), and subscribes to CoverageChangedCallback.
    // Safe no-op when SkyrimNet is not installed.
    void InitializeSkyrimNetIntegration() noexcept;

    // Resets per-actor cached JSON, transition baselines, and cooldowns on save load / new game
    // so initial post-load actor evaluations establish baselines without emitting spurious events.
    void OnSkyrimNetGameTransition() noexcept;

    // Invalidates cached SkyrimNet decorator JSON when an actor's coverage report is marked dirty
    // so subsequent queries do not serve stale pre-invalidation state.
    void OnSkyrimNetActorInvalidated(std::uint32_t actorFormID) noexcept;

    // Clears cached SkyrimNet state when an actor becomes ineligible (e.g. beast form),
    // excluded, or deleted.
    void OnSkyrimNetActorErased(std::uint32_t actorFormID) noexcept;

    // Resets an actor's outfit-change transition baseline when their 3D unloads so offscreen
    // outfit changes establish a fresh baseline on reload rather than firing false live events.
    void OnSkyrimNetActorUnloaded(std::uint32_t actorFormID) noexcept;

    // Returns true if SkyrimNet.dll was detected and at least one integration feature is active.
    [[nodiscard]] bool IsSkyrimNetIntegrationActive() noexcept;

}  // namespace FashionPolice
