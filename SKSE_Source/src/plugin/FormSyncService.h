#pragma once

#include <cstdint>
#include <vector>

#include "fashion_police/core/FashionPoliceCore.h"

namespace FashionPolice {

    // Resolves TT_FashionPolice.esp TESFaction and equipment BGSKeyword records at kDataLoaded.
    void ResolvePluginForms();

    // Applies per-actor native TESFaction memberships/ranks on the Skyrim main thread if ticket is still current.
    void SyncActorFactions(
        std::uint32_t actorFormID,
        Core::EvalTicket ticket,
        const Core::ActorFactionState& desired) noexcept;

    // Applies per-armor native FP_Part_* / FP_Mat_* keywords onto TESObjectARMO on the Skyrim main thread.
    void SyncArmorKeywordsToForms(std::vector<Core::ArmorKeywordSyncItem> armorUpdates) noexcept;

}  // namespace FashionPolice
