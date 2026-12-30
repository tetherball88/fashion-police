#include "PCH.h"

#include "plugin/SkyrimNetIntegration.h"

#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <excpt.h>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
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
        constexpr auto kScenePollInterval = std::chrono::milliseconds(1000);
        constexpr float kMaxNpcEventDistanceUnits = 2500.0f;  // ~35 meters

        struct SkyrimNetExports {
            PublicGetVersionFn getVersion = nullptr;
            PublicIsMemorySystemReadyFn isMemorySystemReady = nullptr;
            PublicRegisterDecoratorFn registerDecorator = nullptr;
            PublicRegisterEventFn registerEvent = nullptr;
            PublicRegisterEventSchemaFn registerEventSchema = nullptr;
            bool customSchemaRegistered = false;
        };

        struct EventSweepState {
            Core::OutfitChangeScheduler scheduler;
            std::mutex cvMutex;
            std::condition_variable cv;
            std::uint64_t generation = 0;
            bool mainThreadTaskInFlight = false;
            bool shuttingDown = false;
        };

        struct SweepThreadLifetime {
            std::mutex initMutex;
            std::shared_ptr<EventSweepState> state;
            std::thread thread;

            ~SweepThreadLifetime() {
                std::shared_ptr<EventSweepState> s;
                std::thread t;
                {
                    std::scoped_lock lock(initMutex);
                    s = state;
                    t = std::move(thread);
                }
                if (s) {
                    {
                        std::scoped_lock cvLock(s->cvMutex);
                        s->shuttingDown = true;
                    }
                    s->cv.notify_all();
                }
                // Detach instead of join() so DLL_PROCESS_DETACH never deadlocks on loader lock.
                if (t.joinable()) {
                    t.detach();
                }
            }
        };

        SkyrimNetExports g_exports{};
        std::atomic<bool> g_initialized{false};
        std::atomic<bool> g_active{false};
        std::atomic<bool> g_eventsEnabled{true};

        std::mutex g_jsonCacheMutex;
        std::unordered_map<std::uint32_t, std::string> g_cachedOutfitJson;

        std::vector<RE::TESFaction*> g_suppressionFactions;
        bool g_resolvedOStimFaction = false;
        bool g_suppressAdultScenes = true;

        std::mutex g_ostimThreadMutex;
        std::unordered_set<int> g_activeOStimThreads;
        std::chrono::steady_clock::time_point g_lastOStimStartAt{};

        SweepThreadLifetime g_sweepLifetime;

        [[nodiscard]] bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) {
                return false;
            }
            for (std::size_t i = 0u; i < a.size(); ++i) {
                const auto ca = static_cast<unsigned char>(a[i]);
                const auto cb = static_cast<unsigned char>(b[i]);
                if (std::tolower(ca) != std::tolower(cb)) {
                    return false;
                }
            }
            return true;
        }

        void NotifySweepState(const std::shared_ptr<EventSweepState>& state) noexcept {
            if (!state) {
                return;
            }
            {
                std::scoped_lock cvLock(state->cvMutex);
                ++state->generation;
            }
            state->cv.notify_one();
        }

        class OStimModCallbackSink final : public RE::BSTEventSink<SKSE::ModCallbackEvent> {
        public:
            static OStimModCallbackSink& GetInstance() noexcept {
                static OStimModCallbackSink instance;
                return instance;
            }

            RE::BSEventNotifyControl ProcessEvent(
                const SKSE::ModCallbackEvent* event,
                RE::BSTEventSource<SKSE::ModCallbackEvent>*) override {
                if (!event || !g_suppressAdultScenes || !g_eventsEnabled.load(std::memory_order_acquire)) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string_view name = event->eventName.c_str()
                    ? std::string_view(event->eventName.c_str())
                    : std::string_view{};
                if (name.empty()) {
                    return RE::BSEventNotifyControl::kContinue;
                }

                const bool isStart = EqualsIgnoreCaseAscii(name, "ostim_thread_start");
                const bool isEnd = !isStart && EqualsIgnoreCaseAscii(name, "ostim_thread_end");
                if (!isStart && !isEnd) {
                    return RE::BSEventNotifyControl::kContinue;
                }

                const auto now = std::chrono::steady_clock::now();
                const int threadId = static_cast<int>(std::lround(event->numArg));
                bool globalActive = false;
                {
                    std::scoped_lock lock(g_ostimThreadMutex);
                    if (isStart) {
                        g_activeOStimThreads.insert(threadId);
                        g_lastOStimStartAt = now;
                    } else {
                        g_activeOStimThreads.erase(threadId);
                    }
                    // Always suppress during player thread (threadID == 0); if no OStim faction
                    // resolved, also fall back to suppressing while any OStim thread is running.
                    globalActive = g_resolvedOStimFaction
                        ? g_activeOStimThreads.contains(0)
                        : !g_activeOStimThreads.empty();
                }

                std::shared_ptr<EventSweepState> state;
                {
                    std::scoped_lock lock(g_sweepLifetime.initMutex);
                    state = g_sweepLifetime.state;
                }
                if (state) {
                    state->scheduler.SetGlobalSceneActive(globalActive, now);
                    NotifySweepState(state);
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        [[nodiscard]] bool IsGamePausedOrEquipmentMenuOpen() noexcept {
            auto* ui = RE::UI::GetSingleton();
            if (!ui) {
                return false;
            }
            if (ui->GameIsPaused()) {
                return true;
            }
            return ui->IsMenuOpen(RE::InventoryMenu::MENU_NAME) ||
                   ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME) ||
                   ui->IsMenuOpen(RE::BarterMenu::MENU_NAME) ||
                   ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME) ||
                   ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME) ||
                   ui->IsMenuOpen(RE::GiftMenu::MENU_NAME);
        }

        [[nodiscard]] bool IsActorInSuppressedScene(RE::Actor* actor) noexcept {
            if (!actor || g_suppressionFactions.empty()) {
                return false;
            }
            const bool isPlayer = actor->IsPlayerRef();
            for (RE::TESFaction* faction : g_suppressionFactions) {
                if (faction && actor->GetFactionRank(faction, isPlayer) >= 0) {
                    return true;
                }
            }
            return false;
        }

        void ResolveSuppressionFactions(const Core::PluginConfig& cfg) {
            g_suppressionFactions.clear();
            g_resolvedOStimFaction = false;
            g_suppressAdultScenes = cfg.skyrimNetSuppressEventsInAdultScenes;

            auto* dataHandler = RE::TESDataHandler::GetSingleton();
            if (!dataHandler) {
                return;
            }

            auto addUniqueFaction = [&](RE::TESFaction* faction, bool isOStim) {
                if (!faction) {
                    return;
                }
                if (isOStim) {
                    g_resolvedOStimFaction = true;
                }
                if (std::find(g_suppressionFactions.begin(), g_suppressionFactions.end(), faction) ==
                    g_suppressionFactions.end()) {
                    g_suppressionFactions.push_back(faction);
                }
            };

            auto lookupFactionByEditorID = [&](std::string_view targetEdid) -> RE::TESFaction* {
                if (targetEdid.empty()) {
                    return nullptr;
                }
                for (RE::TESFaction* candidate : dataHandler->GetFormArray<RE::TESFaction>()) {
                    if (!candidate) {
                        continue;
                    }
                    const char* edid = candidate->GetFormEditorID();
                    if (edid && edid[0] != '\0' && EqualsIgnoreCaseAscii(edid, targetEdid)) {
                        return candidate;
                    }
                }
                return nullptr;
            };

            auto lookupPluginFaction = [&](std::string_view pluginName,
                                           std::uint32_t localFormID,
                                           std::string_view expectedEdid) -> RE::TESFaction* {
                RE::TESFaction* faction = dataHandler->LookupForm<RE::TESFaction>(
                    static_cast<RE::FormID>(localFormID),
                    pluginName);
                if (faction && !expectedEdid.empty()) {
                    const char* actualEdid = faction->GetFormEditorID();
                    if (actualEdid && actualEdid[0] != '\0' && !EqualsIgnoreCaseAscii(actualEdid, expectedEdid)) {
                        faction = nullptr;
                    }
                }
                return faction;
            };

            if (cfg.skyrimNetSuppressEventsInAdultScenes) {
                // SexLab Framework (1.6x & SexLab P+)
                addUniqueFaction(
                    lookupPluginFaction("SexLab.esm", 0x0000E50Fu, "SexLabAnimatingFaction"),
                    /*isOStim=*/false);
                addUniqueFaction(lookupFactionByEditorID("SexLabAnimatingFaction"), /*isOStim=*/false);

                // OStim Standalone / OStim NG
                addUniqueFaction(lookupPluginFaction("OStim.esp", 0x00000D93u, {}), /*isOStim=*/true);
                constexpr std::array<std::string_view, 4> kOStimFactionEdids{{
                    "OStimExcitementFaction",
                    "OStimActorCountFaction",
                    "OStimActorFaction",
                    "OStimActivelyInSceneFaction",
                }};
                for (const std::string_view edid : kOStimFactionEdids) {
                    addUniqueFaction(lookupFactionByEditorID(edid), /*isOStim=*/true);
                }
            }

            // User-configured extra suppression factions (Plugin.esp:FormID or EditorID)
            const auto extraSpecs = Core::ParseFormSpecList(cfg.skyrimNetSuppressEventFactions);
            for (const auto& spec : extraSpecs) {
                RE::TESFaction* resolved = nullptr;
                if (!spec.pluginName.empty()) {
                    resolved = dataHandler->LookupForm<RE::TESFaction>(
                        static_cast<RE::FormID>(spec.localFormID),
                        spec.pluginName);
                    if (!resolved) {
                        spdlog::warn(
                            "[SkyrimNet] SuppressEventFactions entry '{}:{:X}' did not resolve to a TESFaction.",
                            spec.pluginName,
                            spec.localFormID);
                    }
                } else if (!spec.editorID.empty()) {
                    resolved = lookupFactionByEditorID(spec.editorID);
                    if (!resolved) {
                        spdlog::warn(
                            "[SkyrimNet] SuppressEventFactions EditorID '{}' did not resolve "
                            "(use 'Plugin.esp:FormID' or enable po3_Tweaks Load EditorIDs).",
                            spec.editorID);
                    }
                }
                addUniqueFaction(resolved, /*isOStim=*/false);
            }

            if (!g_suppressionFactions.empty()) {
                spdlog::info(
                    "[SkyrimNet] Resolved {} outfit-change event suppression faction(s).",
                    g_suppressionFactions.size());
            }
        }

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

        [[nodiscard]] Core::OutfitChangeSnapshot BuildOutfitSnapshot(const ActorCoverageReport& report) noexcept {
            Core::OutfitChangeSnapshot snap{};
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
            const int heelHeightCm = static_cast<int>(GetHeelHeightCm(report));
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
                R"({{"eligible":true,"modesty":"{}","modestyRank":{},"isNaked":{},"fit":"{}","upperFit":"{}","legsFit":"{}","material":"{}","footwear":"{}","heelHeightCm":{},"visibleUnderwear":"{}","skinExposure":{},"warmth":{},"cleavagePct":{},"hasSkirt":{},"hasCloak":{},"hasHeadwear":{},"hasGloves":{},"hasFurTrim":{},"hasHeavyFur":{},"hasExposedBreasts":{},"hasExposedNipples":{},"hasExposedGenitals":{},"hasExposedButtocks":{},"hasExposedCleavage":{},"hasDeepCleavage":{},"hasTransparentBreasts":{},"hasTransparentNipples":{},"hasTransparentGenitals":{},"hasTransparentButtocks":{},"hasBareMidriff":{},"hasBareBack":{},"hasBareThighs":{},"hasBareShoulders":{},"hasBareHands":{},"hasSheerMidriff":{},"hasSheerBack":{},"hasSheerThighs":{},"hasIntimateExposure":{},"hasIntimateTransparency":{},"isNotable":{},"exposedIntimates":{},"transparentIntimates":{},"exposedAreas":{},"transparentAreas":{},"nakedAccessories":{}}})",
                ModestyTierToString(modesty),
                static_cast<int>(modesty),
                isNaked,
                ClothingFitToString(fit),
                ClothingFitToString(upperFit),
                ClothingFitToString(legsFit),
                OutfitMaterialToString(material),
                FootwearStyleToString(footwear),
                heelHeightCm,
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

        [[nodiscard]] std::string EscapeJsonString(std::string_view input) {
            std::string out;
            out.reserve(input.size() + 8u);
            for (const unsigned char ch : input) {
                switch (ch) {
                    case '"':
                        out.append("\\\"");
                        break;
                    case '\\':
                        out.append("\\\\");
                        break;
                    case '\b':
                        out.append("\\b");
                        break;
                    case '\f':
                        out.append("\\f");
                        break;
                    case '\n':
                        out.append("\\n");
                        break;
                    case '\r':
                        out.append("\\r");
                        break;
                    case '\t':
                        out.append("\\t");
                        break;
                    default:
                        if (ch < 0x20u) {
                            out.append(fmt::format("\\u{:04x}", static_cast<unsigned int>(ch)));
                        } else {
                            out.push_back(static_cast<char>(ch));
                        }
                        break;
                }
            }
            return out;
        }

        [[nodiscard]] std::string BuildOutfitChangeActionClause(
            RE::Actor* actor,
            const Core::OutfitChangeSnapshot& prev,
            const Core::OutfitChangeSnapshot& curr) {
            const int oldRank = static_cast<int>(prev.modesty);
            const int newRank = static_cast<int>(curr.modesty);

            const bool female = IsActorFemale(actor);
            const std::string_view poss = female ? "her" : "his";
            const std::string_view refl = female ? "herself" : "himself";

            // 1. Undressed completely
            if (curr.modesty == ModestyTier::Naked && prev.modesty != ModestyTier::Naked) {
                if (curr.hasAnyAccessory) {
                    return fmt::format(
                        "undressed, leaving {} unclothed apart from accessories.",
                        refl);
                }
                return fmt::format("undressed, leaving {} completely unclothed.", refl);
            }

            // 2. Dropped into explicit exposure (Explicit) from a more covered tier
            if (curr.modesty == ModestyTier::Explicit && oldRank > newRank) {
                if (curr.hasExposedNipples && curr.hasExposedGenitals) {
                    return fmt::format(
                        "changed into explicitly revealing attire, leaving {} chest and groin uncovered.",
                        poss);
                }
                if (curr.hasExposedNipples) {
                    return fmt::format(
                        "uncovered {} chest, leaving {} nipples exposed.",
                        poss,
                        poss);
                }
                if (curr.hasExposedGenitals) {
                    return fmt::format(
                        "uncovered {} lower body, leaving {} groin exposed.",
                        poss,
                        poss);
                }
                return "changed into explicitly revealing attire.";
            }

            // 3. Dropped from Covered / SemiCovered into Skimpy
            if (curr.modesty == ModestyTier::Skimpy &&
                (prev.modesty == ModestyTier::Covered || prev.modesty == ModestyTier::SemiCovered)) {
                if (curr.visibleUnderwear != VisibleUnderwear::None &&
                    prev.visibleUnderwear == VisibleUnderwear::None) {
                    return "stripped down to visible underwear.";
                }
                if (curr.hasIntimateTransparency && !prev.hasIntimateTransparency) {
                    return "changed into sheer, see-through clothing.";
                }
                return "changed into skimpy, revealing attire.";
            }

            // 4. Covered up from Naked / Explicit / Skimpy into Covered / SemiCovered
            if ((curr.modesty == ModestyTier::Covered || curr.modesty == ModestyTier::SemiCovered) &&
                oldRank <= static_cast<int>(ModestyTier::Skimpy)) {
                if (prev.modesty == ModestyTier::Naked) {
                    return fmt::format("got dressed, covering {} up.", refl);
                }
                if (curr.modesty == ModestyTier::Covered) {
                    return "changed into modest, full clothing.";
                }
                return "covered up in more modest attire.";
            }

            // 5. Partially dressed from Naked into Skimpy / Explicit
            if (prev.modesty == ModestyTier::Naked &&
                (curr.modesty == ModestyTier::Skimpy || curr.modesty == ModestyTier::Explicit)) {
                if (curr.visibleUnderwear != VisibleUnderwear::None) {
                    return "put on underwear, though remaining mostly uncovered.";
                }
                if (curr.hasIntimateTransparency) {
                    return "slipped into sheer, see-through attire.";
                }
                return "put on revealing attire.";
            }

            // 6. Same tier, but visible underwear newly exposed or sheer intimates newly appeared
            if (curr.visibleUnderwear != VisibleUnderwear::None &&
                prev.visibleUnderwear == VisibleUnderwear::None &&
                curr.modesty != ModestyTier::Naked) {
                return "removed outer layers, leaving underwear visible.";
            }
            if (curr.hasIntimateTransparency && !prev.hasIntimateTransparency) {
                return "changed into sheer, see-through clothing.";
            }

            return {};
        }

        void ProcessScheduledEventsOnMainThread(
            const std::shared_ptr<EventSweepState>& state,
            std::uint64_t expectedLoadEpoch) noexcept {
            struct InFlightGuard {
                std::shared_ptr<EventSweepState> s;
                ~InFlightGuard() {
                    if (s) {
                        {
                            std::scoped_lock cvLock(s->cvMutex);
                            s->mainThreadTaskInFlight = false;
                            ++s->generation;
                        }
                        s->cv.notify_one();
                    }
                }
            } guard{state};

            try {
                auto& runtime = CoverageRuntimeService::GetInstance();
                if (!state ||
                    runtime.IsShuttingDown() ||
                    runtime.GetLoadEpoch() != expectedLoadEpoch ||
                    !g_active.load(std::memory_order_acquire) ||
                    !g_eventsEnabled.load(std::memory_order_acquire) ||
                    !g_exports.registerEvent) {
                    return;
                }

                const auto now = std::chrono::steady_clock::now();

                // 1. Poll actors currently tracked inside a suppressed scene so post-scene grace
                //    starts as soon as the framework removes them from the animating faction.
                const auto suppressedActors = state->scheduler.CollectActiveSuppressedActors(now);
                for (const std::uint32_t formID : suppressedActors) {
                    auto* actor = RE::TESForm::LookupByID<RE::Actor>(formID);
                    const bool stillInScene =
                        actor && !actor->IsDeleted() && !actor->IsDead() && IsActorInSuppressedScene(actor);
                    state->scheduler.UpdateActorSceneState(formID, stillInScene, now);
                }

                // 1b. Self-heal global OStim scene state if ostim_thread_end was missed (e.g. aborted
                //     scene). Wait 3s after ostim_thread_start before polling player suppression
                //     factions so thread startup never races faction assignment.
                if (state->scheduler.IsGlobalSceneActive()) {
                    if (g_resolvedOStimFaction) {
                        constexpr auto kOStimStartupFactionGrace = std::chrono::seconds(3);
                        bool pastStartupGrace = false;
                        {
                            std::scoped_lock lock(g_ostimThreadMutex);
                            pastStartupGrace =
                                (g_lastOStimStartAt == std::chrono::steady_clock::time_point{}) ||
                                (now - g_lastOStimStartAt >= kOStimStartupFactionGrace);
                        }
                        if (pastStartupGrace) {
                            auto* player = RE::PlayerCharacter::GetSingleton();
                            const bool playerStillInScene =
                                player && !player->IsDeleted() && !player->IsDead() && IsActorInSuppressedScene(player);
                            if (!playerStillInScene) {
                                bool globalActive = false;
                                {
                                    std::scoped_lock lock(g_ostimThreadMutex);
                                    if (g_lastOStimStartAt == std::chrono::steady_clock::time_point{} ||
                                        now - g_lastOStimStartAt >= kOStimStartupFactionGrace) {
                                        g_activeOStimThreads.erase(0);
                                    }
                                    globalActive = g_activeOStimThreads.contains(0);
                                }
                                if (!globalActive) {
                                    state->scheduler.SetGlobalSceneActive(false, now);
                                }
                            }
                        }
                    }
                } else {
                    std::scoped_lock lock(g_ostimThreadMutex);
                    if (!g_activeOStimThreads.empty()) {
                        g_activeOStimThreads.clear();
                    }
                }

                // 2. Advance unpaused settle timers and collect ready transitions.
                const bool isPaused = IsGamePausedOrEquipmentMenuOpen();
                const auto readyTransitions = state->scheduler.CollectReadyTransitions(now, isPaused);
                if (readyTransitions.empty()) {
                    return;
                }

                const bool memoryReady = !g_exports.isMemorySystemReady || g_exports.isMemorySystemReady();
                const char* eventType =
                    g_exports.customSchemaRegistered ? kOutfitChangeEventType : "persistent_generic";

                for (const auto& transition : readyTransitions) {
                    if (runtime.IsShuttingDown() || runtime.GetLoadEpoch() != expectedLoadEpoch) {
                        return;
                    }
                    if (!memoryReady) {
                        state->scheduler.CommitTransitionOutcome(
                            transition.actorFormID,
                            transition.current,
                            now,
                            /*didEmitEvent=*/false,
                            /*enteredSuppressedScene=*/false);
                        continue;
                    }

                    auto* actor = RE::TESForm::LookupByID<RE::Actor>(transition.actorFormID);
                    if (!actor || actor->IsDeleted() || actor->IsDead() || !IsActorNearPlayer(actor)) {
                        state->scheduler.CommitTransitionOutcome(
                            transition.actorFormID,
                            transition.current,
                            now,
                            /*didEmitEvent=*/false,
                            /*enteredSuppressedScene=*/false);
                        continue;
                    }

                    if (IsActorInSuppressedScene(actor)) {
                        state->scheduler.CommitTransitionOutcome(
                            transition.actorFormID,
                            transition.current,
                            now,
                            /*didEmitEvent=*/false,
                            /*enteredSuppressedScene=*/true);
                        continue;
                    }

                    const std::string actionClause =
                        BuildOutfitChangeActionClause(actor, transition.previous, transition.current);
                    if (actionClause.empty()) {
                        state->scheduler.CommitTransitionOutcome(
                            transition.actorFormID,
                            transition.current,
                            now,
                            /*didEmitEvent=*/false,
                            /*enteredSuppressedScene=*/false);
                        continue;
                    }

                    const std::string actorName = SafeActorDisplayName(actor);
                    const std::string eventPayload = g_exports.customSchemaRegistered
                        ? fmt::format(
                              R"({{"actor":"{}","action":"{}"}})",
                              EscapeJsonString(actorName),
                              EscapeJsonString(actionClause))
                        : fmt::format("{} {}", actorName, actionClause);

                    state->scheduler.CommitTransitionOutcome(
                        transition.actorFormID,
                        transition.current,
                        now,
                        /*didEmitEvent=*/true,
                        /*enteredSuppressedScene=*/false);

                    const int eventId = g_exports.registerEvent(
                        eventType,
                        eventPayload.c_str(),
                        transition.actorFormID,
                        0u,
                        nullptr,
                        0u);
                    spdlog::debug(
                        "[SkyrimNet] Emitted settled outfit-change event '{}' (id={}) for {:08X}: {} {}",
                        eventType,
                        eventId,
                        transition.actorFormID,
                        actorName,
                        actionClause);
                }
            } catch (const std::exception& e) {
                spdlog::error("[SkyrimNet] Exception in ProcessScheduledEventsOnMainThread: {}", e.what());
            } catch (...) {
                spdlog::error("[SkyrimNet] Unknown exception in ProcessScheduledEventsOnMainThread.");
            }
        }

        std::shared_ptr<EventSweepState> EnsureSweepThreadStarted(const Core::OutfitChangeSchedulerConfig& cfg) {
            std::scoped_lock lock(g_sweepLifetime.initMutex);
            if (!g_sweepLifetime.state) {
                g_sweepLifetime.state = std::make_shared<EventSweepState>();
            }
            g_sweepLifetime.state->scheduler.Configure(cfg);
            if (g_sweepLifetime.thread.joinable()) {
                return g_sweepLifetime.state;
            }

            auto state = g_sweepLifetime.state;
            g_sweepLifetime.thread = std::thread([state]() {
                while (true) {
                    std::uint64_t seenGen = 0;
                    {
                        std::unique_lock cvLock(state->cvMutex);
                        state->cv.wait(cvLock, [&] {
                            return state->shuttingDown || !state->mainThreadTaskInFlight;
                        });
                        if (state->shuttingDown) {
                            return;
                        }
                        seenGen = state->generation;
                    }

                    const auto now = std::chrono::steady_clock::now();
                    const auto nextDeadline = state->scheduler.NextWakeDeadline(now);
                    if (!nextDeadline.has_value()) {
                        std::unique_lock cvLock(state->cvMutex);
                        state->cv.wait(cvLock, [&] {
                            return state->shuttingDown || state->generation != seenGen;
                        });
                        if (state->shuttingDown) {
                            return;
                        }
                        continue;
                    }

                    if (now < *nextDeadline) {
                        std::unique_lock cvLock(state->cvMutex);
                        state->cv.wait_until(cvLock, *nextDeadline, [&] {
                            return state->shuttingDown || state->generation != seenGen;
                        });
                        if (state->shuttingDown) {
                            return;
                        }
                        continue;
                    }

                    auto& runtime = CoverageRuntimeService::GetInstance();
                    if (runtime.IsShuttingDown()) {
                        return;
                    }
                    const std::uint64_t loadEpoch = runtime.GetLoadEpoch();

                    if (const auto* tasks = SKSE::GetTaskInterface()) {
                        {
                            std::scoped_lock cvLock(state->cvMutex);
                            if (state->shuttingDown) {
                                return;
                            }
                            state->mainThreadTaskInFlight = true;
                        }
                        tasks->AddTask([state, loadEpoch]() {
                            ProcessScheduledEventsOnMainThread(state, loadEpoch);
                        });
                    } else {
                        std::unique_lock cvLock(state->cvMutex);
                        state->cv.wait_for(cvLock, std::chrono::milliseconds(250), [&] {
                            return state->shuttingDown || state->generation != seenGen;
                        });
                    }
                }
            });
            return g_sweepLifetime.state;
        }

        void OnActorCoverageChanged(
            std::uint32_t actorFormID,
            const ActorCoverageReport* report,
            void*) noexcept {
            if (!report || actorFormID == 0u || !g_active.load(std::memory_order_acquire)) {
                return;
            }

            try {
                std::string serializedJson = SerializeOutfitStateJson(*report);
                {
                    std::scoped_lock lock(g_jsonCacheMutex);
                    g_cachedOutfitJson[actorFormID] = std::move(serializedJson);
                }

                if (!g_eventsEnabled.load(std::memory_order_acquire) || !g_exports.registerEvent) {
                    return;
                }

                std::shared_ptr<EventSweepState> state;
                {
                    std::scoped_lock lock(g_sweepLifetime.initMutex);
                    state = g_sweepLifetime.state;
                }
                if (!state) {
                    return;
                }

                auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
                if (!actor || actor->IsDeleted() || actor->IsDead()) {
                    state->scheduler.EraseActor(actorFormID);
                    return;
                }

                const auto now = std::chrono::steady_clock::now();
                const Core::OutfitChangeSnapshot current = BuildOutfitSnapshot(*report);
                const bool inSuppressedScene = IsActorInSuppressedScene(actor);
                const bool nearPlayer = IsActorNearPlayer(actor);
                const bool isPaused = IsGamePausedOrEquipmentMenuOpen();

                state->scheduler.ObserveActor(
                    actorFormID,
                    current,
                    now,
                    inSuppressedScene,
                    nearPlayer,
                    isPaused);
                NotifySweepState(state);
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
                std::scoped_lock lock(g_jsonCacheMutex);
                if (const auto it = g_cachedOutfitJson.find(actorFormID);
                    it != g_cachedOutfitJson.end() && !it->second.empty()) {
                    return it->second;
                }
            }

            // 2. Thread-safe coordinator cache hit (zero RE:: calls); backfill JSON cache so
            //    subsequent off-thread prompt renders never black out after ActorCacheTTLSeconds.
            ActorCoverageReport report{};
            if (runtime.TryGetCachedActorCoverage(actorFormID, &report)) {
                std::string serializedJson = SerializeOutfitStateJson(report);
                {
                    std::scoped_lock lock(g_jsonCacheMutex);
                    g_cachedOutfitJson[actorFormID] = serializedJson;
                }
                return serializedJson;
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

            const Core::PluginConfig cfg = CoverageRuntimeService::GetInstance().GetConfigSnapshot();
            g_eventsEnabled.store(cfg.skyrimNetEnableOutfitChangeEvents, std::memory_order_release);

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

            if (cfg.skyrimNetEnableOutfitChangeEvents) {
                ResolveSuppressionFactions(cfg);

                const Core::OutfitChangeSchedulerConfig schedulerCfg{
                    .settleWindow = std::chrono::milliseconds(cfg.skyrimNetEventSettleMs),
                    .cooldown = std::chrono::seconds(cfg.skyrimNetEventCooldownSeconds),
                    .loadGrace = kLoadGraceWindow,
                    .postSceneGrace = std::chrono::seconds(cfg.skyrimNetPostSceneGraceSeconds),
                    .scenePollInterval = kScenePollInterval,
                };
                (void)EnsureSweepThreadStarted(schedulerCfg);

                if (cfg.skyrimNetSuppressEventsInAdultScenes) {
                    auto* dataHandler = RE::TESDataHandler::GetSingleton();
                    const bool hasOStim =
                        (dataHandler && dataHandler->LookupModByName("OStim.esp") != nullptr) ||
                        (::GetModuleHandleW(L"OStim.dll") != nullptr);
                    if (hasOStim) {
                        if (auto* modCallbacks = SKSE::GetModCallbackEventSource()) {
                            modCallbacks->AddEventSink(&OStimModCallbackSink::GetInstance());
                            spdlog::info(
                                "[SkyrimNet] Registered OStim thread lifecycle suppression sink (factionResolved={}).",
                                g_resolvedOStimFaction);
                        }
                    }
                }

                if (g_exports.registerEventSchema) {
                    constexpr const char* kFieldsJson =
                        R"json([{"name":"actor","type":0,"required":true,"description":"Name of the actor"},{"name":"action","type":0,"required":true,"description":"Description of the clothing change"}])json";
                    constexpr const char* kFormatsJson =
                        R"json({"recent_events":"{{actor}} {{action}} ({{time_desc}})","raw":"{{actor}} {{action}}","compact":"{{actor}} {{action}}","verbose":"*{{action}}*"})json";
                    const std::string flagsJson = fmt::format(
                        R"json({{"ephemeral":false,"shortLived":false,"interrupt":false,"allowReaction":{}}})json",
                        cfg.skyrimNetAllowEventReaction ? "true" : "false");

                    g_exports.customSchemaRegistered = g_exports.registerEventSchema(
                        kOutfitChangeEventType,
                        "Outfit Change (Fashion Police)",
                        "Emitted after equip settling when a nearby actor notably undresses, covers up, "
                        "or switches into revealing or sheer attire.",
                        kFieldsJson,
                        kFormatsJson,
                        flagsJson.c_str());
                    if (g_exports.customSchemaRegistered) {
                        spdlog::info(
                            "[SkyrimNet] Registered custom event schema '{}' (settle={}ms, cooldown={}s, "
                            "allowReaction={}, suppressAdultScenes={}, postSceneGrace={}s).",
                            kOutfitChangeEventType,
                            cfg.skyrimNetEventSettleMs,
                            cfg.skyrimNetEventCooldownSeconds,
                            cfg.skyrimNetAllowEventReaction,
                            cfg.skyrimNetSuppressEventsInAdultScenes,
                            cfg.skyrimNetPostSceneGraceSeconds);
                    } else {
                        spdlog::warn(
                            "[SkyrimNet] Failed to register custom event schema '{}'; falling back to persistent_generic.",
                            kOutfitChangeEventType);
                    }
                }
            } else {
                spdlog::info("[SkyrimNet] Outfit-change events disabled via FashionPolice.ini.");
            }

            if (g_exports.registerDecorator || (cfg.skyrimNetEnableOutfitChangeEvents && g_exports.registerEvent)) {
                CoverageRuntimeService::GetInstance().RegisterCallback(&OnActorCoverageChanged, nullptr);
                if (cfg.skyrimNetEnableOutfitChangeEvents && g_exports.registerEvent) {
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
            {
                std::scoped_lock lock(g_jsonCacheMutex);
                g_cachedOutfitJson.clear();
            }
            {
                std::scoped_lock lock(g_ostimThreadMutex);
                g_activeOStimThreads.clear();
                g_lastOStimStartAt = {};
            }
            std::shared_ptr<EventSweepState> state;
            {
                std::scoped_lock lock(g_sweepLifetime.initMutex);
                state = g_sweepLifetime.state;
            }
            if (state) {
                state->scheduler.OnGameTransition(std::chrono::steady_clock::now());
                NotifySweepState(state);
            }
        } catch (...) {
        }
    }

    void UpdateSkyrimNetActorOutfitState(
        std::uint32_t actorFormID,
        const ActorCoverageReport& report) noexcept {
        if (actorFormID == 0u || !g_active.load(std::memory_order_acquire)) {
            return;
        }
        try {
            std::string serializedJson = SerializeOutfitStateJson(report);
            std::scoped_lock lock(g_jsonCacheMutex);
            g_cachedOutfitJson[actorFormID] = std::move(serializedJson);
        } catch (...) {
        }
    }

    void OnSkyrimNetActorErased(std::uint32_t actorFormID) noexcept {
        if (actorFormID == 0u || !g_active.load(std::memory_order_acquire)) {
            return;
        }
        try {
            {
                std::scoped_lock lock(g_jsonCacheMutex);
                g_cachedOutfitJson.erase(actorFormID);
            }
            std::shared_ptr<EventSweepState> state;
            {
                std::scoped_lock lock(g_sweepLifetime.initMutex);
                state = g_sweepLifetime.state;
            }
            if (state) {
                state->scheduler.EraseActor(actorFormID);
                NotifySweepState(state);
            }
        } catch (...) {
        }
    }

    void OnSkyrimNetActorUnloaded(std::uint32_t actorFormID) noexcept {
        if (actorFormID == 0u || !g_active.load(std::memory_order_acquire)) {
            return;
        }
        try {
            {
                std::scoped_lock lock(g_jsonCacheMutex);
                g_cachedOutfitJson.erase(actorFormID);
            }
            if (!g_eventsEnabled.load(std::memory_order_acquire)) {
                return;
            }
            std::shared_ptr<EventSweepState> state;
            {
                std::scoped_lock lock(g_sweepLifetime.initMutex);
                state = g_sweepLifetime.state;
            }
            if (state && state->scheduler.ResetActorBaseline(actorFormID)) {
                NotifySweepState(state);
            }
        } catch (...) {
        }
    }

    bool IsSkyrimNetIntegrationActive() noexcept {
        return g_active.load(std::memory_order_acquire);
    }

    SkyrimNetDiagnosticsSnapshot GetSkyrimNetDiagnostics() noexcept {
        SkyrimNetDiagnosticsSnapshot snap{};
        snap.initialized = g_initialized.load(std::memory_order_acquire);
        snap.active = g_active.load(std::memory_order_acquire);
        snap.eventsEnabled = g_eventsEnabled.load(std::memory_order_acquire);
        snap.customSchemaRegistered = g_exports.customSchemaRegistered;
        if (g_exports.getVersion) {
            try {
                snap.apiVersion = g_exports.getVersion();
            } catch (...) {
            }
        }
        snap.suppressionFactionCount = g_suppressionFactions.size();
        snap.resolvedOStimFaction = g_resolvedOStimFaction;
        try {
            {
                std::scoped_lock lock(g_ostimThreadMutex);
                snap.activeOStimThreadCount = g_activeOStimThreads.size();
            }
            {
                std::scoped_lock lock(g_jsonCacheMutex);
                snap.cachedOutfitJsonCount = g_cachedOutfitJson.size();
            }
            std::shared_ptr<EventSweepState> state;
            {
                std::scoped_lock lock(g_sweepLifetime.initMutex);
                state = g_sweepLifetime.state;
            }
            if (state) {
                snap.globalSceneActive = state->scheduler.IsGlobalSceneActive();
                snap.pendingTransitionCount = state->scheduler.PendingCount();
            }
        } catch (...) {
        }
        return snap;
    }

    std::string GetCachedOutfitStateJson(std::uint32_t actorFormID) {
        if (actorFormID == 0u) {
            return {};
        }
        try {
            std::scoped_lock lock(g_jsonCacheMutex);
            if (const auto it = g_cachedOutfitJson.find(actorFormID); it != g_cachedOutfitJson.end()) {
                return it->second;
            }
        } catch (...) {
        }
        return {};
    }

}  // namespace FashionPolice
