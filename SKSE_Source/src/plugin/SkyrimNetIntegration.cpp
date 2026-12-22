#include "PCH.h"

#include "plugin/SkyrimNetIntegration.h"

#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <excpt.h>
#include <exception>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include "FashionPoliceAPI.h"
#include "fashion_police/core/FashionPoliceCore.h"
#include "plugin/ActorEquipmentExtractor.h"
#include "plugin/CoverageRuntimeService.h"
#include "plugin/FormSyncService.h"

namespace FashionPolice {

    namespace {

        // SkyrimNet PublicAPI export signatures (MIT, ABI-stable with MSVC v143 /MT).
        using PublicGetVersionFn = int (*)();
        using PublicIsMemorySystemReadyFn = bool (*)();
        using PublicRegisterDecoratorFn = bool (*)(
            const char* name,
            const char* description,
            std::function<std::string(RE::Actor*)> callback);
        using PublicRegisterEventFn = int (*)(
            const char* eventType,
            const char* content,
            std::uint32_t originatorFormId,
            std::uint32_t targetFormId,
            const std::uint32_t* audienceFormIds,
            std::uint32_t audienceCount);
        using PublicRegisterEventSchemaFn = bool (*)(
            const char* eventType,
            const char* displayName,
            const char* description,
            const char* fieldsJson,
            const char* formatsJson,
            const char* flagsJson);

        constexpr const char* kOutfitStateDecoratorName = "fp_get_outfit_state";
        constexpr const char* kOutfitChangeEventType = "fashion_police_outfit_change";
        constexpr const char* kIneligibleJson = R"({"eligible":false})";

        // Suppress outfit-change events right after save load / new game while initial
        // distribution mods and loaded-actor scans settle into baselines.
        constexpr auto kLoadGraceWindow = std::chrono::seconds(5);
        constexpr auto kPerActorEventCooldown = std::chrono::seconds(8);
        constexpr float kMaxNpcEventDistanceUnits = 2500.0f;  // ~35 meters

        struct SkyrimNetExports {
            PublicGetVersionFn getVersion = nullptr;
            PublicIsMemorySystemReadyFn isMemorySystemReady = nullptr;
            PublicRegisterDecoratorFn registerDecorator = nullptr;
            PublicRegisterEventFn registerEvent = nullptr;
            PublicRegisterEventSchemaFn registerEventSchema = nullptr;
            bool customSchemaRegistered = false;
        };

        struct ActorOutfitSnapshot {
            ModestyTier modesty = ModestyTier::Covered;
            VisibleUnderwear visibleUnderwear = VisibleUnderwear::None;
            bool hasExposedNipples = false;
            bool hasExposedGenitals = false;
            bool hasExposedBreasts = false;
            bool hasExposedButtocks = false;
            bool hasIntimateTransparency = false;
            bool hasAnyAccessory = false;
        };

        struct TrackedActorTransition {
            ActorOutfitSnapshot lastSnapshot{};
            std::string cachedJson;
            std::chrono::steady_clock::time_point lastEventAt{};
            bool hasEmittedEvent = false;
        };

        SkyrimNetExports g_exports{};
        std::atomic<bool> g_initialized{false};
        std::atomic<bool> g_active{false};

        std::mutex g_transitionMutex;
        std::unordered_map<std::uint32_t, TrackedActorTransition> g_actorSnapshots;
        std::chrono::steady_clock::time_point g_loadGraceUntil{};

        bool ExecuteSehProtected(
            void (*fn)(void*) noexcept,
            void* ctx,
            unsigned long& outExceptionCode) noexcept {
            __try {
                fn(ctx);
                return true;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                outExceptionCode = GetExceptionCode();
                return false;
            }
        }

        template <typename Callable>
        std::string RunDecoratorSafe(
            const char* decoratorName,
            RE::Actor* actor,
            const char* fallbackValue,
            Callable&& callable) noexcept {
            struct CallContext {
                Callable* fn;
                const char* name;
                const char* fallback;
                std::string result;
            } ctx{&callable, decoratorName, fallbackValue, {}};

            unsigned long sehCode = 0;
            const bool ok = ExecuteSehProtected(
                [](void* rawCtx) noexcept {
                    auto* c = static_cast<CallContext*>(rawCtx);
                    try {
                        c->result = (*c->fn)();
                    } catch (const std::exception& e) {
                        spdlog::error("[SkyrimNet] Exception in {}: {}", c->name, e.what());
                        c->result = c->fallback ? c->fallback : "";
                    } catch (...) {
                        spdlog::error("[SkyrimNet] Unknown exception in {}", c->name);
                        c->result = c->fallback ? c->fallback : "";
                    }
                },
                &ctx,
                sehCode);

            if (!ok) {
                spdlog::error(
                    "[SkyrimNet] SEH hardware exception 0x{:08X} in {} (actor={:p})",
                    sehCode,
                    decoratorName,
                    static_cast<const void*>(actor));
                return fallbackValue ? std::string(fallbackValue) : std::string{};
            }
            return std::move(ctx.result);
        }

        [[nodiscard]] int RoundPct01(float frac01) noexcept {
            const float clamped = std::clamp(frac01, 0.0f, 1.0f);
            return static_cast<int>(std::lround(clamped * 100.0f));
        }

        [[nodiscard]] int RoundPct100(float pct100) noexcept {
            const float clamped = std::clamp(pct100, 0.0f, 100.0f);
            return static_cast<int>(std::lround(clamped));
        }

        [[nodiscard]] std::string FormatStringArrayJson(const std::vector<std::string_view>& items) {
            std::string out;
            out.push_back('[');
            for (std::size_t i = 0u; i < items.size(); ++i) {
                if (i > 0u) {
                    out.push_back(',');
                }
                out.push_back('"');
                out.append(items[i]);
                out.push_back('"');
            }
            out.push_back(']');
            return out;
        }

        [[nodiscard]] ClothingFit ClassifyUpperFit(const ActorCoverageReport& report) noexcept {
            const ClothingFit breastsFit = ClassifyZoneFit(report.zones[static_cast<std::size_t>(Zone::Breasts)]);
            if (breastsFit != ClothingFit::None) {
                return breastsFit;
            }
            const ClothingFit midriffFit = ClassifyZoneFit(report.zones[static_cast<std::size_t>(Zone::Midriff)]);
            if (midriffFit != ClothingFit::None) {
                return midriffFit;
            }
            return ClassifyZoneFit(report.zones[static_cast<std::size_t>(Zone::UpperChest)]);
        }

        [[nodiscard]] bool HasGarmentCategory(const ActorCoverageReport& report, ItemCategory cat) noexcept {
            return (report.garmentMask & (1ull << static_cast<std::size_t>(cat))) != 0ull;
        }

        [[nodiscard]] ActorOutfitSnapshot BuildOutfitSnapshot(const ActorCoverageReport& report) noexcept {
            ActorOutfitSnapshot snap{};
            snap.modesty = Core::GetModestyTierFromFlags(report.summaryFlags);
            snap.visibleUnderwear = ClassifyVisibleUnderwear(report);

            const auto& breasts = report.zones[static_cast<std::size_t>(Zone::Breasts)];
            const auto& buttocks = report.zones[static_cast<std::size_t>(Zone::Buttocks)];

            snap.hasExposedNipples = (report.summaryFlags & kFlagExposedNipples) != 0u;
            snap.hasExposedGenitals = (report.summaryFlags & kFlagExposedGenitals) != 0u;
            snap.hasExposedBreasts =
                (report.summaryFlags & kFlagExposedBreasts) != 0u && GetZoneBareExposure(breasts) >= 0.25f;
            snap.hasExposedButtocks =
                (report.summaryFlags & kFlagExposedButtocks) != 0u && GetZoneBareExposure(buttocks) >= 0.25f;

            const bool transBreasts =
                (report.summaryFlags & kFlagTransparentBreasts) != 0u && GetZoneTransparency(breasts) >= 0.20f;
            const bool transNipples = (report.summaryFlags & kFlagTransparentNipples) != 0u;
            const bool transGenitals = (report.summaryFlags & kFlagTransparentGenitals) != 0u;
            const bool transButtocks =
                (report.summaryFlags & kFlagTransparentButtocks) != 0u && GetZoneTransparency(buttocks) >= 0.20f;
            snap.hasIntimateTransparency = transBreasts || transNipples || transGenitals || transButtocks;

            const FootwearStyle footwear = ClassifyFootwearStyle(report);
            snap.hasAnyAccessory =
                footwear != FootwearStyle::Barefoot ||
                HasGarmentCategory(report, ItemCategory::Cloak) ||
                HasGarmentCategory(report, ItemCategory::Head) ||
                HasGarmentCategory(report, ItemCategory::Arms);
            return snap;
        }

        [[nodiscard]] std::string SerializeOutfitStateJson(const ActorCoverageReport& report) {
            const ModestyTier modesty = Core::GetModestyTierFromFlags(report.summaryFlags);
            const bool isNaked = (modesty == ModestyTier::Naked);
            const ClothingFit fit = ClassifyOverallOutfitFit(report);
            const ClothingFit upperFit = ClassifyUpperFit(report);
            const ClothingFit legsFit = ClassifyLegsFit(report);
            const OutfitMaterial material = ClassifyOverallOutfitMaterial(report);
            const FootwearStyle footwear = ClassifyFootwearStyle(report);
            const VisibleUnderwear underwear = ClassifyVisibleUnderwear(report);
            const int skinExposure = RoundPct100(report.overallSkinExposure);
            const int warmth = RoundPct100(ComputeOutfitWarmth(report));

            const bool hasSkirt = HasSkirtEnclosure(report);
            const bool hasCloak = HasGarmentCategory(report, ItemCategory::Cloak);
            const bool hasHeadwear = HasGarmentCategory(report, ItemCategory::Head);
            const bool hasGloves = HasGarmentCategory(report, ItemCategory::Arms);
            const bool hasFurTrim = (report.summaryFlags & kFlagHasFurTrim) != 0u;
            const bool hasHeavyFur = (report.summaryFlags & kFlagHasHeavyFurPelt) != 0u;

            const bool isMale = Detail::IsMaleCoverageReport(report);
            const auto& upperChest = report.zones[static_cast<std::size_t>(Zone::UpperChest)];
            const auto& cleavage = report.zones[static_cast<std::size_t>(Zone::Cleavage)];
            const auto& breasts = report.zones[static_cast<std::size_t>(Zone::Breasts)];
            const auto& midriff = report.zones[static_cast<std::size_t>(Zone::Midriff)];
            const auto& backUpper = report.zones[static_cast<std::size_t>(Zone::BackUpper)];
            const auto& backLower = report.zones[static_cast<std::size_t>(Zone::BackLower)];
            const auto& shoulders = report.zones[static_cast<std::size_t>(Zone::Shoulders)];
            const auto& hands = report.zones[static_cast<std::size_t>(Zone::Hands)];
            const auto& buttocks = report.zones[static_cast<std::size_t>(Zone::Buttocks)];
            const auto& thighs = report.zones[static_cast<std::size_t>(Zone::Thighs)];

            const float bareUpperChest = GetZoneBareExposure(upperChest);
            const float bareCleavage = isMale ? 0.0f : GetZoneBareExposure(cleavage);
            const float bareBreasts = isMale ? 0.0f : GetZoneBareExposure(breasts);
            const float bareMidriff = GetZoneBareExposure(midriff);
            const float bareBack = std::max(GetZoneBareExposure(backUpper), GetZoneBareExposure(backLower));
            const float bareShoulders = GetZoneBareExposure(shoulders);
            const float bareHands = GetZoneBareExposure(hands);
            const float bareButtocks = GetZoneBareExposure(buttocks);
            const float bareThighs = GetZoneBareExposure(thighs);

            const float transCleavage = isMale ? 0.0f : GetZoneTransparency(cleavage);
            const float transBreasts = isMale ? 0.0f : GetZoneTransparency(breasts);
            const float transMidriff = GetZoneTransparency(midriff);
            const float transBack = std::max(GetZoneTransparency(backUpper), GetZoneTransparency(backLower));
            const float transButtocks = GetZoneTransparency(buttocks);
            const float transThighs = GetZoneTransparency(thighs);

            const bool exposedNipples = !isNaked && ((report.summaryFlags & kFlagExposedNipples) != 0u);
            const bool exposedGenitals = !isNaked && ((report.summaryFlags & kFlagExposedGenitals) != 0u);
            const bool exposedBreasts =
                !isNaked && ((report.summaryFlags & kFlagExposedBreasts) != 0u) && bareBreasts >= 0.25f;
            const bool exposedButtocks =
                !isNaked && ((report.summaryFlags & kFlagExposedButtocks) != 0u) && bareButtocks >= 0.25f;
            const bool suppressCleavageBare = exposedNipples && bareBreasts >= 0.60f;
            const bool exposedCleavage =
                !isNaked && !suppressCleavageBare &&
                ((report.summaryFlags & kFlagExposedCleavage) != 0u) && bareCleavage >= 0.35f;
            const bool deepCleavage = exposedCleavage && bareCleavage >= 0.70f;

            const bool transparentNipples = !isNaked && ((report.summaryFlags & kFlagTransparentNipples) != 0u);
            const bool transparentGenitals = !isNaked && ((report.summaryFlags & kFlagTransparentGenitals) != 0u);
            const bool transparentBreasts =
                !isNaked && ((report.summaryFlags & kFlagTransparentBreasts) != 0u) && transBreasts >= 0.20f;
            const bool transparentButtocks =
                !isNaked && ((report.summaryFlags & kFlagTransparentButtocks) != 0u) && transButtocks >= 0.20f;
            const bool transparentCleavage =
                !isNaked && !transparentBreasts &&
                ((report.summaryFlags & kFlagTransparentCleavage) != 0u) && transCleavage >= 0.25f;

            const bool hasBareMaleChest = isMale && !isNaked && bareUpperChest >= 0.35f;
            const bool hasBareMidriff = !isNaked && bareMidriff >= 0.35f;
            const bool hasBareBack = !isNaked && bareBack >= 0.35f;
            const bool hasBareThighs = !isNaked && bareThighs >= 0.35f;
            const bool hasBareShoulders = !isNaked && bareShoulders >= 0.60f;
            const bool hasBareHands = bareHands >= 0.50f;

            const bool hasSheerMidriff = !isNaked && transMidriff >= 0.25f;
            const bool hasSheerBack = !isNaked && transBack >= 0.25f;
            const bool hasSheerThighs = !isNaked && transThighs >= 0.25f;

            std::vector<std::string_view> exposedIntimates;
            if (exposedBreasts) {
                exposedIntimates.push_back("breasts");
            }
            if (exposedNipples) {
                exposedIntimates.push_back("nipples");
            }
            if (exposedGenitals) {
                exposedIntimates.push_back("genitals");
            }
            if (exposedButtocks) {
                exposedIntimates.push_back("buttocks");
            }

            std::vector<std::string_view> transparentIntimates;
            if (transparentBreasts) {
                transparentIntimates.push_back("breasts");
            }
            if (transparentNipples) {
                transparentIntimates.push_back("nipples");
            }
            if (transparentGenitals) {
                transparentIntimates.push_back("genitals");
            }
            if (transparentButtocks) {
                transparentIntimates.push_back("buttocks");
            }

            std::vector<std::string_view> exposedAreas;
            if (hasBareMaleChest) {
                exposedAreas.push_back("chest");
            }
            if (exposedCleavage) {
                exposedAreas.push_back("cleavage");
            }
            if (hasBareMidriff) {
                exposedAreas.push_back("midriff");
            }
            if (hasBareBack) {
                exposedAreas.push_back("back");
            }
            if (hasBareThighs) {
                exposedAreas.push_back("thighs");
            }
            if (hasBareShoulders) {
                exposedAreas.push_back("shoulders");
            }

            std::vector<std::string_view> transparentAreas;
            if (transparentCleavage) {
                transparentAreas.push_back("cleavage");
            }
            if (hasSheerMidriff) {
                transparentAreas.push_back("midriff");
            }
            if (hasSheerBack) {
                transparentAreas.push_back("back");
            }
            if (hasSheerThighs) {
                transparentAreas.push_back("thighs");
            }

            std::vector<std::string_view> nakedAccessories;
            if (isNaked) {
                if (footwear == FootwearStyle::HighHeels) {
                    nakedAccessories.push_back("high_heels");
                } else if (footwear == FootwearStyle::Flat) {
                    nakedAccessories.push_back("footwear");
                }
                if (hasCloak) {
                    nakedAccessories.push_back("cloak");
                }
                if (hasHeadwear) {
                    nakedAccessories.push_back("headwear");
                }
                if (hasGloves) {
                    nakedAccessories.push_back("gloves");
                }
            }

            const bool hasIntimateExposure = !exposedIntimates.empty();
            const bool hasIntimateTransparency = !transparentIntimates.empty();
            const bool isNotable =
                static_cast<int>(modesty) <= static_cast<int>(ModestyTier::Skimpy) ||
                underwear != VisibleUnderwear::None ||
                hasIntimateExposure ||
                hasIntimateTransparency ||
                fit == ClothingFit::Tight ||
                fit == ClothingFit::Bulky ||
                material == OutfitMaterial::Transparent ||
                footwear == FootwearStyle::HighHeels ||
                (footwear == FootwearStyle::Barefoot && !isNaked);

            return fmt::format(
                R"({{"eligible":true,"modesty":"{}","modestyRank":{},"isNaked":{},"fit":"{}","upperFit":"{}","legsFit":"{}","material":"{}","footwear":"{}","visibleUnderwear":"{}","skinExposure":{},"warmth":{},"cleavagePct":{},"hasSkirt":{},"hasCloak":{},"hasHeadwear":{},"hasGloves":{},"hasFurTrim":{},"hasHeavyFur":{},"hasExposedBreasts":{},"hasExposedNipples":{},"hasExposedGenitals":{},"hasExposedButtocks":{},"hasExposedCleavage":{},"hasDeepCleavage":{},"hasTransparentBreasts":{},"hasTransparentNipples":{},"hasTransparentGenitals":{},"hasTransparentButtocks":{},"hasBareMidriff":{},"hasBareBack":{},"hasBareThighs":{},"hasBareShoulders":{},"hasBareHands":{},"hasSheerMidriff":{},"hasSheerBack":{},"hasSheerThighs":{},"hasIntimateExposure":{},"hasIntimateTransparency":{},"isNotable":{},"exposedIntimates":{},"transparentIntimates":{},"exposedAreas":{},"transparentAreas":{},"nakedAccessories":{}}})",
                ModestyTierToString(modesty),
                static_cast<int>(modesty),
                isNaked,
                ClothingFitToString(fit),
                ClothingFitToString(upperFit),
                ClothingFitToString(legsFit),
                OutfitMaterialToString(material),
                FootwearStyleToString(footwear),
                VisibleUnderwearToString(underwear),
                skinExposure,
                warmth,
                RoundPct01(bareCleavage),
                hasSkirt,
                hasCloak,
                hasHeadwear,
                hasGloves,
                hasFurTrim,
                hasHeavyFur,
                exposedBreasts,
                exposedNipples,
                exposedGenitals,
                exposedButtocks,
                exposedCleavage,
                deepCleavage,
                transparentBreasts,
                transparentNipples,
                transparentGenitals,
                transparentButtocks,
                hasBareMidriff,
                hasBareBack,
                hasBareThighs,
                hasBareShoulders,
                hasBareHands,
                hasSheerMidriff,
                hasSheerBack,
                hasSheerThighs,
                hasIntimateExposure,
                hasIntimateTransparency,
                isNotable,
                FormatStringArrayJson(exposedIntimates),
                FormatStringArrayJson(transparentIntimates),
                FormatStringArrayJson(exposedAreas),
                FormatStringArrayJson(transparentAreas),
                FormatStringArrayJson(nakedAccessories));
        }

        [[nodiscard]] std::string SafeActorDisplayName(RE::Actor* actor) {
            if (!actor) {
                return "Someone";
            }
            if (const char* name = actor->GetDisplayFullName(); name && name[0] != '\0') {
                return std::string(name);
            }
            if (const char* name = actor->GetName(); name && name[0] != '\0') {
                return std::string(name);
            }
            if (const auto* base = actor->GetActorBase()) {
                if (const char* baseName = base->GetName(); baseName && baseName[0] != '\0') {
                    return std::string(baseName);
                }
            }
            return "Someone";
        }

        [[nodiscard]] bool IsActorFemale(const RE::Actor* actor) noexcept {
            if (!actor) {
                return false;
            }
            const auto* base = actor->GetActorBase();
            return base && base->IsFemale();
        }

        [[nodiscard]] bool IsActorNearPlayer(const RE::Actor* actor) noexcept {
            if (!actor) {
                return false;
            }
            if (actor->IsPlayerRef()) {
                return true;
            }
            const auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || !actor->Is3DLoaded() || !player->Is3DLoaded()) {
                return false;
            }
            const auto* actorCell = actor->GetParentCell();
            const auto* playerCell = player->GetParentCell();
            if (actorCell != playerCell) {
                const auto* actorWs = actor->GetWorldspace();
                const auto* playerWs = player->GetWorldspace();
                if (!actorWs || actorWs != playerWs) {
                    return false;
                }
            }
            const float distSq = actor->GetPosition().GetSquaredDistance(player->GetPosition());
            return distSq <= (kMaxNpcEventDistanceUnits * kMaxNpcEventDistanceUnits);
        }

        [[nodiscard]] std::string BuildOutfitChangeEventDescription(
            RE::Actor* actor,
            const ActorOutfitSnapshot& prev,
            const ActorOutfitSnapshot& curr) {
            const int oldRank = static_cast<int>(prev.modesty);
            const int newRank = static_cast<int>(curr.modesty);

            const std::string name = SafeActorDisplayName(actor);
            const bool female = IsActorFemale(actor);
            const std::string_view poss = female ? "her" : "his";
            const std::string_view refl = female ? "herself" : "himself";

            // 1. Undressed completely
            if (curr.modesty == ModestyTier::Naked && prev.modesty != ModestyTier::Naked) {
                if (curr.hasAnyAccessory) {
                    return fmt::format(
                        "{} undressed, leaving {} unclothed apart from accessories.",
                        name,
                        refl);
                }
                return fmt::format("{} undressed, leaving {} completely unclothed.", name, refl);
            }

            // 2. Dropped into explicit exposure (Slutty) from a more covered tier
            if (curr.modesty == ModestyTier::Slutty && oldRank > newRank) {
                if (curr.hasExposedNipples && curr.hasExposedGenitals) {
                    return fmt::format(
                        "{} changed into explicitly revealing attire, leaving {} chest and groin uncovered.",
                        name,
                        poss);
                }
                if (curr.hasExposedNipples) {
                    return fmt::format(
                        "{} uncovered {} chest, leaving {} nipples exposed.",
                        name,
                        poss,
                        poss);
                }
                if (curr.hasExposedGenitals) {
                    return fmt::format(
                        "{} uncovered {} lower body, leaving {} groin exposed.",
                        name,
                        poss,
                        poss);
                }
                return fmt::format(
                    "{} changed into explicitly revealing attire.",
                    name);
            }

            // 3. Dropped from Covered / SemiCovered into Skimpy
            if (curr.modesty == ModestyTier::Skimpy &&
                (prev.modesty == ModestyTier::Covered || prev.modesty == ModestyTier::SemiCovered)) {
                if (curr.visibleUnderwear != VisibleUnderwear::None &&
                    prev.visibleUnderwear == VisibleUnderwear::None) {
                    return fmt::format("{} stripped down to visible underwear.", name);
                }
                if (curr.hasIntimateTransparency && !prev.hasIntimateTransparency) {
                    return fmt::format("{} changed into sheer, see-through clothing.", name);
                }
                return fmt::format("{} changed into skimpy, revealing attire.", name);
            }

            // 4. Covered up from Naked / Slutty / Skimpy into Covered / SemiCovered
            if ((curr.modesty == ModestyTier::Covered || curr.modesty == ModestyTier::SemiCovered) &&
                oldRank <= static_cast<int>(ModestyTier::Skimpy)) {
                if (prev.modesty == ModestyTier::Naked) {
                    return fmt::format("{} got dressed, covering {} up.", name, refl);
                }
                if (curr.modesty == ModestyTier::Covered) {
                    return fmt::format("{} changed into modest, full clothing.", name);
                }
                return fmt::format("{} covered up in more modest attire.", name);
            }

            // 5. Partially dressed from Naked into Skimpy / Slutty
            if (prev.modesty == ModestyTier::Naked &&
                (curr.modesty == ModestyTier::Skimpy || curr.modesty == ModestyTier::Slutty)) {
                if (curr.visibleUnderwear != VisibleUnderwear::None) {
                    return fmt::format("{} put on underwear, though remaining mostly uncovered.", name);
                }
                if (curr.hasIntimateTransparency) {
                    return fmt::format("{} slipped into sheer, see-through attire.", name);
                }
                return fmt::format("{} put on revealing attire.", name);
            }

            // 6. Same tier, but visible underwear newly exposed or sheer intimates newly appeared
            if (curr.visibleUnderwear != VisibleUnderwear::None &&
                prev.visibleUnderwear == VisibleUnderwear::None &&
                curr.modesty != ModestyTier::Naked) {
                return fmt::format("{} removed outer layers, leaving underwear visible.", name);
            }
            if (curr.hasIntimateTransparency && !prev.hasIntimateTransparency) {
                return fmt::format("{} changed into sheer, see-through clothing.", name);
            }

            return {};
        }

        void OnActorCoverageChanged(
            std::uint32_t actorFormID,
            const ActorCoverageReport* report,
            void*) noexcept {
            if (!report || actorFormID == 0u || !g_active.load(std::memory_order_acquire)) {
                return;
            }

            try {
                const auto now = std::chrono::steady_clock::now();
                const ActorOutfitSnapshot current = BuildOutfitSnapshot(*report);
                std::string serializedJson = SerializeOutfitStateJson(*report);

                std::optional<ActorOutfitSnapshot> previous;
                bool shouldConsiderEvent = false;
                {
                    std::scoped_lock lock(g_transitionMutex);
                    auto it = g_actorSnapshots.find(actorFormID);
                    if (it == g_actorSnapshots.end()) {
                        g_actorSnapshots.emplace(
                            actorFormID,
                            TrackedActorTransition{
                                .lastSnapshot = current,
                                .cachedJson = std::move(serializedJson),
                                .lastEventAt = now,
                                .hasEmittedEvent = false,
                            });
                        return;
                    }

                    previous = it->second.lastSnapshot;
                    it->second.lastSnapshot = current;
                    it->second.cachedJson = std::move(serializedJson);

                    if (now < g_loadGraceUntil) {
                        return;
                    }
                    if (!it->second.hasEmittedEvent || (now - it->second.lastEventAt) >= kPerActorEventCooldown) {
                        shouldConsiderEvent = true;
                    }
                }

                if (!g_exports.registerEvent || !shouldConsiderEvent || !previous.has_value()) {
                    return;
                }
                if (g_exports.isMemorySystemReady && !g_exports.isMemorySystemReady()) {
                    return;
                }

                auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
                if (!actor || actor->IsDeleted() || actor->IsDead() || !IsActorNearPlayer(actor)) {
                    return;
                }

                const std::string eventText = BuildOutfitChangeEventDescription(actor, *previous, current);
                if (eventText.empty()) {
                    return;
                }

                {
                    std::scoped_lock lock(g_transitionMutex);
                    if (auto it = g_actorSnapshots.find(actorFormID); it != g_actorSnapshots.end()) {
                        it->second.lastEventAt = now;
                        it->second.hasEmittedEvent = true;
                    }
                }

                const char* eventType =
                    g_exports.customSchemaRegistered ? kOutfitChangeEventType : "persistent_generic";
                const int eventId = g_exports.registerEvent(
                    eventType,
                    eventText.c_str(),
                    actorFormID,
                    0u,
                    nullptr,
                    0u);
                spdlog::debug(
                    "[SkyrimNet] Emitted outfit-change event '{}' (id={}) for {:08X}: {}",
                    eventType,
                    eventId,
                    actorFormID,
                    eventText);
            } catch (const std::exception& e) {
                spdlog::error(
                    "[SkyrimNet] Exception in OnActorCoverageChanged({:08X}): {}",
                    actorFormID,
                    e.what());
            } catch (...) {
                spdlog::error("[SkyrimNet] Unknown exception in OnActorCoverageChanged({:08X})", actorFormID);
            }
        }

        [[nodiscard]] std::string EvaluateOutfitStateDecorator(RE::Actor* actor) {
            if (!actor) {
                return kIneligibleJson;
            }
            auto& runtime = CoverageRuntimeService::GetInstance();
            if (runtime.IsShuttingDown()) {
                return kIneligibleJson;
            }
            const std::uint32_t actorFormID = actor->GetFormID();
            if (actorFormID == 0u) {
                return kIneligibleJson;
            }

            // 1. Thread-safe fast path: serve pre-serialized JSON from the last committed
            //    CoverageChangedCallback without touching Skyrim 3D/inventory structures off-thread.
            {
                std::scoped_lock lock(g_transitionMutex);
                if (const auto it = g_actorSnapshots.find(actorFormID);
                    it != g_actorSnapshots.end() && !it->second.cachedJson.empty()) {
                    return it->second.cachedJson;
                }
            }

            // 2. Thread-safe coordinator cache hit (zero RE:: calls).
            ActorCoverageReport report{};
            if (runtime.TryGetCachedActorCoverage(actorFormID, &report)) {
                return SerializeOutfitStateJson(report);
            }

            // 3. Cache miss: only evaluate synchronously if already on the Skyrim main thread.
            //    Off-thread render workers schedule a debounced main-thread refresh safely.
            if (IsOnMainThread()) {
                if (actor->IsDeleted() || !IsEligibleHumanoidActor(actor) || runtime.IsActorExcluded(actor)) {
                    return kIneligibleJson;
                }
                if (runtime.GetActorCoverage(actorFormID, &report)) {
                    return SerializeOutfitStateJson(report);
                }
                return kIneligibleJson;
            }

            runtime.InvalidateActor(actorFormID);
            return kIneligibleJson;
        }

    }  // namespace

    void InitializeSkyrimNetIntegration() noexcept {
        bool expected = false;
        if (!g_initialized.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return;
        }

        try {
            HMODULE skyrimNetModule = ::GetModuleHandleW(L"SkyrimNet.dll");
            if (!skyrimNetModule) {
                spdlog::info("[SkyrimNet] SkyrimNet.dll not detected — running in standalone mode.");
                g_active.store(false, std::memory_order_release);
                return;
            }

            g_exports.getVersion = reinterpret_cast<PublicGetVersionFn>(
                ::GetProcAddress(skyrimNetModule, "PublicGetVersion"));
            g_exports.isMemorySystemReady = reinterpret_cast<PublicIsMemorySystemReadyFn>(
                ::GetProcAddress(skyrimNetModule, "PublicIsMemorySystemReady"));
            g_exports.registerDecorator = reinterpret_cast<PublicRegisterDecoratorFn>(
                ::GetProcAddress(skyrimNetModule, "PublicRegisterDecorator"));
            g_exports.registerEvent = reinterpret_cast<PublicRegisterEventFn>(
                ::GetProcAddress(skyrimNetModule, "PublicRegisterEvent"));
            g_exports.registerEventSchema = reinterpret_cast<PublicRegisterEventSchemaFn>(
                ::GetProcAddress(skyrimNetModule, "PublicRegisterEventSchema"));

            const int apiVersion = g_exports.getVersion ? g_exports.getVersion() : 0;
            bool registeredAny = false;

            if (g_exports.registerDecorator) {
                const bool ok = g_exports.registerDecorator(
                    kOutfitStateDecoratorName,
                    "Returns structured JSON describing this actor's visible clothing coverage, modesty, "
                    "garment fit, material, footwear, visible underwear, exposed/sheer zones, and warmth "
                    "(returns {\"eligible\":false} for ineligible or excluded actors).",
                    [](RE::Actor* actor) -> std::string {
                        return RunDecoratorSafe(kOutfitStateDecoratorName, actor, kIneligibleJson, [actor]() {
                            return EvaluateOutfitStateDecorator(actor);
                        });
                    });
                if (ok) {
                    registeredAny = true;
                    spdlog::info(
                        "[SkyrimNet] Registered decorator '{}' (SkyrimNet API v{}).",
                        kOutfitStateDecoratorName,
                        apiVersion);
                } else {
                    spdlog::warn("[SkyrimNet] Failed to register decorator '{}'.", kOutfitStateDecoratorName);
                }
            } else {
                spdlog::warn("[SkyrimNet] PublicRegisterDecorator unavailable (SkyrimNet API v5+ required).");
            }

            if (g_exports.registerEventSchema) {
                constexpr const char* kFieldsJson =
                    R"json([{"name":"data","type":0,"required":true,"description":"Summary of the actor's clothing change"}])json";
                constexpr const char* kFormatsJson =
                    R"json({"recent_events":"{{data}} ({{time_desc}})","raw":"{{data}}","compact":"{{data}}","verbose":"{{data}}"})json";
                constexpr const char* kFlagsJson =
                    R"json({"ephemeral":false,"shortLived":false,"interrupt":false,"allowReaction":true})json";

                g_exports.customSchemaRegistered = g_exports.registerEventSchema(
                    kOutfitChangeEventType,
                    "Outfit Change (Fashion Police)",
                    "Emitted after equip debounce when a nearby actor notably undresses, covers up, "
                    "or switches into revealing or sheer attire.",
                    kFieldsJson,
                    kFormatsJson,
                    kFlagsJson);
                if (g_exports.customSchemaRegistered) {
                    spdlog::info("[SkyrimNet] Registered custom event schema '{}'.", kOutfitChangeEventType);
                } else {
                    spdlog::warn(
                        "[SkyrimNet] Failed to register custom event schema '{}'; falling back to persistent_generic.",
                        kOutfitChangeEventType);
                }
            }

            if (g_exports.registerEvent || g_exports.registerDecorator) {
                CoverageRuntimeService::GetInstance().RegisterCallback(&OnActorCoverageChanged, nullptr);
                if (g_exports.registerEvent) {
                    registeredAny = true;
                }
                spdlog::info("[SkyrimNet] Subscribed SkyrimNet bridge to CoverageChangedCallback.");
            }

            g_active.store(registeredAny, std::memory_order_release);
        } catch (const std::exception& e) {
            spdlog::error("[SkyrimNet] Exception initializing SkyrimNet integration: {}", e.what());
            g_active.store(false, std::memory_order_release);
        } catch (...) {
            spdlog::error("[SkyrimNet] Unknown exception initializing SkyrimNet integration.");
            g_active.store(false, std::memory_order_release);
        }
    }

    void OnSkyrimNetGameTransition() noexcept {
        if (!g_active.load(std::memory_order_acquire)) {
            return;
        }
        try {
            std::scoped_lock lock(g_transitionMutex);
            g_actorSnapshots.clear();
            g_loadGraceUntil = std::chrono::steady_clock::now() + kLoadGraceWindow;
        } catch (...) {
        }
    }

    void OnSkyrimNetActorErased(std::uint32_t actorFormID) noexcept {
        if (actorFormID == 0u || !g_active.load(std::memory_order_acquire)) {
            return;
        }
        try {
            std::scoped_lock lock(g_transitionMutex);
            g_actorSnapshots.erase(actorFormID);
        } catch (...) {
        }
    }

    bool IsSkyrimNetIntegrationActive() noexcept {
        return g_active.load(std::memory_order_acquire);
    }

}  // namespace FashionPolice
