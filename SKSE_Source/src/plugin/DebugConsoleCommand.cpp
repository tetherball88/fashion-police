#include "PCH.h"

#include "plugin/DebugConsoleCommand.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include "FashionPoliceAPI.h"
#include "fashion_police/core/FashionPoliceCore.h"
#include "plugin/ActorEquipmentExtractor.h"
#include "plugin/CoverageRuntimeService.h"
#include "plugin/DebugBundleWriter.h"
#include "plugin/EquipDebounceSink.h"
#include "plugin/FormSyncService.h"
#include "plugin/SkyrimNetIntegration.h"

namespace FashionPolice {

    namespace {

        // Prioritized retail-stripped debug console slots disjoint from MARAS ('TestSeenData',
        // 'ClearAdaptedLight'), MORWHA ('DumpTexturePalette', 'ToggleWaterRadius'), OStimNet
        // ('OutputMemContexts'), hdtSMP64 ('ShowRenderPasses'), and CCExtender ('BetaComment').
        constexpr std::array<std::string_view, 8> kHostCandidates = {
            "DumpModelMap",
            "OutputAllocations",
            "AddWatchAddress",
            "RemoveWatchAddress",
            "OutputMemStats",
            "DumpNiUpdates",
            "ToggleCastShadows",
            "TestCode",
        };

        void PrintConsoleLine(std::string_view message) {
            if (auto* console = RE::ConsoleLog::GetSingleton()) {
                const std::string owned(message);
                console->Print("%s", owned.c_str());
            }
        }

        void PrintConsoleMultiline(const std::string& text) {
            std::istringstream iss(text);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                PrintConsoleLine(line);
            }
        }

        [[nodiscard]] std::string_view TrimView(std::string_view sv) noexcept {
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
                sv.remove_prefix(1);
            }
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
                sv.remove_suffix(1);
            }
            return sv;
        }

        [[nodiscard]] std::string StripSurroundingQuotes(std::string_view value) {
            value = TrimView(value);
            if (value.size() >= 2u &&
                ((value.front() == '"' && value.back() == '"') ||
                 (value.front() == '\'' && value.back() == '\''))) {
                value = TrimView(value.substr(1u, value.size() - 2u));
            }
            return std::string(value);
        }

        [[nodiscard]] bool CaseInsensitiveEquals(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) {
                return false;
            }
            for (std::size_t i = 0u; i < a.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i]))) {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
            std::string out(sv);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return out;
        }

        [[nodiscard]] std::string ExtractFirstTokenLower(std::string_view cmdLine) {
            const std::string_view trimmed = TrimView(cmdLine);
            std::size_t pos = 0u;
            while (pos < trimmed.size() && !std::isspace(static_cast<unsigned char>(trimmed[pos]))) {
                ++pos;
            }
            return ToLowerAscii(trimmed.substr(0u, pos));
        }

        [[nodiscard]] bool IsLoadedSessionReady() {
            if (auto* ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen(RE::MainMenu::MENU_NAME)) {
                return false;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            return player != nullptr && player->GetParentCell() != nullptr;
        }

        [[nodiscard]] std::string FormatTimestampNow() {
            const std::time_t now = std::time(nullptr);
            std::tm tmLocal{};
            localtime_s(&tmLocal, &now);
            char buf[32]{};
            std::snprintf(
                buf,
                sizeof(buf),
                "%04d-%02d-%02d %02d:%02d:%02d",
                tmLocal.tm_year + 1900,
                tmLocal.tm_mon + 1,
                tmLocal.tm_mday,
                tmLocal.tm_hour,
                tmLocal.tm_min,
                tmLocal.tm_sec);
            return buf;
        }

        [[nodiscard]] std::string SafeStr(const char* s) {
            return s ? std::string(s) : std::string{};
        }

        [[nodiscard]] std::string EscapeJsonString(std::string_view input) {
            std::string out;
            out.reserve(input.size() + 8u);
            for (const unsigned char ch : input) {
                switch (ch) {
                    case '"': out += "\\\""; break;
                    case '\\': out += "\\\\"; break;
                    case '\b': out += "\\b"; break;
                    case '\f': out += "\\f"; break;
                    case '\n': out += "\\n"; break;
                    case '\r': out += "\\r"; break;
                    case '\t': out += "\\t"; break;
                    default:
                        if (ch < 0x20u) {
                            char buf[8]{};
                            std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                            out += buf;
                        } else {
                            out.push_back(static_cast<char>(ch));
                        }
                        break;
                }
            }
            return out;
        }

        [[nodiscard]] std::string FormatJsonStringArray(const std::vector<std::string>& items) {
            std::string out = "[";
            for (std::size_t i = 0u; i < items.size(); ++i) {
                if (i > 0u) {
                    out += ", ";
                }
                out.push_back('"');
                out += EscapeJsonString(items[i]);
                out.push_back('"');
            }
            out.push_back(']');
            return out;
        }

        [[nodiscard]] std::string DescribeModFileState(std::string_view filename) {
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) {
                return "unknown (TESDataHandler null)";
            }
            if (const auto* f = dh->LookupLoadedModByName(filename)) {
                return fmt::format("LOADED [index {:02X}]", f->GetCompileIndex());
            }
            if (const auto* lf = dh->LookupLoadedLightModByName(filename)) {
                return fmt::format("LOADED [FE:{:03X}]", lf->GetSmallFileCompileIndex());
            }
            return "not loaded";
        }

        [[nodiscard]] RE::Actor* ResolveCrosshairActor() {
            if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
                const auto handle = pick->GetActiveTarget();
                if (const auto refPtr = handle.get()) {
                    if (auto* pickActor = refPtr->As<RE::Actor>()) {
                        return pickActor;
                    }
                }
            }
            return nullptr;
        }

        [[nodiscard]] std::string SafeActorLabel(RE::Actor* actor) {
            if (!actor) {
                return "<null>";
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
            return "<unnamed>";
        }

        void AppendActorDiagnosticsSection(
            std::ostringstream& os,
            RE::Actor* actor,
            std::string_view sectionTitle) {
            if (!actor) {
                return;
            }
            auto& runtime = CoverageRuntimeService::GetInstance();
            const std::uint32_t refId = actor->GetFormID();
            const auto* baseNpc = actor->GetActorBase();
            const std::uint32_t baseId = baseNpc ? baseNpc->GetFormID() : 0u;
            const bool isFemale = baseNpc && baseNpc->IsFemale();
            const auto* race = actor->GetRace();
            const char* raceName = (race && race->GetFullName()) ? race->GetFullName() : "";
            const std::uint32_t raceId = race ? race->GetFormID() : 0u;
            const auto* cell = actor->GetParentCell();
            const bool eligible = IsEligibleHumanoidActor(actor);
            const bool excluded = runtime.IsActorExcluded(actor);

            os << "\n--- " << sectionTitle << " ---\n";
            os << fmt::format(
                "RefID: 0x{:08X} | BaseID: 0x{:08X} | Name: '{}' | Sex: {} | Race: '{}' (0x{:08X})\n",
                refId,
                baseId,
                SafeActorLabel(actor),
                isFemale ? "Female" : "Male",
                raceName,
                raceId);
            os << fmt::format(
                "Flags: player={} 3DLoaded={} dead={} disabled={} deleted={} eligible={} excluded={}\n",
                actor->IsPlayerRef() ? "true" : "false",
                actor->Is3DLoaded() ? "true" : "false",
                actor->IsDead() ? "true" : "false",
                actor->IsDisabled() ? "true" : "false",
                actor->IsDeleted() ? "true" : "false",
                eligible ? "true" : "false",
                excluded ? "true" : "false");
            if (cell) {
                os << fmt::format(
                    "Cell:  '{}' (0x{:08X})\n",
                    cell->GetName() ? cell->GetName() : "",
                    cell->GetFormID());
            }

            // Equipment snapshot (body/hands/feet + worn armors & texture overrides)
            const auto equipSnap = ExtractActorFormSnapshot(actor);
            if (equipSnap.validActor) {
                os << fmt::format(
                    "Body Meshes: body='{}' (fallback='{}') | hands='{}' | feet='{}'\n",
                    equipSnap.primaryBodyRawModel,
                    equipSnap.fallbackBodyRawModel,
                    equipSnap.primaryHandsRawModel,
                    equipSnap.primaryFeetRawModel);
                os << fmt::format("Worn ARMA Entries ({}):\n", equipSnap.wornArmas.size());
                for (const auto& piece : equipSnap.wornArmas) {
                    const auto* armor = RE::TESForm::LookupByID<RE::TESObjectARMO>(piece.armorFormID);
                    const char* armorName = (armor && armor->GetName()) ? armor->GetName() : "";
                    const auto fpKws = InspectArmorActiveKeywords(armor);
                    std::string kwStr;
                    for (std::size_t i = 0u; i < fpKws.size(); ++i) {
                        if (i > 0u) {
                            kwStr += ",";
                        }
                        kwStr.append(fpKws[i]);
                    }
                    os << fmt::format(
                        "  - ARMO=0x{:08X} '{}' ({}:{:X}{}) | ARMA=0x{:08X} slotMask=0x{:08X} hint={} prio={} 3DVis={} | nif='{}' | texOvr={} | FP_KWs=[{}]\n",
                        piece.armorFormID,
                        armorName,
                        piece.pluginName,
                        piece.localFormID,
                        piece.isESL ? " ESL" : "",
                        piece.armaFormID,
                        piece.effectiveSlotMask,
                        static_cast<unsigned>(piece.primarySlotHint),
                        piece.priority,
                        piece.is3DNodeVisible ? "true" : "false",
                        piece.rawModelPath,
                        piece.textureOverrides.size(),
                        kwStr);
                    for (const auto& ovr : piece.textureOverrides) {
                        os << fmt::format(
                            "      texOvr(idx={}, name='{}'): diff='{}' norm='{}' glow='{}' cube='{}' envMask='{}'\n",
                            ovr.index3D,
                            ovr.name3D,
                            ovr.diffusePath,
                            ovr.normalPath,
                            ovr.glowPath,
                            ovr.cubemapPath,
                            ovr.envMaskPath);
                    }
                }
            } else {
                os << "Equipment Snapshot: unavailable (actor invalid or non-humanoid)\n";
            }

            // Live coverage report
            ActorCoverageReport report{};
            bool hasReport = runtime.TryGetCachedActorCoverage(refId, &report);
            const char* reportSource = hasReport ? "cached" : "evaluated";
            if (!hasReport && eligible && !excluded) {
                hasReport = runtime.GetActorCoverage(refId, &report);
            }
            if (hasReport) {
                const ModestyTier modesty = Core::GetModestyTierFromFlags(report.summaryFlags);
                const ClothingFit fit = ClassifyOverallOutfitFit(report, isFemale);
                const OutfitMaterial mat = ClassifyOverallOutfitMaterial(report, isFemale);
                const FootwearStyle footwear = ClassifyFootwearStyle(report);
                const std::uint8_t heelHeightCm = GetHeelHeightCm(report);
                const VisibleUnderwear underwear = ClassifyVisibleUnderwear(report);
                const float warmth = ComputeOutfitWarmth(report);
                const bool hasSkirt = HasSkirtEnclosure(report);

                os << fmt::format(
                    "Coverage Report ({}): modesty={} ({}) | skinExp={:.1f}% | contour={:.1f}% | warmth={:.1f} | fit={} | mat={} | footwear={} (heel={}cm) | underwear={} | skirt={} | nippleTrans={}%\n",
                    reportSource,
                    ModestyTierToString(modesty),
                    static_cast<int>(modesty),
                    report.overallSkinExposure,
                    report.overallContourFidelity,
                    warmth,
                    ClothingFitToString(fit),
                    OutfitMaterialToString(mat),
                    FootwearStyleToString(footwear),
                    static_cast<unsigned>(heelHeightCm),
                    VisibleUnderwearToString(underwear),
                    hasSkirt ? "true" : "false",
                    static_cast<unsigned>(report.nippleTransparencyPct));
                os << fmt::format("  SummaryFlags (0x{:08X}): {}\n",
                                  report.summaryFlags,
                                  Core::FormatSummaryFlags(report.summaryFlags));
                os << fmt::format("  WornGarments ({}): {}\n",
                                  static_cast<unsigned>(report.wornGarmentCount),
                                  Core::FormatWornGarments(report));
                os << "  Zones:\n";
                for (std::size_t z = 0u; z < static_cast<std::size_t>(Zone::Count); ++z) {
                    const auto zEnum = static_cast<Zone>(z);
                    const ZoneMetrics& zm = report.zones[z];
                    os << fmt::format(
                        "    - {:<12s} state={:<19s} cov={:5.1f}% bare={:5.1f}% opq={:5.1f}% trans={:5.1f}% vis={:5.1f}% cont={:5.1f}% st={:4.2f} tent={:4.2f} align={:4.2f} mat={:<11s} fit={}\n",
                        ZoneToString(zEnum),
                        ZoneStateToString(zm.state),
                        zm.geometricCoverage * 100.0f,
                        GetZoneBareExposure(zm) * 100.0f,
                        zm.materialOpacity * 100.0f,
                        GetZoneTransparency(zm) * 100.0f,
                        zm.skinVisibility * 100.0f,
                        zm.contourFidelity * 100.0f,
                        zm.medianStandoffUnits,
                        zm.tentingDeltaUnits,
                        zm.normalAlignment,
                        MaterialKindToString(zm.dominantMaterial),
                        ClothingFitToString(ClassifyZoneFit(zm)));
                }
            } else {
                os << "Coverage Report: unavailable (ineligible, excluded, or evaluation returned false)\n";
            }

            // Live FP_* factions on actor
            const auto activeFactions = InspectActorActiveFactions(actor);
            os << fmt::format("Active FP_* Factions ({}):\n", activeFactions.size());
            for (const auto& [name, rank] : activeFactions) {
                os << fmt::format("  - {} = {}\n", name, rank);
            }

            // Cached SkyrimNet decorator JSON
            if (const std::string snJson = GetCachedOutfitStateJson(refId); !snJson.empty()) {
                os << "SkyrimNet Cached fp_get_outfit_state JSON:\n  " << snJson << "\n";
            }
        }

        [[nodiscard]] std::string BuildEffectiveConfigJson() {
            const auto& runtime = CoverageRuntimeService::GetInstance();
            const Core::PluginConfig cfg = runtime.GetConfigSnapshot();
            const auto rtDiag = runtime.GetDiagnosticsSnapshot();
            const auto fsDiag = GetFormSyncDiagnostics();
            const auto snDiag = GetSkyrimNetDiagnostics();

            std::string activeLogLevel = "unknown";
            if (auto logger = spdlog::default_logger()) {
                const auto sv = spdlog::level::to_string_view(logger->level());
                activeLogLevel.assign(sv.data(), sv.size());
            }

            std::ostringstream os;
            os << "{\n";
            os << "  \"general\": {\n";
            os << "    \"enableActorFactions\": " << (cfg.enableActorFactions ? "true" : "false") << ",\n";
            os << "    \"enableArmorKeywords\": " << (cfg.enableArmorKeywords ? "true" : "false") << ",\n";
            os << "    \"vanillaNakedComments\": \""
               << Core::VanillaNakedCommentsModeToString(cfg.vanillaNakedComments) << "\",\n";
            os << "    \"configuredLogLevel\": \"" << EscapeJsonString(cfg.logLevel) << "\",\n";
            os << "    \"activeSpdlogLevel\": \"" << EscapeJsonString(activeLogLevel) << "\"\n";
            os << "  },\n";
            os << "  \"cache\": {\n";
            os << "    \"enableDiskCache\": " << (cfg.enableDiskCache ? "true" : "false") << ",\n";
            os << "    \"actorCacheTtlSeconds\": " << cfg.actorCacheTtlSeconds << ",\n";
            os << "    \"workerThreads\": " << cfg.workerThreads << ",\n";
            os << "    \"tier1PieceCount\": " << rtDiag.tier1PieceCount << ",\n";
            os << "    \"cacheFilePath\": \"" << EscapeJsonString(WideToUtf8(rtDiag.cacheFilePath.wstring())) << "\"\n";
            os << "  },\n";
            os << "  \"debounce\": {\n";
            os << "    \"equipDebounceMs\": " << cfg.equipDebounceMs << "\n";
            os << "  },\n";
            os << "  \"exclusions\": {\n";
            os << "    \"excludedNpcs\": " << FormatJsonStringArray(cfg.excludedNpcs) << ",\n";
            os << "    \"hasEditorIdRules\": " << (rtDiag.hasEditorIdExclusionRules ? "true" : "false") << "\n";
            os << "  },\n";
            os << "  \"skyrimNet\": {\n";
            os << "    \"initialized\": " << (snDiag.initialized ? "true" : "false") << ",\n";
            os << "    \"active\": " << (snDiag.active ? "true" : "false") << ",\n";
            os << "    \"apiVersion\": " << snDiag.apiVersion << ",\n";
            os << "    \"enableOutfitChangeEvents\": " << (cfg.skyrimNetEnableOutfitChangeEvents ? "true" : "false") << ",\n";
            os << "    \"allowEventReaction\": " << (cfg.skyrimNetAllowEventReaction ? "true" : "false") << ",\n";
            os << "    \"eventSettleMs\": " << cfg.skyrimNetEventSettleMs << ",\n";
            os << "    \"eventCooldownSeconds\": " << cfg.skyrimNetEventCooldownSeconds << ",\n";
            os << "    \"suppressEventsInAdultScenes\": " << (cfg.skyrimNetSuppressEventsInAdultScenes ? "true" : "false") << ",\n";
            os << "    \"postSceneGraceSeconds\": " << cfg.skyrimNetPostSceneGraceSeconds << ",\n";
            os << "    \"suppressEventFactions\": " << FormatJsonStringArray(cfg.skyrimNetSuppressEventFactions) << ",\n";
            os << "    \"resolvedSuppressionFactions\": " << snDiag.suppressionFactionCount << "\n";
            os << "  },\n";
            os << "  \"formSync\": {\n";
            os << "    \"formsReady\": " << (fsDiag.formsReady ? "true" : "false") << ",\n";
            os << "    \"resolvedFactions\": " << fsDiag.resolvedFactionCount << ",\n";
            os << "    \"totalFactions\": " << fsDiag.totalFactionCount << ",\n";
            os << "    \"resolvedArmorKeywords\": " << fsDiag.resolvedArmorKeywordCount << ",\n";
            os << "    \"totalArmorKeywords\": " << fsDiag.totalArmorKeywordCount << ",\n";
            os << "    \"syncedArmorsInSession\": " << fsDiag.syncedArmorCount << ",\n";
            os << "    \"vanillaNakedCommentsPatched\": "
               << (fsDiag.vanillaNakedCommentsPatched ? "true" : "false") << ",\n";
            os << "    \"vanillaNakedCommentsRemoved\": " << fsDiag.vanillaNakedCommentsRemovedCount << ",\n";
            os << "    \"vanillaNakedCommentsInserted\": " << fsDiag.vanillaNakedCommentsInsertedCount << "\n";
            os << "  }\n";
            os << "}\n";
            return os.str();
        }

        [[nodiscard]] std::string BuildDiagnosticsText(
            const std::string& note,
            RE::TESObjectREFR* selectedRef,
            bool sessionLoaded) {
            std::ostringstream os;

            const auto& runtime = CoverageRuntimeService::GetInstance();
            const Core::PluginConfig cfg = runtime.GetConfigSnapshot();
            const auto rtDiag = runtime.GetDiagnosticsSnapshot();
            const auto fsDiag = GetFormSyncDiagnostics();
            const auto snDiag = GetSkyrimNetDiagnostics();
            const auto& debounce = EquipDebounceSink::GetInstance();
            const std::filesystem::path dataRoot =
                rtDiag.dataRoot.empty() ? std::filesystem::path(L"Data") : rtDiag.dataRoot;

            os << "========================================================================\n";
            os << "Fashion Police Debug Diagnostic Snapshot\n";
            os << "========================================================================\n";
            os << "Generated:     " << FormatTimestampNow() << " (local)\n";
            if (!note.empty()) {
                os << "User Note:     " << note << "\n";
            }

            // 1. Runtime & Versions
            os << "\n--- 1. Runtime & Versions ---\n";
            const char* runtimeFlavor = REL::Module::IsVR() ? "VR" : (REL::Module::IsAE() ? "AE" : "SE");
            os << "Skyrim Runtime:       " << REL::Module::get().version().string() << " (" << runtimeFlavor << ")\n";
            if (const auto* decl = SKSE::PluginDeclaration::GetSingleton()) {
                os << "FashionPolice DLL:    " << decl->GetVersion().string()
                   << " (API v" << runtime.GetVersion() << ")\n";
            } else {
                os << "FashionPolice DLL:    unknown (API v" << runtime.GetVersion() << ")\n";
            }
            os << "Resolved Data Root:   " << WideToUtf8(dataRoot.wstring()) << "\n";
            os << "TT_FashionPolice.esp: " << DescribeModFileState("TT_FashionPolice.esp") << "\n";

            static constexpr const char* kCompanionPlugins[] = {
                "TT_FashionPolice_CondiExp_Patch.esp",
                "SkyrimNet.esp",
                "OStim.esp",
                "SexLab.esm",
                "Frostfall.esp",
                "SunHelmSurvival.esp",
                "HypothermiaPlus.esp",
                "Frostbite.esp",
            };
            os << "Companion Plugins:\n";
            for (const char* esp : kCompanionPlugins) {
                os << fmt::format("  - {:<36s} {}\n", esp, DescribeModFileState(esp));
            }

            const auto loadInfo = GetCapturedSkseLoadInfo();
            if (loadInfo.skseVersion != 0u) {
                os << "SKSE Version:         " << FormatPackedSkseVersion(loadInfo.skseVersion) << "\n";
            }
            if (!loadInfo.sksePluginVersions.empty()) {
                os << "SKSE GetPluginInfo():\n";
                for (const auto& [name, ver] : loadInfo.sksePluginVersions) {
                    os << "  - " << name << ": " << ver << "\n";
                }
            }

            // 2. Loaded DLL Modules
            os << "\n--- 2. Loaded DLL Modules ---\n";
            struct DllCheck {
                const char* label;
                const wchar_t* moduleName;
            };
            static constexpr DllCheck kDllChecks[] = {
                {"FashionPolice.dll", L"FashionPolice.dll"},
                {"FashionPoliceSurvivalBridge.dll", L"FashionPoliceSurvivalBridge.dll"},
                {"OpenAnimationReplacer.dll", L"OpenAnimationReplacer.dll"},
                {"OpenAnimationReplacer-FashionPoliceConditions.dll",
                 L"OpenAnimationReplacer-FashionPoliceConditions.dll"},
                {"SkyrimNet.dll", L"SkyrimNet.dll"},
                {"BodyLanguage.dll", L"BodyLanguage.dll"},
                {"skee64.dll", L"skee64.dll"},
                {"skeevr.dll", L"skeevr.dll"},
                {"OBody.dll", L"OBody.dll"},
                {"po3_Tweaks.dll", L"po3_Tweaks.dll"},
                {"po3_PapyrusExtender.dll", L"po3_PapyrusExtender.dll"},
                {"MoreInformativeConsole.dll", L"MoreInformativeConsole.dll"},
                {"OStim.dll", L"OStim.dll"},
                {"SexLabUtil.dll", L"SexLabUtil.dll"},
                {"hdtSMP64.dll", L"hdtSMP64.dll"},
            };
            for (const auto& chk : kDllChecks) {
                const auto probe = QueryLoadedModule(chk.moduleName);
                if (probe.loaded) {
                    os << "  [LOADED]  " << chk.label;
                    if (!probe.version.empty()) {
                        os << " (v" << probe.version << ")";
                    }
                    if (!probe.path.empty()) {
                        os << " -> " << probe.path;
                    }
                    os << "\n";
                } else {
                    os << "  [ABSENT]  " << chk.label << "\n";
                }
            }

            // 3. Fashion Police Subsystems, Caches & Integrations
            os << "\n--- 3. Fashion Police Subsystems & Integrations ---\n";
            os << fmt::format(
                "FormSyncService:      formsReady={} factions={}/{} armorKeywords={}/{} syncedArmors={} mainTid={} onMainThread={}\n",
                fsDiag.formsReady ? "true" : "false",
                fsDiag.resolvedFactionCount,
                fsDiag.totalFactionCount,
                fsDiag.resolvedArmorKeywordCount,
                fsDiag.totalArmorKeywordCount,
                fsDiag.syncedArmorCount,
                fsDiag.mainThreadId,
                IsOnMainThread() ? "true" : "false");
            os << fmt::format(
                "WICommentNaked Patch: mode={} patched={} (removed={}, inserted={})\n",
                Core::VanillaNakedCommentsModeToString(cfg.vanillaNakedComments),
                fsDiag.vanillaNakedCommentsPatched ? "true" : "false",
                fsDiag.vanillaNakedCommentsRemovedCount,
                fsDiag.vanillaNakedCommentsInsertedCount);

            std::error_code ec;
            const bool cacheExists = !rtDiag.cacheFilePath.empty() && std::filesystem::exists(rtDiag.cacheFilePath, ec);
            const std::uint64_t cacheDiskBytes =
                cacheExists ? std::filesystem::file_size(rtDiag.cacheFilePath, ec) : 0u;
            os << fmt::format(
                "Runtime & Cache:      loadEpoch={} tier1Pieces={} diskCache={} (exists={}, size={}) workers={} (pendingJobs={})\n",
                rtDiag.loadEpoch,
                rtDiag.tier1PieceCount,
                cfg.enableDiskCache ? "on" : "off",
                cacheExists ? "yes" : "no",
                FormatByteSize(cacheDiskBytes),
                rtDiag.workerThreadCount,
                rtDiag.pendingWorkerJobs);
            os << fmt::format(
                "EquipDebounceSink:    registered={} pendingActors={} debounceMs={} ttlSec={:.1f}\n",
                debounce.IsRegistered() ? "true" : "false",
                debounce.GetPendingActorCount(),
                cfg.equipDebounceMs,
                cfg.actorCacheTtlSeconds);

            const bool runtimeEditorIdsAvailable = (RE::TESForm::LookupByEditorID("Player") != nullptr);
            os << fmt::format(
                "EditorIDs & Excl:     runtimeEditorIds={} excludedNpcRules={} hasEditorIdRules={}\n",
                runtimeEditorIdsAvailable ? "available" : "stripped (po3_Tweaks Load EditorIDs off/absent)",
                cfg.excludedNpcs.size(),
                rtDiag.hasEditorIdExclusionRules ? "true" : "false");

            os << fmt::format(
                "SkyrimNet:            initialized={} active={} apiVer={} eventsEnabled={} allowReaction={} customSchema={} suppressionFactions={} (ostimFaction={}) activeOStimThreads={} globalScene={} cachedJsons={} pendingTransitions={}\n",
                snDiag.initialized ? "true" : "false",
                snDiag.active ? "true" : "false",
                snDiag.apiVersion,
                snDiag.eventsEnabled ? "true" : "false",
                cfg.skyrimNetAllowEventReaction ? "true" : "false",
                snDiag.customSchemaRegistered ? "true" : "false",
                snDiag.suppressionFactionCount,
                snDiag.resolvedOStimFaction ? "true" : "false",
                snDiag.activeOStimThreadCount,
                snDiag.globalSceneActive ? "true" : "false",
                snDiag.cachedOutfitJsonCount,
                snDiag.pendingTransitionCount);

            // Check SkyrimNet external prompt bundle presence
            {
                const std::filesystem::path extRoot =
                    dataRoot / L"SKSE" / L"Plugins" / L"SkyrimNet" / L"external" / L"tetherball88.fashionpolice";
                if (std::filesystem::exists(extRoot, ec)) {
                    std::size_t fileCount = 0u;
                    for (const auto& entry : std::filesystem::recursive_directory_iterator(extRoot, ec)) {
                        if (entry.is_regular_file(ec)) {
                            ++fileCount;
                        }
                    }
                    os << "SkyrimNet External:   PRESENT (" << fileCount
                       << " files in tetherball88.fashionpolice)\n";
                } else {
                    os << "SkyrimNet External:   ABSENT (Data/SKSE/Plugins/SkyrimNet/external/tetherball88.fashionpolice)\n";
                }
            }

            // 4. Active Session Context
            os << "\n--- 4. Active Session Context ---\n";
            os << "Session Loaded:       " << (sessionLoaded ? "yes" : "no (Main Menu / loading)") << "\n";
            if (sessionLoaded) {
                if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                    const auto* pCell = player->GetParentCell();
                    const auto* pLoc = player->GetCurrentLocation();
                    os << fmt::format(
                        "Player:               '{}' (0x{:08X}) cell='{}' (0x{:08X}) loc='{}'\n",
                        SafeActorLabel(player),
                        player->GetFormID(),
                        (pCell && pCell->GetName()) ? pCell->GetName() : "",
                        pCell ? pCell->GetFormID() : 0u,
                        (pLoc && pLoc->GetName()) ? pLoc->GetName() : "");
                }
            }

            // 5. Recent crash logs (filenames & sizes only)
            const auto skseLogDir = GetSkseLogDirectory();
            const auto recentCrashes = ListRecentCrashLogs(skseLogDir);
            if (!recentCrashes.empty()) {
                os << "\n--- 5. Recent Crash Logs (< 24h in SKSE dir, not bundled automatically) ---\n";
                for (const auto& c : recentCrashes) {
                    os << "  - " << c << "\n";
                }
            }

            // 6. Inspected Actor Snapshots (Console selected ref / crosshair actor + Player)
            if (sessionLoaded) {
                RE::Actor* player = RE::PlayerCharacter::GetSingleton();
                RE::Actor* focusActor = nullptr;
                std::string_view focusTitle = "6. Selected Actor Snapshot";

                if (selectedRef) {
                    focusActor = selectedRef->As<RE::Actor>();
                    if (!focusActor) {
                        const char* refName = selectedRef->GetDisplayFullName();
                        if (!refName || refName[0] == '\0') {
                            refName = selectedRef->GetName();
                        }
                        const RE::FormID baseId =
                            selectedRef->GetBaseObject() ? selectedRef->GetBaseObject()->GetFormID() : 0u;
                        os << "\n--- 6. Console Selected Reference (Non-Actor) ---\n";
                        os << fmt::format(
                            "RefID: 0x{:08X} | BaseID: 0x{:08X} | Name: '{}'\n",
                            selectedRef->GetFormID(),
                            baseId,
                            (refName && refName[0] != '\0') ? refName : "(unnamed)");
                    } else {
                        focusTitle = "6. Console Selected Actor Snapshot";
                    }
                } else if (auto* crossActor = ResolveCrosshairActor()) {
                    focusActor = crossActor;
                    focusTitle = "6. Crosshair Target Actor Snapshot";
                }

                if (focusActor && focusActor != player) {
                    AppendActorDiagnosticsSection(os, focusActor, focusTitle);
                }
                if (player) {
                    AppendActorDiagnosticsSection(
                        os,
                        player,
                        (focusActor && focusActor != player)
                            ? "7. Player Actor Snapshot"
                            : "6. Player Actor Snapshot");
                }
            }

            return os.str();
        }

        void PrintStatusToConsole(RE::TESObjectREFR* selectedRef) {
            const bool sessionLoaded = IsLoadedSessionReady();
            const auto& runtime = CoverageRuntimeService::GetInstance();
            const Core::PluginConfig cfg = runtime.GetConfigSnapshot();
            const auto rtDiag = runtime.GetDiagnosticsSnapshot();
            const auto fsDiag = GetFormSyncDiagnostics();
            const auto snDiag = GetSkyrimNetDiagnostics();
            const auto& debounce = EquipDebounceSink::GetInstance();
            const char* runtimeFlavor = REL::Module::IsVR() ? "VR" : (REL::Module::IsAE() ? "AE" : "SE");

            const std::string verStr = []() {
                if (const auto* decl = SKSE::PluginDeclaration::GetSingleton()) {
                    return decl->GetVersion().string();
                }
                return std::string("unknown");
            }();

            const bool survivalBridgeLoaded = QueryLoadedModule(L"FashionPoliceSurvivalBridge.dll").loaded;
            const bool oarAddonLoaded =
                QueryLoadedModule(L"OpenAnimationReplacer-FashionPoliceConditions.dll").loaded;

            std::ostringstream os;
            os << "[FashionPolice] v" << verStr
               << " (API v" << runtime.GetVersion() << ")"
               << " | Skyrim " << REL::Module::get().version().string() << " (" << runtimeFlavor << ")"
               << " | LogLevel=" << cfg.logLevel << "\n";
            os << fmt::format(
                "  Forms:   TT_FashionPolice.esp={} | Factions={}/{} | Keywords={}/{} | SyncedArmors={}\n",
                fsDiag.formsReady ? "OK" : "MISSING",
                fsDiag.resolvedFactionCount,
                fsDiag.totalFactionCount,
                fsDiag.resolvedArmorKeywordCount,
                fsDiag.totalArmorKeywordCount,
                fsDiag.syncedArmorCount);
            os << fmt::format(
                "  Cache:   Tier1Pieces={} | DiskCache={} | Workers={} (queued={}) | DebouncePending={}\n",
                rtDiag.tier1PieceCount,
                cfg.enableDiskCache ? "on" : "off",
                rtDiag.workerThreadCount,
                rtDiag.pendingWorkerJobs,
                debounce.GetPendingActorCount());
            os << fmt::format(
                "  Addons:  SkyrimNet={} | SurvivalBridge={} | OARConditions={}\n",
                snDiag.active ? (snDiag.eventsEnabled ? "OK (Events)" : "OK (BioOnly)") : "OFF",
                survivalBridgeLoaded ? "LOADED" : "no",
                oarAddonLoaded ? "LOADED" : "no");

            if (sessionLoaded) {
                RE::Actor* targetActor = selectedRef ? selectedRef->As<RE::Actor>() : nullptr;
                if (!targetActor) {
                    targetActor = ResolveCrosshairActor();
                }
                if (!targetActor) {
                    targetActor = RE::PlayerCharacter::GetSingleton();
                }
                if (targetActor) {
                    ActorCoverageReport report{};
                    if (CoverageRuntimeService::GetInstance().TryGetCachedActorCoverage(
                            targetActor->GetFormID(), &report) ||
                        CoverageRuntimeService::GetInstance().GetActorCoverage(
                            targetActor->GetFormID(), &report)) {
                        const ModestyTier modesty = Core::GetModestyTierFromFlags(report.summaryFlags);
                        const bool isFemale = targetActor->GetActorBase() && targetActor->GetActorBase()->IsFemale();
                        os << fmt::format(
                            "  Target:  '{}' (0x{:08X}) | modesty={} | skinExp={:.1f}% | contour={:.1f}% | warmth={:.1f} | fit={} | mat={} | footwear={}\n",
                            SafeActorLabel(targetActor),
                            targetActor->GetFormID(),
                            ModestyTierToString(modesty),
                            report.overallSkinExposure,
                            report.overallContourFidelity,
                            ComputeOutfitWarmth(report),
                            ClothingFitToString(ClassifyOverallOutfitFit(report, isFemale)),
                            OutfitMaterialToString(ClassifyOverallOutfitMaterial(report, isFemale)),
                            FootwearStyleToString(ClassifyFootwearStyle(report)));
                    }
                }
            } else {
                os << "  Target:  (no active save loaded)\n";
            }

            os << "  Run 'fashionpolice debug [note]' (or 'fpdebug [note]') to zip logs, configs & diagnostics.";
            PrintConsoleMultiline(os.str());
        }

        void PrintHelpToConsole() {
            PrintConsoleLine("[FashionPolice] Console commands:");
            PrintConsoleLine("  fashionpolice debug [note]  - Zip logs, configs, load order & actor diagnostics into a .zip");
            PrintConsoleLine("  fpdebug [note]              - Short alias for 'fashionpolice debug'");
            PrintConsoleLine("  fashionpolice status        - Print live Fashion Police status & target coverage summary");
            PrintConsoleLine("  fashionpolice help          - Show this help message");
            PrintConsoleLine("  (Tip: Click an NPC in console before running 'fashionpolice debug' to include their full outfit/zone report.)");
        }

        void RunDebugBundleExport(const std::string& note, RE::TESObjectREFR* selectedRef) {
            const bool sessionLoaded = IsLoadedSessionReady();
            const auto rtDiag = CoverageRuntimeService::GetInstance().GetDiagnosticsSnapshot();

            DebugBundleRequest req{};
            req.userNote = note;
            req.dataRoot = rtDiag.dataRoot;

            try {
                req.generatedEntries.push_back(GeneratedBundleEntry{
                    .archivePath = "diagnostics/diagnostics.txt",
                    .content = BuildDiagnosticsText(note, selectedRef, sessionLoaded),
                });
                req.generatedEntries.push_back(GeneratedBundleEntry{
                    .archivePath = "diagnostics/effective_config.json",
                    .content = BuildEffectiveConfigJson(),
                });
            } catch (const std::exception& e) {
                spdlog::error("[DebugConsoleCommand] Exception preparing debug bundle data: {}", e.what());
                PrintConsoleLine(fmt::format("[FashionPolice] ERROR preparing debug bundle: {}", e.what()));
                return;
            } catch (...) {
                spdlog::error("[DebugConsoleCommand] Unknown exception preparing debug bundle data.");
                PrintConsoleLine("[FashionPolice] ERROR preparing debug bundle: unknown exception.");
                return;
            }

            const auto outcome = WriteDebugBundleZip(req);
            if (!outcome.ok) {
                PrintConsoleLine(fmt::format("[FashionPolice] ERROR creating debug archive: {}", outcome.error));
                return;
            }

            PrintConsoleLine("========================================================================");
            PrintConsoleLine(fmt::format(
                "[FashionPolice] Debug bundle created in {} ms ({} files, {} -> {}):",
                outcome.elapsedMs,
                outcome.entryCount,
                FormatByteSize(outcome.totalRawBytes),
                FormatByteSize(outcome.totalZipBytes)));
            PrintConsoleLine("  " + outcome.zipPathUtf8);
            if (outcome.copiedToClipboard) {
                PrintConsoleLine(
                    "[FashionPolice] Path copied to clipboard! Paste into File Explorer or Discord to share.");
            }
            if (!outcome.missingCoreLogs.empty()) {
                std::string missed;
                for (std::size_t i = 0u; i < outcome.missingCoreLogs.size(); ++i) {
                    if (i > 0u) {
                        missed += ", ";
                    }
                    missed += outcome.missingCoreLogs[i];
                }
                PrintConsoleLine("[FashionPolice] Note - core log(s) not found: " + missed);
            }
            PrintConsoleLine("========================================================================");
        }

        bool ExecuteDebugConsoleCommand(
            const RE::SCRIPT_PARAMETER* a_paramInfo,
            RE::SCRIPT_FUNCTION::ScriptData* a_scriptData,
            RE::TESObjectREFR* a_thisObj,
            RE::TESObjectREFR* a_containingObj,
            RE::Script* a_scriptObj,
            RE::ScriptLocals* a_locals,
            double& a_result,
            std::uint32_t& a_opcodeOffsetPtr) {
            a_result = 0.0;

            try {
                char rawArg1[1024]{};
                char rawArg2[1024]{};
                if (a_paramInfo && a_scriptData) {
                    if (!RE::Script::ParseParameters(
                            a_paramInfo,
                            a_scriptData,
                            a_opcodeOffsetPtr,
                            a_thisObj,
                            a_containingObj,
                            a_scriptObj,
                            a_locals,
                            static_cast<char*>(rawArg1),
                            static_cast<char*>(rawArg2))) {
                        PrintConsoleLine("[FashionPolice] Failed to parse console command arguments.");
                        PrintHelpToConsole();
                        return true;
                    }
                }
                rawArg1[sizeof(rawArg1) - 1u] = '\0';
                rawArg2[sizeof(rawArg2) - 1u] = '\0';

                const std::string invokedName =
                    a_scriptObj ? ExtractFirstTokenLower(a_scriptObj->GetCommand()) : "";
                const std::string arg1 = StripSurroundingQuotes(rawArg1);
                const std::string arg2 = StripSurroundingQuotes(rawArg2);

                // `fpdebug [note]` runs the debug bundle immediately
                if (invokedName == "fpdebug") {
                    std::string note = arg1;
                    if (!arg2.empty()) {
                        if (!note.empty()) {
                            note += " ";
                        }
                        note += arg2;
                    }
                    RunDebugBundleExport(note, a_thisObj);
                    return true;
                }

                if (CaseInsensitiveEquals(arg1, "debug") ||
                    CaseInsensitiveEquals(arg1, "diag") ||
                    CaseInsensitiveEquals(arg1, "bundle") ||
                    CaseInsensitiveEquals(arg1, "report")) {
                    RunDebugBundleExport(arg2, a_thisObj);
                    return true;
                }

                if (CaseInsensitiveEquals(arg1, "status")) {
                    PrintStatusToConsole(a_thisObj);
                    return true;
                }

                if (arg1.empty() ||
                    CaseInsensitiveEquals(arg1, "help") ||
                    arg1 == "?") {
                    PrintHelpToConsole();
                    return true;
                }

                PrintConsoleLine(fmt::format("[FashionPolice] Unknown subcommand '{}'.", arg1));
                PrintHelpToConsole();
            } catch (const std::exception& e) {
                spdlog::error("[DebugConsoleCommand] Unhandled exception: {}", e.what());
                PrintConsoleLine(fmt::format("[FashionPolice] ERROR: {}", e.what()));
            } catch (...) {
                spdlog::error("[DebugConsoleCommand] Unknown unhandled exception.");
                PrintConsoleLine("[FashionPolice] ERROR: unknown exception.");
            }
            return true;
        }

    }  // namespace

    bool RegisterDebugConsoleCommand() {
        static bool s_registered = false;
        if (s_registered) {
            return true;
        }

        RE::SCRIPT_FUNCTION* cmd = nullptr;
        std::string_view claimedSlot{};
        for (const std::string_view candidate : kHostCandidates) {
            if (auto* found = RE::SCRIPT_FUNCTION::LocateConsoleCommand(candidate)) {
                cmd = found;
                claimedSlot = candidate;
                break;
            }
        }

        if (!cmd) {
            spdlog::error("[DebugConsoleCommand] Could not locate an available host SCRIPT_FUNCTION slot.");
            return false;
        }

        // Ensure standard default parameter compiler (matches vanilla string-taking console commands)
        if (auto* refCmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand("SaveGame")) {
            cmd->compileFunction = refCmd->compileFunction;
        } else if (auto* tgmCmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand("ToggleGodMode")) {
            cmd->compileFunction = tgmCmd->compileFunction;
        }

        static RE::SCRIPT_PARAMETER s_params[] = {
            {"Subcommand (debug|status|help)", RE::SCRIPT_PARAM_TYPE::kChar, true},
            {"Note (optional)", RE::SCRIPT_PARAM_TYPE::kChar, true},
        };

        cmd->functionName = "fashionpolice";
        cmd->shortName = "fpdebug";
        cmd->helpString =
            "Fashion Police debug tool. Usage: fashionpolice debug [note] | fpdebug [note] | fashionpolice status";
        cmd->referenceFunction = false;
        cmd->SetParameters(s_params);
        cmd->executeFunction = &ExecuteDebugConsoleCommand;
        cmd->conditionFunction = nullptr;
        cmd->editorFilter = false;
        cmd->invalidatesCellList = false;

        s_registered = true;
        spdlog::info(
            "[DebugConsoleCommand] Registered console command 'fashionpolice' ('fpdebug') on slot '{}'.",
            claimedSlot);
        return true;
    }

}  // namespace FashionPolice
