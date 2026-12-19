// MIT License
//
// Copyright (c) 2026 Fashion Police Contributors
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//
// FashionPoliceAPI.h — Shared by FashionPolice.dll, BodyLanguage.dll, and 3rd-party SKSE plugins.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace FashionPolice {

    constexpr std::uint32_t kAPIVersion = 3;
    constexpr std::size_t kMaxWornGarmentSummaries = 12;

    enum class Zone : std::uint8_t {
        Neck = 0,
        UpperChest = 1,
        Breasts = 2,
        Cleavage = 3,
        Midriff = 4,
        BackUpper = 5,
        BackLower = 6,
        Shoulders = 7,
        UpperArms = 8,
        Forearms = 9,
        Hands = 10,
        Groin = 11,
        Buttocks = 12,
        Thighs = 13,
        Calves = 14,
        Feet = 15,
        Count = 16
    };

    enum class ZoneState : std::uint8_t {
        Bare = 0,
        ExplicitlyUncovered = 1,
        SheerSecondSkin = 2,
        SheerDraped = 3,
        MicroSkimpy = 4,
        PartialRevealing = 5,
        OpaqueSecondSkin = 6,
        OpaqueFitted = 7,
        OpaqueBulky = 8
    };

    enum class ModestyApexState : std::uint8_t {
        NotApplicable = 0,
        Bare = 1,
        Sheer = 2,
        Covered = 3
    };

    enum class MaterialKind : std::uint8_t {
        None = 0,
        Soft = 1,
        Hard = 2,
        Transparent = 3,
        Count = 4
    };

    enum class ItemCategory : std::uint8_t {
        None = 0,
        Head = 1,
        Cloak = 2,
        Torso = 3,
        FullBody = 4,
        Arms = 5,
        Pelvis = 6,
        Legs = 7,
        Feet = 8,
        Count = 9
    };
    static_assert(static_cast<std::size_t>(ItemCategory::Count) <= 64);

    enum CutFlags : std::uint16_t {
        kCutNone = 0
    };

    enum class ModestyTier : std::uint8_t {
        Naked = 0,
        Slutty = 1,
        Skimpy = 2,
        SemiCovered = 3,
        Covered = 4
    };

    enum class ClothingFit : std::uint8_t {
        Tight = 0,
        Fitted = 1,
        Loose = 2,
        Bulky = 3,
        None = 4
    };

    enum class OutfitMaterial : std::uint8_t {
        Soft = 0,
        Hard = 1,
        Mixed = 2,
        Transparent = 3,
        None = 4
    };

    enum class FootwearStyle : std::uint8_t {
        Barefoot = 0,
        Flat = 1,
        HighHeels = 2
    };

    enum class VisibleUnderwear : std::uint8_t {
        None = 0,
        TopOnly = 1,
        BottomOnly = 2,
        Both = 3
    };

    enum SummaryFlags : std::uint32_t {
        kFlagNone = 0,
        kFlagNaked = 1u << 0,
        kFlagCovered = 1u << 1,
        kFlagSemiCovered = 1u << 2,
        kFlagSkimpy = 1u << 3,
        kFlagSlutty = 1u << 4,
        kFlagExposedBreasts = 1u << 5,
        kFlagExposedNipples = 1u << 6,
        kFlagExposedGenitals = 1u << 7,
        kFlagExposedCleavage = 1u << 8,
        kFlagExposedButtocks = 1u << 9,
        kFlagTransparentCleavage = 1u << 10,
        kFlagTransparentBreasts = 1u << 11,
        kFlagTransparentNipples = 1u << 12,
        kFlagTransparentGenitals = 1u << 13,
        kFlagTransparentButtocks = 1u << 14,
        kFlagWearingHighHeels = 1u << 15,
        kFlagVisibleUnderwearTop = 1u << 16,
        kFlagVisibleUnderwearBottom = 1u << 17,
        kFlagHasFurTrim = 1u << 18,
        kFlagHasHeavyFurPelt = 1u << 19
    };

    struct ZoneMetrics {
        float geometricCoverage;        // C_z: 0.0 .. 1.0
        float materialOpacity;          // O_z: 0.0 .. 1.0 (conditional over hit anchors)
        float skinVisibility;           // V_z: 0.0 (hidden) .. 1.0 (bare skin visible)
        float contourFidelity;          // F_z: 0.0 (concealed) .. 1.0 (curves/muscle visible or outlined)
        float medianStandoffUnits;      // d_tilde_z in NIF units (1 unit ~= 1.43 cm)
        float tentingDeltaUnits;        // Concavity bridging gap across sternum/gluteal valley
        float normalAlignment;          // Mean |n_body . n_garment| in [0.0 .. 1.0]
        ZoneState state;
        ModestyApexState modestyApex;
        MaterialKind dominantMaterial;
        ItemCategory dominantCategory;
    };
    static_assert(sizeof(ZoneMetrics) == 32);

    struct WornGarmentSummary {
        std::uint32_t armorFormID;
        ItemCategory category;
        MaterialKind primaryMaterial;
        MaterialKind secondaryMaterial;
        std::uint8_t opacityU8;
        std::uint16_t cutFlags;
        std::uint16_t coveredZonesMask;
        std::uint8_t standoffU8;
        std::uint8_t slotIndexHint;
        std::uint16_t reserved;
    };
    static_assert(sizeof(WornGarmentSummary) == 16);

    struct ActorCoverageReport {
        std::uint32_t actorFormID;
        float overallSkinExposure;     // 0.0 (zero skin visible) .. 100.0 (fully unclothed)
        float overallContourFidelity;  // 0.0 (concealed) .. 100.0 (all contours visible/outlined)
        std::uint32_t summaryFlags;
        std::uint64_t garmentMask;     // Bitmask over ItemCategory (1ull << category)
        std::uint32_t cutMask;         // Union of CutFlags bits across visible garments
        std::uint16_t materialMask;    // Bitmask over MaterialKind (1u << material)
        std::uint8_t wornGarmentCount;
        std::uint8_t nippleTransparencyPct;  // 0..100: see-through % on nipple apexes when sheer-covered
        ZoneMetrics zones[static_cast<std::size_t>(Zone::Count)];
        WornGarmentSummary wornGarments[kMaxWornGarmentSummaries];
    };
    static_assert(sizeof(ActorCoverageReport) == 736);

    using CoverageChangedCallback = void (*)(
        std::uint32_t actorFormID,
        const ActorCoverageReport* report,
        void* userData);

    class IFashionPoliceInterfaceV1 {
    public:
        virtual std::uint32_t GetVersion() const noexcept = 0;
        virtual bool GetActorCoverage(std::uint32_t actorFormID, ActorCoverageReport* outReport) noexcept = 0;
        virtual ZoneState GetZoneState(std::uint32_t actorFormID, Zone zone) noexcept = 0;
        virtual float GetZoneSkinVisibility(std::uint32_t actorFormID, Zone zone) noexcept = 0;
        virtual float GetZoneContourFidelity(std::uint32_t actorFormID, Zone zone) noexcept = 0;
        virtual ModestyTier GetModestyTier(std::uint32_t actorFormID) noexcept = 0;
        virtual std::uint32_t GetSummaryFlags(std::uint32_t actorFormID) noexcept = 0;
        virtual float GetOverallSkinExposure(std::uint32_t actorFormID) noexcept = 0;
        virtual float GetOverallContourFidelity(std::uint32_t actorFormID) noexcept = 0;
        virtual void InvalidateActor(std::uint32_t actorFormID) noexcept = 0;
        virtual void RegisterCallback(CoverageChangedCallback cb, void* userData) noexcept = 0;

    protected:
        ~IFashionPoliceInterfaceV1() = default;
    };

    using IFashionPoliceInterface = IFashionPoliceInterfaceV1;
    using RequestPluginAPIFn = IFashionPoliceInterfaceV1* (*)(std::uint32_t apiVersion);

    constexpr float GetZoneBareExposure(const ZoneMetrics& zm) noexcept {
        const float bare = 1.0f - zm.geometricCoverage;
        return bare < 0.0f ? 0.0f : (bare > 1.0f ? 1.0f : bare);
    }

    constexpr float GetZoneTransparency(const ZoneMetrics& zm) noexcept {
        if (zm.geometricCoverage < 0.05f || zm.materialOpacity >= 0.85f) {
            return 0.0f;
        }
        const float trans = 1.0f - zm.materialOpacity;
        return trans < 0.0f ? 0.0f : (trans > 1.0f ? 1.0f : trans);
    }

    constexpr ClothingFit ClassifyFitMetrics(
        float medianStandoff,
        float tentingDelta,
        float normalAlignment,
        MaterialKind material,
        bool allowSoftHighStandoffBulky = false) noexcept {
        if (medianStandoff < 0.70f && tentingDelta < 1.10f && normalAlignment >= 0.88f) {
            return ClothingFit::Tight;
        }
        const float fittedMaxStandoff = (material == MaterialKind::Hard) ? 1.40f : 1.75f;
        const float fittedMaxTent = (material == MaterialKind::Hard) ? 1.50f : 1.75f;
        const float fittedMinAlign = (material == MaterialKind::Hard) ? 0.84f : 0.80f;
        if (medianStandoff < fittedMaxStandoff &&
            tentingDelta < fittedMaxTent &&
            normalAlignment >= fittedMinAlign) {
            return ClothingFit::Fitted;
        }
        if (material == MaterialKind::Hard) {
            return ClothingFit::Bulky;
        }
        if (allowSoftHighStandoffBulky &&
            ((medianStandoff >= 2.50f && normalAlignment < 0.72f) ||
             (medianStandoff >= 4.00f && normalAlignment < 0.76f))) {
            return ClothingFit::Bulky;
        }
        return ClothingFit::Loose;
    }

    constexpr ClothingFit ClassifyZoneFit(const ZoneMetrics& zm) noexcept {
        if (zm.geometricCoverage < 0.15f) {
            return ClothingFit::None;
        }
        return ClassifyFitMetrics(
            zm.medianStandoffUnits,
            zm.tentingDeltaUnits,
            zm.normalAlignment,
            zm.dominantMaterial,
            false);
    }

    constexpr ClothingFit ClassifyLegsFit(const ActorCoverageReport& report) noexcept {
        const auto& thighs = report.zones[static_cast<std::size_t>(Zone::Thighs)];
        const auto& calves = report.zones[static_cast<std::size_t>(Zone::Calves)];
        constexpr float kThighW = 0.90f;
        constexpr float kCalfW = 0.40f;
        const float wt = thighs.geometricCoverage >= 0.05f ? (kThighW * thighs.geometricCoverage) : 0.0f;
        const float wc = calves.geometricCoverage >= 0.05f ? (kCalfW * calves.geometricCoverage) : 0.0f;
        const float wSum = wt + wc;
        if (wSum < 0.15f * (kThighW + kCalfW)) {
            return ClothingFit::None;
        }
        const float meanSt = (wt * thighs.medianStandoffUnits + wc * calves.medianStandoffUnits) / wSum;
        const float meanAlign = (wt * thighs.normalAlignment + wc * calves.normalAlignment) / wSum;
        const float hardW = (thighs.dominantMaterial == MaterialKind::Hard ? wt : 0.0f) +
                            (calves.dominantMaterial == MaterialKind::Hard ? wc : 0.0f);
        const MaterialKind domMat = (hardW >= 0.50f * wSum) ? MaterialKind::Hard : MaterialKind::Soft;
        return ClassifyFitMetrics(meanSt, 0.0f, meanAlign, domMat, false);
    }

    constexpr ClothingFit ClassifyOverallOutfitFit(const ActorCoverageReport& report) noexcept {
        if ((report.summaryFlags & kFlagNaked) != 0u) {
            return ClothingFit::None;
        }
        constexpr float kWeights[static_cast<std::size_t>(Zone::Count)] = {
            0.20f,  // Neck
            0.70f,  // UpperChest
            1.60f,  // Breasts
            0.80f,  // Cleavage
            1.30f,  // Midriff
            0.90f,  // BackUpper
            0.90f,  // BackLower
            0.60f,  // Shoulders
            0.40f,  // UpperArms
            0.30f,  // Forearms
            0.15f,  // Hands
            1.40f,  // Groin
            1.50f,  // Buttocks
            1.20f,  // Thighs
            0.60f,  // Calves
            0.15f,  // Feet
        };
        float totalZoneW = 0.0f;
        float covW = 0.0f;
        float stSum = 0.0f;
        float tentSum = 0.0f;
        float alignSum = 0.0f;
        float hardW = 0.0f;
        for (std::size_t z = 0; z < static_cast<std::size_t>(Zone::Count); ++z) {
            totalZoneW += kWeights[z];
            const ZoneMetrics& zm = report.zones[z];
            if (zm.geometricCoverage < 0.05f) {
                continue;
            }
            const float w = kWeights[z] * zm.geometricCoverage;
            covW += w;
            stSum += w * zm.medianStandoffUnits;
            tentSum += w * zm.tentingDeltaUnits;
            alignSum += w * zm.normalAlignment;
            if (zm.dominantMaterial == MaterialKind::Hard) {
                hardW += w;
            }
        }
        if (covW < 0.08f * totalZoneW) {
            return ClothingFit::None;
        }
        const float meanSt = stSum / covW;
        const float meanTent = tentSum / covW;
        const float meanAlign = alignSum / covW;
        const MaterialKind domMat = (hardW >= 0.45f * covW) ? MaterialKind::Hard : MaterialKind::Soft;
        return ClassifyFitMetrics(meanSt, meanTent, meanAlign, domMat, true);
    }

    constexpr OutfitMaterial ClassifyOverallOutfitMaterial(const ActorCoverageReport& report) noexcept {
        if ((report.summaryFlags & kFlagNaked) != 0u) {
            return OutfitMaterial::None;
        }
        constexpr float kWeights[static_cast<std::size_t>(Zone::Count)] = {
            0.20f,  // Neck
            0.70f,  // UpperChest
            1.60f,  // Breasts
            0.80f,  // Cleavage
            1.30f,  // Midriff
            0.90f,  // BackUpper
            0.90f,  // BackLower
            0.60f,  // Shoulders
            0.40f,  // UpperArms
            0.30f,  // Forearms
            0.15f,  // Hands
            1.40f,  // Groin
            1.50f,  // Buttocks
            1.20f,  // Thighs
            0.60f,  // Calves
            0.15f,  // Feet
        };
        float covW = 0.0f;
        float softW = 0.0f;
        float hardW = 0.0f;
        float transW = 0.0f;
        for (std::size_t z = 0; z < static_cast<std::size_t>(Zone::Count); ++z) {
            const ZoneMetrics& zm = report.zones[z];
            if (zm.geometricCoverage < 0.05f || zm.dominantMaterial == MaterialKind::None) {
                continue;
            }
            const float w = kWeights[z] * zm.geometricCoverage;
            covW += w;
            if (zm.dominantMaterial == MaterialKind::Transparent || GetZoneTransparency(zm) >= 0.15f) {
                transW += w;
            } else if (zm.dominantMaterial == MaterialKind::Hard) {
                hardW += w;
            } else if (zm.dominantMaterial == MaterialKind::Soft) {
                softW += w;
            }
        }
        if (covW < 0.50f) {
            return OutfitMaterial::None;
        }
        const float transFrac = transW / covW;
        const float hardFrac = hardW / covW;
        const float softFrac = softW / covW;
        if (transFrac >= 0.35f) {
            return OutfitMaterial::Transparent;
        }
        if (hardFrac >= 0.25f && softFrac >= 0.25f) {
            return OutfitMaterial::Mixed;
        }
        if (hardFrac >= 0.50f) {
            return OutfitMaterial::Hard;
        }
        return OutfitMaterial::Soft;
    }

    constexpr FootwearStyle ClassifyFootwearStyle(const ActorCoverageReport& report) noexcept {
        if ((report.summaryFlags & kFlagWearingHighHeels) != 0u) {
            return FootwearStyle::HighHeels;
        }
        const auto& feet = report.zones[static_cast<std::size_t>(Zone::Feet)];
        const bool hasFeetPart = (report.garmentMask & (1ull << static_cast<std::size_t>(ItemCategory::Feet))) != 0ull;
        if (hasFeetPart || feet.geometricCoverage >= 0.15f) {
            return FootwearStyle::Flat;
        }
        return FootwearStyle::Barefoot;
    }

    constexpr VisibleUnderwear ClassifyVisibleUnderwear(const ActorCoverageReport& report) noexcept {
        const bool top = (report.summaryFlags & kFlagVisibleUnderwearTop) != 0u;
        const bool bot = (report.summaryFlags & kFlagVisibleUnderwearBottom) != 0u;
        if (top && bot) {
            return VisibleUnderwear::Both;
        }
        if (top) {
            return VisibleUnderwear::TopOnly;
        }
        if (bot) {
            return VisibleUnderwear::BottomOnly;
        }
        return VisibleUnderwear::None;
    }

    constexpr float ComputeOutfitWarmth(const ActorCoverageReport& report) noexcept {
        if ((report.summaryFlags & kFlagNaked) != 0u) {
            return 0.0f;
        }
        constexpr float kThermalWeights[static_cast<std::size_t>(Zone::Count)] = {
            0.40f,  // Neck
            0.80f,  // UpperChest
            1.10f,  // Breasts
            0.60f,  // Cleavage
            1.20f,  // Midriff
            1.10f,  // BackUpper
            1.00f,  // BackLower
            0.70f,  // Shoulders
            0.60f,  // UpperArms
            0.50f,  // Forearms
            0.45f,  // Hands
            0.80f,  // Groin
            0.90f,  // Buttocks
            1.00f,  // Thighs
            0.75f,  // Calves
            0.60f,  // Feet
        };
        float weightSum = 0.0f;
        float warmthSum = 0.0f;
        for (std::size_t z = 0; z < static_cast<std::size_t>(Zone::Count); ++z) {
            const float w = kThermalWeights[z];
            weightSum += w;
            const ZoneMetrics& zm = report.zones[z];
            const float effCov = zm.geometricCoverage * zm.materialOpacity;
            if (effCov < 0.02f) {
                continue;
            }
            const ClothingFit fit = ClassifyZoneFit(zm);
            float fitFactor = 0.85f;
            if (fit == ClothingFit::Tight) {
                fitFactor = 0.72f;
            } else if (fit == ClothingFit::Fitted) {
                fitFactor = 0.92f;
            } else if (fit == ClothingFit::Loose) {
                fitFactor = 1.05f;
            } else if (fit == ClothingFit::Bulky) {
                fitFactor = 1.12f;
            }
            // Sheer/transparent fabrics provide very little wind/cold insulation.
            if (zm.materialOpacity < 0.70f) {
                fitFactor *= 0.65f;
            }
            warmthSum += w * (effCov * fitFactor);
        }
        float score = (weightSum > 0.0f) ? (100.0f * warmthSum / weightSum) : 0.0f;
        if ((report.garmentMask & (1ull << static_cast<std::size_t>(ItemCategory::Cloak))) != 0ull) {
            score += 8.0f;
        }
        if ((report.garmentMask & (1ull << static_cast<std::size_t>(ItemCategory::Head))) != 0ull) {
            score += 4.0f;
        }
        if ((report.summaryFlags & kFlagHasFurTrim) != 0u) {
            score += 5.0f;
        }
        if ((report.summaryFlags & kFlagHasHeavyFurPelt) != 0u) {
            score += 5.0f;
        }
        if (ClassifyFootwearStyle(report) == FootwearStyle::Barefoot) {
            score -= 8.0f;
        }
        return score < 0.0f ? 0.0f : (score > 100.0f ? 100.0f : score);
    }

    constexpr bool IsArmorVisibleInReport(const ActorCoverageReport& report, std::uint32_t armorFormID) noexcept {
        if (armorFormID == 0u) {
            return false;
        }
        const std::size_t count = report.wornGarmentCount < kMaxWornGarmentSummaries
            ? static_cast<std::size_t>(report.wornGarmentCount)
            : kMaxWornGarmentSummaries;
        for (std::size_t i = 0u; i < count; ++i) {
            if (report.wornGarments[i].armorFormID == armorFormID) {
                return true;
            }
        }
        return false;
    }

    constexpr std::string_view ZoneToString(Zone zone) noexcept {
        switch (zone) {
            case Zone::Neck:
                return "neck";
            case Zone::UpperChest:
                return "upper_chest";
            case Zone::Breasts:
                return "breasts";
            case Zone::Cleavage:
                return "cleavage";
            case Zone::Midriff:
                return "midriff";
            case Zone::BackUpper:
                return "back_upper";
            case Zone::BackLower:
                return "back_lower";
            case Zone::Shoulders:
                return "shoulders";
            case Zone::UpperArms:
                return "upper_arms";
            case Zone::Forearms:
                return "forearms";
            case Zone::Hands:
                return "hands";
            case Zone::Groin:
                return "groin";
            case Zone::Buttocks:
                return "buttocks";
            case Zone::Thighs:
                return "thighs";
            case Zone::Calves:
                return "calves";
            case Zone::Feet:
                return "feet";
            default:
                return "unknown";
        }
    }

    constexpr std::string_view ZoneStateToString(ZoneState state) noexcept {
        switch (state) {
            case ZoneState::Bare:
                return "bare";
            case ZoneState::ExplicitlyUncovered:
                return "explicitly_uncovered";
            case ZoneState::SheerSecondSkin:
                return "sheer_second_skin";
            case ZoneState::SheerDraped:
                return "sheer_draped";
            case ZoneState::MicroSkimpy:
                return "micro_skimpy";
            case ZoneState::PartialRevealing:
                return "partial_revealing";
            case ZoneState::OpaqueSecondSkin:
                return "opaque_second_skin";
            case ZoneState::OpaqueFitted:
                return "opaque_fitted";
            case ZoneState::OpaqueBulky:
                return "opaque_bulky";
            default:
                return "unknown";
        }
    }

    constexpr std::string_view MaterialKindToString(MaterialKind mat) noexcept {
        switch (mat) {
            case MaterialKind::None:
                return "none";
            case MaterialKind::Soft:
                return "soft";
            case MaterialKind::Hard:
                return "hard";
            case MaterialKind::Transparent:
                return "transparent";
            default:
                return "unknown";
        }
    }

    constexpr std::string_view ModestyTierToString(ModestyTier tier) noexcept {
        switch (tier) {
            case ModestyTier::Naked:
                return "naked";
            case ModestyTier::Slutty:
                return "slutty";
            case ModestyTier::Skimpy:
                return "skimpy";
            case ModestyTier::SemiCovered:
                return "semi_covered";
            case ModestyTier::Covered:
                return "covered";
            default:
                return "unknown";
        }
    }

    constexpr std::string_view ClothingFitToString(ClothingFit fit) noexcept {
        switch (fit) {
            case ClothingFit::Tight:
                return "tight";
            case ClothingFit::Fitted:
                return "fitted";
            case ClothingFit::Loose:
                return "loose";
            case ClothingFit::Bulky:
                return "bulky";
            default:
                return "none";
        }
    }

    constexpr std::string_view OutfitMaterialToString(OutfitMaterial mat) noexcept {
        switch (mat) {
            case OutfitMaterial::Soft:
                return "soft";
            case OutfitMaterial::Hard:
                return "hard";
            case OutfitMaterial::Mixed:
                return "mixed";
            case OutfitMaterial::Transparent:
                return "transparent";
            default:
                return "none";
        }
    }

    constexpr std::string_view FootwearStyleToString(FootwearStyle style) noexcept {
        switch (style) {
            case FootwearStyle::Barefoot:
                return "barefoot";
            case FootwearStyle::Flat:
                return "flat";
            case FootwearStyle::HighHeels:
                return "high_heels";
            default:
                return "unknown";
        }
    }

    constexpr std::string_view VisibleUnderwearToString(VisibleUnderwear uw) noexcept {
        switch (uw) {
            case VisibleUnderwear::TopOnly:
                return "top_only";
            case VisibleUnderwear::BottomOnly:
                return "bottom_only";
            case VisibleUnderwear::Both:
                return "both";
            default:
                return "none";
        }
    }

    constexpr std::string_view ItemCategoryToString(ItemCategory cat) noexcept {
        switch (cat) {
            case ItemCategory::None:
                return "none";
            case ItemCategory::Head:
                return "head";
            case ItemCategory::Cloak:
                return "cloak";
            case ItemCategory::Torso:
                return "torso";
            case ItemCategory::FullBody:
                return "full_body";
            case ItemCategory::Arms:
                return "arms";
            case ItemCategory::Pelvis:
                return "pelvis";
            case ItemCategory::Legs:
                return "legs";
            case ItemCategory::Feet:
                return "feet";
            default:
                return "unknown";
        }
    }

}  // namespace FashionPolice

// Exported by FashionPolice.dll:
// extern "C" __declspec(dllexport)
//     FashionPolice::IFashionPoliceInterfaceV1* RequestPluginAPI(std::uint32_t apiVersion);
