#pragma once

#include <cstdint>
#include <vector>

#include "fashion_police/core/FashionPoliceCore.h"

namespace FashionPolice {

    // Records the Skyrim main thread ID for thread-affinity checks.
    void InitMainThreadId() noexcept;

    [[nodiscard]] bool IsOnMainThread() noexcept;

    // Resolves TT_FashionPolice.esp TESFaction and equipment BGSKeyword records at kDataLoaded.
    void ResolvePluginForms();

    // Direct main-thread execution helpers (caller must already be on the Skyrim main thread).
    void ApplyActorFactionsDirectOnMainThread(
        std::uint32_t actorFormID,
        const Core::ActorFactionState& desired) noexcept;

    void ApplyArmorKeywordsDirectOnMainThread(
        const std::vector<Core::ArmorKeywordSyncItem>& armorUpdates) noexcept;

    // Strips all FP_* runtime factions from an actor (e.g. after Werewolf/Vampire Lord transformation
    // or exclusion config update). Dispatches to the main thread if called off-thread.
    void ClearActorFactions(std::uint32_t actorFormID) noexcept;

    // Applies per-actor native TESFaction memberships/ranks on the Skyrim main thread if ticket is still current.
    void SyncActorFactions(
        std::uint32_t actorFormID,
        Core::EvalTicket ticket,
        const Core::ActorFactionState& desired) noexcept;

    // Monotonically applies intrinsic FP_* keywords onto TESObjectARMO forms on the Skyrim main thread.
    void SyncArmorKeywordsToForms(std::vector<Core::ArmorKeywordSyncItem> armorUpdates) noexcept;

}  // namespace FashionPolice
