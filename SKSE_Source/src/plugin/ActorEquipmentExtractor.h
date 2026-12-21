#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "fashion_police/core/FashionPoliceCore.h"

namespace FashionPolice {

    struct ExtractedSkinTorsoSnapshot {
        bool present = false;
        std::string pluginName;
        std::uint32_t localFormID = 0;
        bool isESL = false;
        std::vector<Core::SubmeshTextureOverride> textureOverrides;
    };

    struct ExtractedArmaPieceSnapshot {
        std::uint32_t armaFormID = 0;
        std::uint32_t armorFormID = 0;
        std::string pluginName;
        std::uint32_t localFormID = 0;
        bool isESL = false;
        std::uint32_t effectiveSlotMask = 0;
        std::int16_t priority = 0;
        std::uint8_t primarySlotHint = 255u;
        bool is3DNodeVisible = true;
        std::string rawModelPath;
        std::vector<Core::SubmeshTextureOverride> textureOverrides;
    };

    struct ExtractedActorFormSnapshot {
        bool validActor = false;
        bool isFemale = true;
        std::uint32_t raceFormID = 0;
        std::string primaryBodyRawModel;
        std::string fallbackBodyRawModel;
        ExtractedSkinTorsoSnapshot primarySkinTorso{};
        ExtractedSkinTorsoSnapshot fallbackSkinTorso{};
        std::string primaryHandsRawModel;
        std::string fallbackHandsRawModel;
        std::string primaryFeetRawModel;
        std::string fallbackFeetRawModel;
        std::vector<ExtractedArmaPieceSnapshot> wornArmas;
    };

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

    enum class PreviewArmorMode : std::uint8_t {
        StandaloneOnly = 0,
        SwapToggle = 1
    };

    // Lightweight main-thread form extraction (zero VFS / BSA I/O, zero raw RE:: pointers retained).
    ExtractedActorFormSnapshot ExtractActorFormSnapshot(RE::Actor* actor);

    // Main-thread preview extraction for a single hovered/candidate armor piece on actor's sex/race:
    //   StandaloneOnly : evaluates previewArmor alone (without other worn gear)
    //   SwapToggle     : simulates equipping previewArmor (replacing conflicting slots), or unequipping
    //                    it if already worn (reported via outAlreadyEquipped).
    ExtractedActorFormSnapshot ExtractActorFormSnapshotForPreview(
        RE::Actor* actor,
        const RE::TESObjectARMO* previewArmor,
        PreviewArmorMode mode,
        bool* outAlreadyEquipped = nullptr);

    // True when the snapshot's body grid and all piece fingerprints/resolutions are already cached in RAM
    // (pure in-memory probe; zero VFS reads or BVH builds).
    bool AreSnapshotAssetsWarm(
        const ExtractedActorFormSnapshot& snapshot,
        const Core::RuntimeCoordinator& coordinator);

    // Resolves VFS paths, builds/fetches BodyAnchorGrid, computes mesh fingerprints, and builds
    // CandidatePieceInputs + PieceAssetDescriptors. Safe to run on either main or worker threads.
    ExtractedActorEquipment FinalizeExtractedEquipment(
        const ExtractedActorFormSnapshot& snapshot,
        const Core::IVfsAssetReader& vfs,
        Core::RuntimeCoordinator& coordinator);

    ExtractedActorEquipment ExtractActorEquipment(
        RE::Actor* actor,
        const Core::IVfsAssetReader& vfs,
        Core::RuntimeCoordinator& coordinator);

}  // namespace FashionPolice
