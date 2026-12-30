#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "fashion_police/core/FashionPoliceCore.h"

namespace FashionPolice {

    struct FormSyncDiagnosticsSnapshot {
        bool formsReady = false;
        std::size_t resolvedFactionCount = 0;
        std::size_t totalFactionCount = 0;
        std::size_t resolvedArmorKeywordCount = 0;
        std::size_t totalArmorKeywordCount = 0;
        std::size_t syncedArmorCount = 0;
        std::uint32_t mainThreadId = 0;
        bool vanillaNakedCommentsPatched = false;
        std::size_t vanillaNakedCommentsRemovedCount = 0;
        std::size_t vanillaNakedCommentsInsertedCount = 0;
    };

    // Records Skyrim's primary main thread ID for thread-affinity checks.
    // Must only be called on the real main thread (e.g. SKSEPluginLoad), never on kDataLoaded's loader thread.
    void InitMainThreadId() noexcept;

    [[nodiscard]] bool IsOnMainThread() noexcept;

    // Resolves TT_FashionPolice.esp TESFaction and equipment BGSKeyword records at kDataLoaded.
    void ResolvePluginForms();

    // Surgically replaces Target clothing/nudity conditions on vanilla WICommentNaked (0x000A8655)
    // with FP_ModestyFaction checks according to FashionPolice.ini [General] VanillaNakedComments.
    void PatchVanillaNakedComments() noexcept;

    // Read-only main-thread diagnostics helpers for `fashionpolice debug` / `fashionpolice status`.
    [[nodiscard]] FormSyncDiagnosticsSnapshot GetFormSyncDiagnostics() noexcept;
    [[nodiscard]] std::vector<std::pair<std::string_view, std::int32_t>> InspectActorActiveFactions(RE::Actor* actor);
    [[nodiscard]] std::vector<std::string_view> InspectArmorActiveKeywords(const RE::TESObjectARMO* armor);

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
