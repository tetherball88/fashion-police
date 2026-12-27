#include "PCH.h"

#include "plugin/PapyrusBindings.h"

#include <cstdint>
#include <string_view>
#include <vector>

#include <spdlog/spdlog.h>

#include "FashionPoliceAPI.h"
#include "fashion_police/core/FashionPoliceCore.h"
#include "plugin/ActorEquipmentExtractor.h"
#include "plugin/CoverageRuntimeService.h"
#include "plugin/EquipDebounceSink.h"

namespace FashionPolice {

    namespace {

        constexpr std::string_view kPapyrusClass = "FashionPolice";

        template <typename T, typename Fn>
        T WithActorReport(RE::Actor* akActor, T fallback, Fn&& fn) {
            if (!akActor) {
                return fallback;
            }
            try {
                ActorCoverageReport report{};
                if (CoverageRuntimeService::GetInstance().GetActorCoverage(akActor->GetFormID(), &report)) {
                    return fn(report);
                }
            } catch (...) {
            }
            return fallback;
        }

        [[nodiscard]] constexpr bool IsValidZoneIndex(std::int32_t aiZone) noexcept {
            return aiZone >= 0 && aiZone < static_cast<std::int32_t>(Zone::Count);
        }

        float GetOverallSkinExposure(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(akActor, 100.0f, [](const ActorCoverageReport& r) {
                return r.overallSkinExposure;
            });
        }

        float GetOverallContourFidelity(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(akActor, 100.0f, [](const ActorCoverageReport& r) {
                return r.overallContourFidelity;
            });
        }

        std::int32_t GetZoneState(RE::StaticFunctionTag*, RE::Actor* akActor, std::int32_t aiZone) {
            if (!IsValidZoneIndex(aiZone)) {
                return static_cast<std::int32_t>(ZoneState::Bare);
            }
            return WithActorReport(
                akActor,
                static_cast<std::int32_t>(ZoneState::Bare),
                [aiZone](const ActorCoverageReport& r) {
                    return static_cast<std::int32_t>(r.zones[aiZone].state);
                });
        }

        float GetZoneSkinVisibility(RE::StaticFunctionTag*, RE::Actor* akActor, std::int32_t aiZone) {
            if (!IsValidZoneIndex(aiZone)) {
                return 1.0f;
            }
            return WithActorReport(akActor, 1.0f, [aiZone](const ActorCoverageReport& r) {
                return r.zones[aiZone].skinVisibility;
            });
        }

        float GetZoneContourFidelity(RE::StaticFunctionTag*, RE::Actor* akActor, std::int32_t aiZone) {
            if (!IsValidZoneIndex(aiZone)) {
                return 1.0f;
            }
            return WithActorReport(akActor, 1.0f, [aiZone](const ActorCoverageReport& r) {
                return r.zones[aiZone].contourFidelity;
            });
        }

        std::vector<float> GetAllZoneSkinVisibilities(RE::StaticFunctionTag*, RE::Actor* akActor) {
            std::vector<float> fallback(static_cast<std::size_t>(Zone::Count), 1.0f);
            return WithActorReport(akActor, fallback, [](const ActorCoverageReport& r) {
                std::vector<float> out(static_cast<std::size_t>(Zone::Count), 1.0f);
                for (std::size_t i = 0; i < out.size(); ++i) {
                    out[i] = r.zones[i].skinVisibility;
                }
                return out;
            });
        }

        std::vector<float> GetAllZoneContourFidelities(RE::StaticFunctionTag*, RE::Actor* akActor) {
            std::vector<float> fallback(static_cast<std::size_t>(Zone::Count), 1.0f);
            return WithActorReport(akActor, fallback, [](const ActorCoverageReport& r) {
                std::vector<float> out(static_cast<std::size_t>(Zone::Count), 1.0f);
                for (std::size_t i = 0; i < out.size(); ++i) {
                    out[i] = r.zones[i].contourFidelity;
                }
                return out;
            });
        }

        RE::BSFixedString GetZoneMaterial(RE::StaticFunctionTag*, RE::Actor* akActor, std::int32_t aiZone) {
            if (!IsValidZoneIndex(aiZone)) {
                return "none";
            }
            return WithActorReport(akActor, RE::BSFixedString{"none"}, [aiZone](const ActorCoverageReport& r) {
                return RE::BSFixedString{MaterialKindToString(r.zones[aiZone].dominantMaterial)};
            });
        }

        RE::BSFixedString GetZoneGarment(RE::StaticFunctionTag*, RE::Actor* akActor, std::int32_t aiZone) {
            if (!IsValidZoneIndex(aiZone)) {
                return "none";
            }
            return WithActorReport(akActor, RE::BSFixedString{"none"}, [aiZone](const ActorCoverageReport& r) {
                return RE::BSFixedString{ItemCategoryToString(r.zones[aiZone].dominantCategory)};
            });
        }

        bool IsWearingGarment(RE::StaticFunctionTag*, RE::Actor* akActor, RE::BSFixedString asGarment) {
            if (asGarment.empty()) {
                return false;
            }
            const std::string_view token{asGarment.c_str()};
            return WithActorReport(akActor, false, [token](const ActorCoverageReport& r) {
                return Core::MatchesWearingGarment(r, token);
            });
        }

        bool IsWearingMaterial(RE::StaticFunctionTag*, RE::Actor* akActor, RE::BSFixedString asMaterial) {
            if (asMaterial.empty()) {
                return false;
            }
            const std::string_view token{asMaterial.c_str()};
            return WithActorReport(akActor, false, [token](const ActorCoverageReport& r) {
                return Core::MatchesWearingMaterial(r, token);
            });
        }

        std::int32_t GetModestyTier(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(
                akActor,
                static_cast<std::int32_t>(ModestyTier::Naked),
                [](const ActorCoverageReport& r) {
                    return static_cast<std::int32_t>(Core::GetModestyTierFromFlags(r.summaryFlags));
                });
        }

        bool HasSummaryFlag(RE::Actor* akActor, std::uint32_t flagBit) {
            return WithActorReport(akActor, false, [flagBit](const ActorCoverageReport& r) {
                return (r.summaryFlags & flagBit) != 0u;
            });
        }

        bool IsNaked(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagNaked);
        }

        bool HasCleavageExposed(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagExposedCleavage);
        }

        bool HasBreastsExposed(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagExposedBreasts);
        }

        bool HasNipplesExposed(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagExposedNipples);
        }

        bool HasGenitalsExposed(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagExposedGenitals);
        }

        bool HasButtocksExposed(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagExposedButtocks);
        }

        float PapyrusGetZoneBareExposure(RE::StaticFunctionTag*, RE::Actor* akActor, std::int32_t aiZone) {
            if (!IsValidZoneIndex(aiZone)) {
                return 1.0f;
            }
            return WithActorReport(akActor, 1.0f, [aiZone](const ActorCoverageReport& r) {
                return FashionPolice::GetZoneBareExposure(r.zones[aiZone]);
            });
        }

        float PapyrusGetZoneTransparency(RE::StaticFunctionTag*, RE::Actor* akActor, std::int32_t aiZone) {
            if (!IsValidZoneIndex(aiZone)) {
                return 0.0f;
            }
            return WithActorReport(akActor, 0.0f, [aiZone](const ActorCoverageReport& r) {
                return FashionPolice::GetZoneTransparency(r.zones[aiZone]);
            });
        }

        bool HasCleavageTransparent(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagTransparentCleavage);
        }

        bool HasBreastsTransparent(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagTransparentBreasts);
        }

        bool HasNipplesTransparent(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagTransparentNipples);
        }

        bool HasGenitalsTransparent(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagTransparentGenitals);
        }

        bool HasButtocksTransparent(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagTransparentButtocks);
        }

        std::int32_t GetOutfitFit(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(
                akActor,
                static_cast<std::int32_t>(ClothingFit::None),
                [](const ActorCoverageReport& r) {
                    return static_cast<std::int32_t>(FashionPolice::ClassifyOverallOutfitFit(r));
                });
        }

        std::int32_t GetZoneFit(RE::StaticFunctionTag*, RE::Actor* akActor, std::int32_t aiZone) {
            if (!IsValidZoneIndex(aiZone)) {
                return static_cast<std::int32_t>(ClothingFit::None);
            }
            return WithActorReport(
                akActor,
                static_cast<std::int32_t>(ClothingFit::None),
                [aiZone](const ActorCoverageReport& r) {
                    return static_cast<std::int32_t>(FashionPolice::ClassifyZoneFit(r.zones[aiZone]));
                });
        }

        std::int32_t GetLegsFit(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(
                akActor,
                static_cast<std::int32_t>(ClothingFit::None),
                [](const ActorCoverageReport& r) {
                    return static_cast<std::int32_t>(FashionPolice::ClassifyLegsFit(r));
                });
        }

        std::int32_t GetOutfitMaterial(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(
                akActor,
                static_cast<std::int32_t>(OutfitMaterial::None),
                [](const ActorCoverageReport& r) {
                    return static_cast<std::int32_t>(FashionPolice::ClassifyOverallOutfitMaterial(r));
                });
        }

        std::int32_t GetFootwearStyle(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(
                akActor,
                static_cast<std::int32_t>(FootwearStyle::Barefoot),
                [](const ActorCoverageReport& r) {
                    return static_cast<std::int32_t>(FashionPolice::ClassifyFootwearStyle(r));
                });
        }

        bool IsWearingHighHeels(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return HasSummaryFlag(akActor, kFlagWearingHighHeels);
        }

        std::int32_t PapyrusGetHeelHeightCm(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(akActor, 0, [](const ActorCoverageReport& r) {
                return static_cast<std::int32_t>(FashionPolice::GetHeelHeightCm(r));
            });
        }

        bool IsWearingSkirt(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(akActor, false, [](const ActorCoverageReport& r) {
                return FashionPolice::HasSkirtEnclosure(r);
            });
        }

        std::int32_t GetVisibleUnderwear(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(
                akActor,
                static_cast<std::int32_t>(VisibleUnderwear::None),
                [](const ActorCoverageReport& r) {
                    return static_cast<std::int32_t>(FashionPolice::ClassifyVisibleUnderwear(r));
                });
        }

        bool IsArmorVisible(RE::StaticFunctionTag*, RE::Actor* akActor, RE::TESObjectARMO* akArmor) {
            if (!akArmor) {
                return false;
            }
            const std::uint32_t armorFormID = akArmor->GetFormID();
            return WithActorReport(akActor, false, [armorFormID](const ActorCoverageReport& r) {
                return FashionPolice::IsArmorVisibleInReport(r, armorFormID);
            });
        }

        float GetOutfitWarmth(RE::StaticFunctionTag*, RE::Actor* akActor) {
            return WithActorReport(akActor, 0.0f, [](const ActorCoverageReport& r) {
                return FashionPolice::ComputeOutfitWarmth(r);
            });
        }

        bool IsEligibleActor(RE::StaticFunctionTag*, RE::Actor* akActor) {
            if (!akActor) {
                return false;
            }
            try {
                return IsEligibleHumanoidActor(akActor) &&
                       !CoverageRuntimeService::GetInstance().IsActorExcluded(akActor);
            } catch (...) {
                return false;
            }
        }

        void InvalidateActor(RE::StaticFunctionTag*, RE::Actor* akActor) {
            if (!akActor) {
                return;
            }
            try {
                EquipDebounceSink::GetInstance().ScheduleActorUpdate(akActor->GetFormID(), true);
            } catch (...) {
            }
        }

    }  // namespace

    bool RegisterPapyrusFunctions(RE::BSScript::IVirtualMachine* vm) {
        if (!vm) {
            return false;
        }

        vm->RegisterFunction("GetOverallSkinExposure", kPapyrusClass, GetOverallSkinExposure, false);
        vm->RegisterFunction("GetOverallContourFidelity", kPapyrusClass, GetOverallContourFidelity, false);
        vm->RegisterFunction("GetZoneState", kPapyrusClass, GetZoneState, false);
        vm->RegisterFunction("GetZoneSkinVisibility", kPapyrusClass, GetZoneSkinVisibility, false);
        vm->RegisterFunction("GetZoneContourFidelity", kPapyrusClass, GetZoneContourFidelity, false);
        vm->RegisterFunction("GetAllZoneSkinVisibilities", kPapyrusClass, GetAllZoneSkinVisibilities, false);
        vm->RegisterFunction("GetAllZoneContourFidelities", kPapyrusClass, GetAllZoneContourFidelities, false);
        vm->RegisterFunction("GetZoneMaterial", kPapyrusClass, GetZoneMaterial, false);
        vm->RegisterFunction("GetZoneGarment", kPapyrusClass, GetZoneGarment, false);
        vm->RegisterFunction("IsWearingGarment", kPapyrusClass, IsWearingGarment, false);
        vm->RegisterFunction("IsWearingMaterial", kPapyrusClass, IsWearingMaterial, false);
        vm->RegisterFunction("GetModestyTier", kPapyrusClass, GetModestyTier, false);
        vm->RegisterFunction("IsNaked", kPapyrusClass, IsNaked, false);
        vm->RegisterFunction("HasCleavageExposed", kPapyrusClass, HasCleavageExposed, false);
        vm->RegisterFunction("HasBreastsExposed", kPapyrusClass, HasBreastsExposed, false);
        vm->RegisterFunction("HasNipplesExposed", kPapyrusClass, HasNipplesExposed, false);
        vm->RegisterFunction("HasGenitalsExposed", kPapyrusClass, HasGenitalsExposed, false);
        vm->RegisterFunction("HasButtocksExposed", kPapyrusClass, HasButtocksExposed, false);
        vm->RegisterFunction("GetZoneBareExposure", kPapyrusClass, PapyrusGetZoneBareExposure, false);
        vm->RegisterFunction("GetZoneTransparency", kPapyrusClass, PapyrusGetZoneTransparency, false);
        vm->RegisterFunction("HasCleavageTransparent", kPapyrusClass, HasCleavageTransparent, false);
        vm->RegisterFunction("HasBreastsTransparent", kPapyrusClass, HasBreastsTransparent, false);
        vm->RegisterFunction("HasNipplesTransparent", kPapyrusClass, HasNipplesTransparent, false);
        vm->RegisterFunction("HasGenitalsTransparent", kPapyrusClass, HasGenitalsTransparent, false);
        vm->RegisterFunction("HasButtocksTransparent", kPapyrusClass, HasButtocksTransparent, false);
        vm->RegisterFunction("GetOutfitFit", kPapyrusClass, GetOutfitFit, false);
        vm->RegisterFunction("GetZoneFit", kPapyrusClass, GetZoneFit, false);
        vm->RegisterFunction("GetLegsFit", kPapyrusClass, GetLegsFit, false);
        vm->RegisterFunction("GetOutfitMaterial", kPapyrusClass, GetOutfitMaterial, false);
        vm->RegisterFunction("GetFootwearStyle", kPapyrusClass, GetFootwearStyle, false);
        vm->RegisterFunction("IsWearingHighHeels", kPapyrusClass, IsWearingHighHeels, false);
        vm->RegisterFunction("GetHeelHeightCm", kPapyrusClass, PapyrusGetHeelHeightCm, false);
        vm->RegisterFunction("IsWearingSkirt", kPapyrusClass, IsWearingSkirt, false);
        vm->RegisterFunction("GetVisibleUnderwear", kPapyrusClass, GetVisibleUnderwear, false);
        vm->RegisterFunction("IsArmorVisible", kPapyrusClass, IsArmorVisible, false);
        vm->RegisterFunction("GetOutfitWarmth", kPapyrusClass, GetOutfitWarmth, false);
        vm->RegisterFunction("IsEligibleActor", kPapyrusClass, IsEligibleActor, false);
        vm->RegisterFunction("InvalidateActor", kPapyrusClass, InvalidateActor, false);

        spdlog::info("[PapyrusBindings] Registered native functions on '{}'.", kPapyrusClass);
        return true;
    }

}  // namespace FashionPolice
