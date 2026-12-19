#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "fashion_police/core/FashionPoliceCore.h"

namespace FashionPolice {

    struct ExtractedActorEquipment {
        bool validActor = false;
        bool isFemale = true;
        std::uint32_t raceFormID = 0;
        Core::BodyGridAssetPaths bodyGridPaths{};
        Core::OpaqueBodyGridPtr bodyGrid;
        std::vector<Core::CandidatePieceInput> candidates;
        std::optional<Core::CandidatePieceInput> nakedTorsoFallback;
        std::vector<Core::PieceAssetDescriptor> assetDescriptors;
    };

    bool IsEligibleHumanoidActor(const RE::Actor* actor) noexcept;

    bool IsActorExcludedByConfig(RE::Actor* actor, const Core::ActorExclusionMatcher& matcher);

    ExtractedActorEquipment ExtractActorEquipment(
        RE::Actor* actor,
        const Core::IVfsAssetReader& vfs,
        Core::RuntimeCoordinator& coordinator);

}  // namespace FashionPolice
