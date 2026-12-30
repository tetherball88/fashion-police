#pragma once

#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "FashionPoliceAPI.h"

namespace FashionPolice::Core {

    using SteadyTimePoint = std::chrono::steady_clock::time_point;

    // =========================================================================
    // VFS Asset Reader Port & Path Normalization
    // =========================================================================

    struct DdsSliceRequest {
        std::uint64_t byteOffset = 0;
        std::uint64_t byteSize = 0;
        std::uint32_t rowCount = 1;
        std::uint64_t rowBytes = 0;
        std::uint64_t rowStrideBytes = 0;
        bool valid = false;
    };

    using DdsSliceSelector = std::function<DdsSliceRequest(
        std::span<const std::byte> headerBytes,
        std::uint64_t totalStreamSize)>;

    using ForwardStreamSeekReadFn = std::function<bool(
        std::uint64_t forwardSkipBytes,
        std::span<std::byte> dst)>;

    class IVfsAssetReader {
    public:
        virtual ~IVfsAssetReader() = default;

        virtual bool ReadAllBytes(std::string_view vfsPath, std::vector<std::byte>& outBytes) const = 0;

        virtual bool ReadHeaderAndSlice(
            std::string_view vfsPath,
            std::size_t headerSize,
            std::vector<std::byte>& outHeader,
            std::uint64_t& outTotalSize) const = 0;

        virtual bool ReadByteRange(
            std::string_view vfsPath,
            std::uint64_t offset,
            std::uint64_t size,
            std::vector<std::byte>& outBytes) const = 0;

        virtual bool ReadDdsSingleStream(
            std::string_view vfsPath,
            const DdsSliceSelector& selector,
            std::vector<std::byte>& outHeader,
            std::uint64_t& outTotalSize,
            DdsSliceRequest& outRequest,
            std::vector<std::byte>& outSliceBytes) const;
    };

    [[nodiscard]] bool ReadDdsSliceFromPrefetchedStream(
        std::span<const std::byte> prefetchedHeader,
        std::uint64_t totalStreamSize,
        const DdsSliceSelector& selector,
        const ForwardStreamSeekReadFn& forwardSeekAndRead,
        DdsSliceRequest& outRequest,
        std::vector<std::byte>& outSliceBytes);

    struct SubmeshTextureOverride {
        std::int32_t index3D = -1;  // 0-based geometry index in NIF scene graph; -1 = wildcard (all submeshes)
        std::string name3D;         // Case-insensitive shape name (MO3S 3DName); empty = wildcard / index-only
        std::string diffusePath;    // TX00 / kDiffuse -> NIF slot 0
        std::string normalPath;     // TX01 / kNormal -> NIF slot 1
        std::string glowPath;       // TX03 / kGlowMap -> NIF slot 2
        std::string cubemapPath;    // TX05 / kEnvironment -> NIF slot 4
        std::string envMaskPath;    // TX02 / kEnvironmentMask -> NIF slot 5

        bool operator==(const SubmeshTextureOverride&) const noexcept = default;
    };

    [[nodiscard]] std::string NormalizeAssetPath(
        std::string_view rawPath,
        std::string_view requiredPrefix = {});

    [[nodiscard]] std::string NormalizeNonSkinDiffusePath(
        std::string_view rawDiffusePath,
        bool isFacegenTextureSet = false);

    [[nodiscard]] std::optional<SubmeshTextureOverride> NormalizeNonSkinTextureOverride(
        std::int32_t index3D,
        std::string_view name3D,
        std::string_view rawDiffuse,
        std::string_view rawNormal,
        std::string_view rawGlow,
        std::string_view rawCubemap,
        std::string_view rawEnvMask,
        bool isFacegenTextureSet = false);

    [[nodiscard]] std::vector<SubmeshTextureOverride> NormalizeSubmeshTextureOverrides(
        std::span<const SubmeshTextureOverride> rawOverrides);

    // =========================================================================
    // Configuration, Actor Eligibility & Opaque Exclusion Matcher
    // =========================================================================

    enum class VanillaNakedCommentsMode : std::uint8_t {
        Off = 0,
        Naked = 1,     // FP_ModestyFaction == 0
        Explicit = 2,  // FP_ModestyFaction 0..1
        Skimpy = 3     // FP_ModestyFaction 0..2
    };

    [[nodiscard]] constexpr std::string_view VanillaNakedCommentsModeToString(
        VanillaNakedCommentsMode mode) noexcept {
        switch (mode) {
            case VanillaNakedCommentsMode::Off:
                return "off";
            case VanillaNakedCommentsMode::Naked:
                return "naked";
            case VanillaNakedCommentsMode::Explicit:
                return "explicit";
            case VanillaNakedCommentsMode::Skimpy:
                return "skimpy";
            default:
                return "off";
        }
    }

    struct PluginConfig {
        bool enableActorFactions = true;
        bool enableArmorKeywords = true;
        VanillaNakedCommentsMode vanillaNakedComments = VanillaNakedCommentsMode::Explicit;
        std::string logLevel = "info";
        bool enableDiskCache = true;
        float actorCacheTtlSeconds = 30.0f;
        std::uint32_t workerThreads = 2;
        std::uint32_t equipDebounceMs = 250;
        std::vector<std::string> excludedNpcs;

        // [SkyrimNet]
        bool skyrimNetEnableOutfitChangeEvents = true;
        bool skyrimNetAllowEventReaction = true;
        std::uint32_t skyrimNetEventSettleMs = 3000;
        std::uint32_t skyrimNetEventCooldownSeconds = 8;
        bool skyrimNetSuppressEventsInAdultScenes = true;
        std::uint32_t skyrimNetPostSceneGraceSeconds = 8;
        std::vector<std::string> skyrimNetSuppressEventFactions;
    };

    struct PluginFormSpec {
        std::string pluginName;
        std::uint32_t localFormID = 0;
        bool isLightForm = false;
        std::string editorID;

        bool operator==(const PluginFormSpec&) const noexcept = default;
    };

    [[nodiscard]] std::vector<PluginFormSpec> ParseFormSpecList(std::span<const std::string> rawEntries);

    struct NpcIdentityView {
        bool isPlayer = false;
        std::string_view sourcePlugin;
        std::uint32_t localFormID = 0;
        std::string_view editorID;
        bool isLightPlugin = false;
    };

    struct ActorEligibilitySignals {
        bool isDeleted = false;
        bool isPlayer = false;
        bool isChild = false;
        bool hasRace = false;
        bool isChildRace = false;
        bool isMannequin = false;
        bool hasActorTypeNpc = false;
        std::string_view primaryBehaviorGraph{};
        std::string_view fallbackBehaviorGraph{};
        // Read-only child-identity fallback signals for overhauls that strip RACE_DATA::Flag::kChild
        std::uint32_t raceSkyrimLocalId = 0u;
        std::uint32_t parentChildRaceSkyrimLocalId = 0u;
        float raceMaleHeight = 1.0f;
        float raceFemaleHeight = 1.0f;
        bool hasRaceDefaultChildVoice = false;
        bool hasRaceChargenPresetChildVoice = false;
        bool hasNpcChildClass = false;
        bool hasNpcChildVoice = false;
        bool isInAdoptableFaction = false;
    };

    [[nodiscard]] bool IsEligibleHumanoidSignals(const ActorEligibilitySignals& signals) noexcept;
    [[nodiscard]] PluginConfig ParseConfigIni(std::string_view iniContent);
    [[nodiscard]] PluginConfig LoadConfigFromFile(const std::filesystem::path& iniPath);

    class ActorExclusionMatcher {
    public:
        ActorExclusionMatcher();
        ~ActorExclusionMatcher();
        ActorExclusionMatcher(ActorExclusionMatcher&&) noexcept;
        ActorExclusionMatcher& operator=(ActorExclusionMatcher&&) noexcept;
        ActorExclusionMatcher(const ActorExclusionMatcher&) = delete;
        ActorExclusionMatcher& operator=(const ActorExclusionMatcher&) = delete;

        void Configure(std::span<const std::string> rawEntries);
        [[nodiscard]] bool IsExcluded(const NpcIdentityView& npc) const noexcept;
        [[nodiscard]] bool Empty() const noexcept;
        [[nodiscard]] bool HasEditorIdRules() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    // =========================================================================
    // Equipment Resolution & Cache Keys
    // =========================================================================

    inline constexpr std::uint32_t kSlotMask32Body = 1u << 2;
    inline constexpr std::uint32_t kSlotMask34Forearms = 1u << 4;
    inline constexpr std::uint32_t kSlotMask38Calves = 1u << 8;

    [[nodiscard]] constexpr bool IsNonClothingAddonSlotMask(std::uint32_t slotMask) noexcept {
        constexpr std::uint32_t kNonGarmentEngineSlots = (1u << 20) | (1u << 21) | (1u << 31);
        return (slotMask & ~kNonGarmentEngineSlots) == 0u;
    }

    [[nodiscard]] constexpr std::uint8_t ComputePrimarySlotHint(std::uint32_t slotMask) noexcept {
        return (slotMask != 0u) ? static_cast<std::uint8_t>(30u + std::countr_zero(slotMask)) : 255u;
    }

    struct Tier1CacheKey {
        std::uint64_t pluginNameHash = 0;
        std::uint32_t localFormIDAndSex = 0;
        std::uint32_t texSwapHash = 0;
        std::uint64_t meshFingerprint = 0;

        constexpr bool operator==(const Tier1CacheKey&) const noexcept = default;
    };
    static_assert(sizeof(Tier1CacheKey) == 24);

    [[nodiscard]] Tier1CacheKey MakeTier1CacheKey(
        std::string_view pluginName,
        std::uint32_t localFormID,
        bool isESL,
        bool isFemale,
        std::span<const SubmeshTextureOverride> textureOverrides,
        std::uint64_t meshFingerprint,
        std::uint64_t bodyGridHash = 0,
        std::uint32_t slotMask = 0,
        std::int16_t priority = 0) noexcept;

    struct BodyGridAssetPaths {
        std::string bodyNifVfsPath;
        std::string handsNifVfsPath;
        std::string feetNifVfsPath;
        bool isFemale = true;
    };

    struct ArmaCacheKey {
        std::uint32_t armaFormID = 0;
        std::uint32_t armorFormID = 0;
        std::vector<SubmeshTextureOverride> textureOverrides;
        std::uint64_t bodyGridHash = 0;
        std::uint32_t slotMask = 0;
        std::int16_t priority = 0;
        bool isFemale = true;

        bool operator==(const ArmaCacheKey&) const noexcept = default;
    };

    struct CachedArmaResolution {
        bool valid = false;
        std::string nifPath;
        std::vector<SubmeshTextureOverride> textureOverrides;
        Tier1CacheKey tier1Key{};
        std::uint8_t primarySlotHint = 255u;
        std::uint32_t slotMask = 0;
        std::int16_t priority = 0;
    };

    struct CandidatePieceInput {
        Tier1CacheKey key{};
        std::uint32_t slotMask = 0;
        std::uint32_t armorFormID = 0;
        std::int16_t priority = 0;
        std::uint8_t primarySlotHint = 255u;
        bool isNakedTorso = false;
        bool is3DNodeVisible = true;
    };

    struct PieceAssetDescriptor {
        Tier1CacheKey key{};
        std::string nifVfsPath;
        std::vector<SubmeshTextureOverride> textureOverrides;
        std::uint32_t armorFormID = 0;
        std::uint32_t slotMask = 0;
        std::int16_t priority = 0;
        bool isFemale = true;
        bool isNakedTorso = false;
        std::uint64_t bodyGridHash = 0;
    };

    struct ResolvedPieceSpec {
        Tier1CacheKey key{};
        std::uint32_t armorFormID = 0;
        std::uint8_t primarySlotHint = 255u;
        bool cullSbp34 = false;
        bool cullSbp38 = false;
        bool isNakedTorso = false;
    };

    struct ResolvedEquipmentSet {
        std::uint64_t equipmentSignature = 0;
        bool usedNakedTorsoFallback = false;
        bool isFemale = true;
        std::vector<ResolvedPieceSpec> visiblePieces;
    };

    [[nodiscard]] ResolvedEquipmentSet ResolveWornEquipment(
        bool isFemale,
        std::uint32_t raceFormID,
        std::span<const CandidatePieceInput> wornCandidates,
        std::optional<CandidatePieceInput> nakedTorsoFallback = std::nullopt);

    // =========================================================================
    // Faction & Armor Keyword Sync Rules
    // =========================================================================

    struct EvalTicket {
        std::uint64_t sessionEpoch = 0;
        std::uint64_t actorGeneration = 0;

        constexpr bool operator==(const EvalTicket&) const noexcept = default;
    };

    enum class ActorFactionId : std::uint8_t {
        Modesty = 0,
        SkinExposure = 1,
        ExposedCleavage = 2,
        ExposedBreasts = 3,
        ExposedNipples = 4,
        ExposedGenitals = 5,
        ExposedButtocks = 6,
        TransparentCleavage = 7,
        TransparentBreasts = 8,
        TransparentNipples = 9,
        TransparentGenitals = 10,
        TransparentButtocks = 11,
        ExposedNeck = 12,
        ExposedUpperChest = 13,
        ExposedMidriff = 14,
        ExposedBackUpper = 15,
        ExposedBackLower = 16,
        ExposedShoulders = 17,
        ExposedUpperArms = 18,
        ExposedForearms = 19,
        ExposedHands = 20,
        ExposedThighs = 21,
        ExposedCalves = 22,
        ExposedFeet = 23,
        TransparentNeck = 24,
        TransparentUpperChest = 25,
        TransparentMidriff = 26,
        TransparentBackUpper = 27,
        TransparentBackLower = 28,
        TransparentShoulders = 29,
        TransparentUpperArms = 30,
        TransparentForearms = 31,
        TransparentHands = 32,
        TransparentThighs = 33,
        TransparentCalves = 34,
        TransparentFeet = 35,
        OutfitFit = 36,
        FitBreasts = 37,
        FitMidriff = 38,
        FitButtocks = 39,
        FitLegs = 40,
        FitThighs = 41,
        FitCalves = 42,
        OutfitMaterial = 43,
        Footwear = 44,
        ContourFidelity = 45,
        VisibleUnderwear = 46,
        Warmth = 47,
        Skirt = 48,
        HeelHeight = 49,
        Count = 50
    };

    inline constexpr std::size_t kActorFactionCount = static_cast<std::size_t>(ActorFactionId::Count);
    inline constexpr std::int8_t kFactionAbsentRank = -1;

    struct ActorFactionState {
        std::array<std::int8_t, kActorFactionCount> ranks{};

        constexpr ActorFactionState() noexcept {
            ranks.fill(kFactionAbsentRank);
        }

        constexpr bool operator==(const ActorFactionState&) const noexcept = default;
    };

    struct ArmorKeywordSet {
        std::uint64_t garmentMask = 0;
        std::uint16_t materialMask = 0;
        std::uint16_t fitMask = 0;
        std::uint16_t extraMask = 0;

        constexpr bool operator==(const ArmorKeywordSet&) const noexcept = default;
    };

    inline constexpr std::uint16_t kExtraKeywordHeels = 1u << 0;
    inline constexpr std::uint16_t kExtraKeywordFurFeather = 1u << 1;
    inline constexpr std::uint16_t kExtraKeywordSkirt = 1u << 2;

    struct ArmorKeywordSyncItem {
        std::uint32_t armorFormID = 0;
        ArmorKeywordSet keywords{};
    };

    [[nodiscard]] constexpr std::uint32_t FactionIdToLocalFormID(ActorFactionId id) noexcept {
        const auto idx = static_cast<std::uint32_t>(id);
        if (idx <= static_cast<std::uint32_t>(ActorFactionId::TransparentButtocks)) {
            return 0x800u + idx;
        }
        if (idx <= static_cast<std::uint32_t>(ActorFactionId::TransparentFeet)) {
            return 0x830u + (idx - static_cast<std::uint32_t>(ActorFactionId::ExposedNeck));
        }
        if (idx < static_cast<std::uint32_t>(ActorFactionId::Count)) {
            return 0x850u + (idx - static_cast<std::uint32_t>(ActorFactionId::OutfitFit));
        }
        return 0u;
    }

    [[nodiscard]] constexpr std::string_view FactionIdToEditorID(ActorFactionId id) noexcept {
        switch (id) {
            case ActorFactionId::Modesty: return "FP_ModestyFaction";
            case ActorFactionId::SkinExposure: return "FP_SkinExposureFaction";
            case ActorFactionId::ExposedCleavage: return "FP_ExposedCleavageFaction";
            case ActorFactionId::ExposedBreasts: return "FP_ExposedBreastsFaction";
            case ActorFactionId::ExposedNipples: return "FP_ExposedNipplesFaction";
            case ActorFactionId::ExposedGenitals: return "FP_ExposedGenitalsFaction";
            case ActorFactionId::ExposedButtocks: return "FP_ExposedButtocksFaction";
            case ActorFactionId::TransparentCleavage: return "FP_TransparentCleavageFaction";
            case ActorFactionId::TransparentBreasts: return "FP_TransparentBreastsFaction";
            case ActorFactionId::TransparentNipples: return "FP_TransparentNipplesFaction";
            case ActorFactionId::TransparentGenitals: return "FP_TransparentGenitalsFaction";
            case ActorFactionId::TransparentButtocks: return "FP_TransparentButtocksFaction";
            case ActorFactionId::ExposedNeck: return "FP_ExposedNeckFaction";
            case ActorFactionId::ExposedUpperChest: return "FP_ExposedUpperChestFaction";
            case ActorFactionId::ExposedMidriff: return "FP_ExposedMidriffFaction";
            case ActorFactionId::ExposedBackUpper: return "FP_ExposedBackUpperFaction";
            case ActorFactionId::ExposedBackLower: return "FP_ExposedBackLowerFaction";
            case ActorFactionId::ExposedShoulders: return "FP_ExposedShouldersFaction";
            case ActorFactionId::ExposedUpperArms: return "FP_ExposedUpperArmsFaction";
            case ActorFactionId::ExposedForearms: return "FP_ExposedForearmsFaction";
            case ActorFactionId::ExposedHands: return "FP_ExposedHandsFaction";
            case ActorFactionId::ExposedThighs: return "FP_ExposedThighsFaction";
            case ActorFactionId::ExposedCalves: return "FP_ExposedCalvesFaction";
            case ActorFactionId::ExposedFeet: return "FP_ExposedFeetFaction";
            case ActorFactionId::TransparentNeck: return "FP_TransparentNeckFaction";
            case ActorFactionId::TransparentUpperChest: return "FP_TransparentUpperChestFaction";
            case ActorFactionId::TransparentMidriff: return "FP_TransparentMidriffFaction";
            case ActorFactionId::TransparentBackUpper: return "FP_TransparentBackUpperFaction";
            case ActorFactionId::TransparentBackLower: return "FP_TransparentBackLowerFaction";
            case ActorFactionId::TransparentShoulders: return "FP_TransparentShouldersFaction";
            case ActorFactionId::TransparentUpperArms: return "FP_TransparentUpperArmsFaction";
            case ActorFactionId::TransparentForearms: return "FP_TransparentForearmsFaction";
            case ActorFactionId::TransparentHands: return "FP_TransparentHandsFaction";
            case ActorFactionId::TransparentThighs: return "FP_TransparentThighsFaction";
            case ActorFactionId::TransparentCalves: return "FP_TransparentCalvesFaction";
            case ActorFactionId::TransparentFeet: return "FP_TransparentFeetFaction";
            case ActorFactionId::OutfitFit: return "FP_OutfitFitFaction";
            case ActorFactionId::FitBreasts: return "FP_FitBreastsFaction";
            case ActorFactionId::FitMidriff: return "FP_FitMidriffFaction";
            case ActorFactionId::FitButtocks: return "FP_FitButtocksFaction";
            case ActorFactionId::FitLegs: return "FP_FitLegsFaction";
            case ActorFactionId::FitThighs: return "FP_FitThighsFaction";
            case ActorFactionId::FitCalves: return "FP_FitCalvesFaction";
            case ActorFactionId::OutfitMaterial: return "FP_OutfitMaterialFaction";
            case ActorFactionId::Footwear: return "FP_FootwearFaction";
            case ActorFactionId::ContourFidelity: return "FP_ContourFidelityFaction";
            case ActorFactionId::VisibleUnderwear: return "FP_VisibleUnderwearFaction";
            case ActorFactionId::Warmth: return "FP_WarmthFaction";
            case ActorFactionId::Skirt: return "FP_SkirtFaction";
            case ActorFactionId::HeelHeight: return "FP_HeelHeightFaction";
            default: return {};
        }
    }

    [[nodiscard]] constexpr std::string_view ItemCategoryToKeywordEditorID(ItemCategory cat) noexcept {
        switch (cat) {
            case ItemCategory::Head: return "FP_Part_Head";
            case ItemCategory::Cloak: return "FP_Part_Cloak";
            case ItemCategory::Torso: return "FP_Part_Torso";
            case ItemCategory::FullBody: return "FP_Part_FullBody";
            case ItemCategory::Arms: return "FP_Part_Arms";
            case ItemCategory::Pelvis: return "FP_Part_Pelvis";
            case ItemCategory::Legs: return "FP_Part_Legs";
            case ItemCategory::Feet: return "FP_Part_Feet";
            default: return {};
        }
    }

    [[nodiscard]] constexpr std::string_view MaterialKindToKeywordEditorID(MaterialKind mat) noexcept {
        switch (mat) {
            case MaterialKind::Soft: return "FP_Mat_Soft";
            case MaterialKind::Hard: return "FP_Mat_Hard";
            case MaterialKind::Transparent: return "FP_Mat_Transparent";
            default: return {};
        }
    }

    [[nodiscard]] constexpr std::string_view ClothingFitToKeywordEditorID(ClothingFit fit) noexcept {
        switch (fit) {
            case ClothingFit::Tight: return "FP_Fit_Tight";
            case ClothingFit::Fitted: return "FP_Fit_Fitted";
            case ClothingFit::Loose: return "FP_Fit_Loose";
            case ClothingFit::Bulky: return "FP_Fit_Bulky";
            default: return {};
        }
    }

    [[nodiscard]] constexpr ModestyTier GetModestyTierFromFlags(std::uint32_t summaryFlags) noexcept {
        if ((summaryFlags & kFlagNaked) != 0u) return ModestyTier::Naked;
        if ((summaryFlags & kFlagExplicit) != 0u) return ModestyTier::Explicit;
        if ((summaryFlags & kFlagSkimpy) != 0u) return ModestyTier::Skimpy;
        if ((summaryFlags & kFlagSemiCovered) != 0u) return ModestyTier::SemiCovered;
        return ModestyTier::Covered;
    }

    [[nodiscard]] constexpr bool IsGarmentKeywordActive(const ArmorKeywordSet& set, ItemCategory cat) noexcept {
        const auto idx = static_cast<std::size_t>(cat);
        if (cat == ItemCategory::None || idx >= static_cast<std::size_t>(ItemCategory::Count)) {
            return false;
        }
        return (set.garmentMask & (1ull << idx)) != 0ull;
    }

    [[nodiscard]] constexpr bool IsMaterialKeywordActive(const ArmorKeywordSet& set, MaterialKind mat) noexcept {
        const auto idx = static_cast<std::size_t>(mat);
        if (mat == MaterialKind::None || idx >= static_cast<std::size_t>(MaterialKind::Count)) {
            return false;
        }
        return (set.materialMask & static_cast<std::uint16_t>(1u << idx)) != 0u;
    }

    [[nodiscard]] constexpr bool IsFitKeywordActive(const ArmorKeywordSet& set, ClothingFit fit) noexcept {
        const auto idx = static_cast<std::size_t>(fit);
        if (idx >= static_cast<std::size_t>(ClothingFit::None)) {
            return false;
        }
        return (set.fitMask & static_cast<std::uint16_t>(1u << idx)) != 0u;
    }

    [[nodiscard]] constexpr bool IsHeelsKeywordActive(const ArmorKeywordSet& set) noexcept {
        return (set.extraMask & kExtraKeywordHeels) != 0u;
    }

    [[nodiscard]] constexpr bool IsFurFeatherKeywordActive(const ArmorKeywordSet& set) noexcept {
        return (set.extraMask & kExtraKeywordFurFeather) != 0u;
    }

    [[nodiscard]] constexpr bool IsSkirtKeywordActive(const ArmorKeywordSet& set) noexcept {
        return (set.extraMask & kExtraKeywordSkirt) != 0u;
    }

    [[nodiscard]] bool MatchesWearingGarment(
        const ActorCoverageReport& report,
        std::string_view garmentToken) noexcept;

    [[nodiscard]] bool MatchesWearingMaterial(
        const ActorCoverageReport& report,
        std::string_view materialToken) noexcept;

    [[nodiscard]] std::string FormatSummaryFlags(std::uint32_t summaryFlags);
    [[nodiscard]] std::string FormatWornGarments(const ActorCoverageReport& report);

    // =========================================================================
    // Opaque Body Handle, Debounce Queue, & Runtime Coordinator PIMPL
    // =========================================================================

    struct OpaqueBodyGrid;
    using OpaqueBodyGridPtr = std::shared_ptr<const OpaqueBodyGrid>;

    [[nodiscard]] std::uint64_t GetBodyGridHash(const OpaqueBodyGrid& grid) noexcept;

    struct ColdPieceEvalTiming {
        std::string nifVfsPath;
        std::uint32_t armorFormID = 0;
        std::uint32_t slotMask = 0;
        double elapsedMs = 0.0;
        std::uint8_t subGarmentCount = 0;
        std::string summary;
    };

    struct SettleSignatureMatch {
        ActorCoverageReport report{};
        EvalTicket ticket{};
        ActorFactionState desiredFactions{};
        bool shouldNotify = false;
    };

    struct EvaluationCommitResult {
        bool committed = false;
        bool shouldNotifyListeners = false;
        EvalTicket ticket{};
        ActorCoverageReport report{};
        ActorFactionState desiredFactions{};
        std::vector<ArmorKeywordSyncItem> armorUpdates;
        std::vector<ColdPieceEvalTiming> newlyEvaluatedPieces;
    };

    struct PreviewEvaluationResult {
        bool valid = false;
        ActorCoverageReport report{};
        std::vector<ArmorKeywordSyncItem> armorUpdates;
        std::vector<ColdPieceEvalTiming> newlyEvaluatedPieces;
    };

    class DebounceQueue {
    public:
        using TimePoint = SteadyTimePoint;

        DebounceQueue();
        ~DebounceQueue();
        DebounceQueue(DebounceQueue&&) noexcept;
        DebounceQueue& operator=(DebounceQueue&&) noexcept;
        DebounceQueue(const DebounceQueue&) = delete;
        DebounceQueue& operator=(const DebounceQueue&) = delete;

        void RecordEvent(std::uint32_t actorFormID, TimePoint now, std::chrono::milliseconds window);
        [[nodiscard]] std::vector<std::uint32_t> CollectSettledActors(TimePoint now);
        [[nodiscard]] std::optional<TimePoint> NextDeadline() const;
        [[nodiscard]] std::size_t PendingCount() const noexcept;
        void Clear() noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    struct OutfitChangeSnapshot {
        ModestyTier modesty = ModestyTier::Covered;
        VisibleUnderwear visibleUnderwear = VisibleUnderwear::None;
        bool hasExposedNipples = false;
        bool hasExposedGenitals = false;
        bool hasExposedBreasts = false;
        bool hasExposedButtocks = false;
        bool hasIntimateTransparency = false;
        bool hasAnyAccessory = false;

        constexpr bool operator==(const OutfitChangeSnapshot&) const noexcept = default;
    };

    struct OutfitChangeSchedulerConfig {
        std::chrono::milliseconds settleWindow{3000};
        std::chrono::milliseconds cooldown{8000};
        std::chrono::milliseconds loadGrace{5000};
        std::chrono::milliseconds postSceneGrace{8000};
        std::chrono::milliseconds scenePollInterval{1000};
    };

    struct SettledOutfitTransition {
        std::uint32_t actorFormID = 0;
        OutfitChangeSnapshot previous{};
        OutfitChangeSnapshot current{};
    };

    class OutfitChangeScheduler {
    public:
        using TimePoint = SteadyTimePoint;

        OutfitChangeScheduler();
        ~OutfitChangeScheduler();
        OutfitChangeScheduler(OutfitChangeScheduler&&) noexcept;
        OutfitChangeScheduler& operator=(OutfitChangeScheduler&&) noexcept;
        OutfitChangeScheduler(const OutfitChangeScheduler&) = delete;
        OutfitChangeScheduler& operator=(const OutfitChangeScheduler&) = delete;

        void Configure(const OutfitChangeSchedulerConfig& config);
        void OnGameTransition(TimePoint now);
        void SetGlobalSceneActive(bool active, TimePoint now);
        [[nodiscard]] bool IsGlobalSceneActive() const noexcept;
        void ObserveActor(
            std::uint32_t actorFormID,
            const OutfitChangeSnapshot& current,
            TimePoint now,
            bool inSuppressedScene,
            bool isNearPlayer,
            bool isGamePaused);
        void UpdateActorSceneState(
            std::uint32_t actorFormID,
            bool inSuppressedScene,
            TimePoint now);
        bool ResetActorBaseline(std::uint32_t actorFormID) noexcept;
        void EraseActor(std::uint32_t actorFormID) noexcept;

        [[nodiscard]] std::vector<std::uint32_t> CollectActiveSuppressedActors(TimePoint now);
        [[nodiscard]] std::vector<SettledOutfitTransition> CollectReadyTransitions(
            TimePoint now,
            bool isGamePaused);
        void CommitTransitionOutcome(
            std::uint32_t actorFormID,
            const OutfitChangeSnapshot& settledSnapshot,
            TimePoint now,
            bool didEmitEvent,
            bool enteredSuppressedScene);

        [[nodiscard]] std::optional<TimePoint> NextWakeDeadline(TimePoint now) const;
        [[nodiscard]] std::size_t PendingCount() const noexcept;
        void Clear() noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    class RuntimeCoordinator {
    public:
        using TimePoint = SteadyTimePoint;

        RuntimeCoordinator();
        ~RuntimeCoordinator();
        RuntimeCoordinator(RuntimeCoordinator&&) noexcept;
        RuntimeCoordinator& operator=(RuntimeCoordinator&&) noexcept;
        RuntimeCoordinator(const RuntimeCoordinator&) = delete;
        RuntimeCoordinator& operator=(const RuntimeCoordinator&) = delete;

        void SetCacheFilePath(const std::filesystem::path& cachePath);
        bool LoadTier1CacheFromDisk();
        bool FlushTier1CacheIfDirty();
        [[nodiscard]] std::size_t GetTier1PieceCount() const noexcept;
        void ClearRuntimeCaches() noexcept;
        void TrimTransientCaches() noexcept;

        [[nodiscard]] OpaqueBodyGridPtr FindCachedBodyGrid(const BodyGridAssetPaths& paths) const;

        [[nodiscard]] OpaqueBodyGridPtr GetOrBuildBodyGrid(
            const BodyGridAssetPaths& paths,
            const IVfsAssetReader& vfs);

        [[nodiscard]] std::string ResolveArmaNifPath(
            std::string_view rawModelPath,
            const IVfsAssetReader& vfs);

        [[nodiscard]] std::optional<CachedArmaResolution> FindArmaResolution(
            const ArmaCacheKey& key) const;

        void StoreArmaResolution(const ArmaCacheKey& key, const CachedArmaResolution& value);

        [[nodiscard]] std::optional<std::uint64_t> FindCachedMeshFingerprint(
            std::string_view nifVfsPath) const;

        [[nodiscard]] std::uint64_t GetOrComputeMeshFingerprint(
            std::string_view nifVfsPath,
            const IVfsAssetReader& vfs);

        [[nodiscard]] ArmorKeywordSet EvaluateCachedArmorKeywords(
            std::span<const Tier1CacheKey> pieceKeys) const noexcept;

        [[nodiscard]] static std::chrono::milliseconds SecondsToTtl(float ttlSeconds) noexcept;

        [[nodiscard]] std::optional<ActorCoverageReport> TryGetValidActorReport(
            std::uint32_t actorFormID,
            TimePoint now) const noexcept;

        [[nodiscard]] std::optional<ActorCoverageReport> TryGetMatchingSignatureReport(
            std::uint32_t actorFormID,
            std::uint64_t equipmentSignature,
            TimePoint now,
            std::chrono::milliseconds ttl) noexcept;

        [[nodiscard]] std::optional<SettleSignatureMatch> TrySettleMatchingSignature(
            std::uint32_t actorFormID,
            std::uint64_t equipmentSignature,
            TimePoint now,
            std::chrono::milliseconds ttl) noexcept;

        [[nodiscard]] bool AreAllPiecesWarm(const ResolvedEquipmentSet& resolved) const;
        [[nodiscard]] EvalTicket PrepareAsyncTicket(std::uint32_t actorFormID);

        [[nodiscard]] EvaluationCommitResult EvaluateSync(
            std::uint32_t actorFormID,
            const OpaqueBodyGrid& bodyGrid,
            const ResolvedEquipmentSet& resolved,
            std::span<const PieceAssetDescriptor> descriptors,
            const IVfsAssetReader& vfs,
            TimePoint now,
            std::chrono::milliseconds ttl,
            bool isSettledWarm);

        [[nodiscard]] PreviewEvaluationResult EvaluatePreview(
            const OpaqueBodyGrid& bodyGrid,
            const ResolvedEquipmentSet& resolved,
            std::span<const PieceAssetDescriptor> descriptors,
            const IVfsAssetReader& vfs);

        [[nodiscard]] EvaluationCommitResult EvaluateAsync(
            std::uint32_t actorFormID,
            EvalTicket ticket,
            const OpaqueBodyGrid& bodyGrid,
            const ResolvedEquipmentSet& resolved,
            std::span<const PieceAssetDescriptor> descriptors,
            const IVfsAssetReader& vfs,
            TimePoint now,
            std::chrono::milliseconds ttl);

        [[nodiscard]] std::optional<ActorFactionState> TryGetFactionStateForTicket(
            std::uint32_t actorFormID,
            EvalTicket ticket) const noexcept;

        void InvalidateActor(std::uint32_t actorFormID) noexcept;
        void EraseActor(std::uint32_t actorFormID) noexcept;
        void RegisterCallback(CoverageChangedCallback cb, void* userData) noexcept;
        void NotifyListeners(std::uint32_t actorFormID, const ActorCoverageReport& report) const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

}  // namespace FashionPolice::Core
