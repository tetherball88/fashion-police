#include "PCH.h"

#include "plugin/FormSyncService.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <exception>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include "FashionPoliceAPI.h"
#include "plugin/CoverageRuntimeService.h"

namespace FashionPolice {

    namespace {

        constexpr std::string_view kPluginName = "TT_FashionPolice.esp";
        constexpr std::uint32_t kFirstGarmentLocalFormID = 0x810u;
        constexpr std::uint32_t kFirstMaterialLocalFormID = 0x820u;
        constexpr std::uint32_t kFirstFitLocalFormID = 0x824u;
        constexpr std::uint32_t kHeelsLocalFormID = 0x828u;
        constexpr std::uint32_t kFurFeatherLocalFormID = 0x829u;

        constexpr std::size_t kGarmentKeywordCount = static_cast<std::size_t>(ItemCategory::Count) - 1u;
        constexpr std::size_t kMaterialKeywordCount = static_cast<std::size_t>(MaterialKind::Count) - 1u;
        constexpr std::size_t kFitKeywordCount = static_cast<std::size_t>(ClothingFit::None);
        constexpr std::size_t kExtraKeywordCount = 2u;
        constexpr std::size_t kArmorKeywordCount =
            kGarmentKeywordCount + kMaterialKeywordCount + kFitKeywordCount + kExtraKeywordCount;

        enum class ArmorKeywordKind : std::uint8_t {
            Garment = 0,
            Material = 1,
            Fit = 2,
            Heels = 3,
            FurFeather = 4
        };

        struct ArmorKeywordEntry {
            RE::BGSKeyword* ptr = nullptr;
            ArmorKeywordKind kind = ArmorKeywordKind::Garment;
            std::uint8_t subIndex = 0;
        };

        std::array<RE::TESFaction*, Core::kActorFactionCount> g_factions{};
        std::array<ArmorKeywordEntry, kArmorKeywordCount> g_armorKeywords{};
        std::size_t g_resolvedFactionCount = 0;
        std::size_t g_resolvedArmorKeywordCount = 0;
        std::atomic<bool> g_formsReady{false};
        std::atomic<DWORD> g_mainThreadId{0};

        bool IsEntryActiveForArmor(const ArmorKeywordEntry& e, const Core::ArmorKeywordSet& kwSet) noexcept {
            switch (e.kind) {
                case ArmorKeywordKind::Garment:
                    return Core::IsGarmentKeywordActive(kwSet, static_cast<ItemCategory>(e.subIndex));
                case ArmorKeywordKind::Material:
                    return Core::IsMaterialKeywordActive(kwSet, static_cast<MaterialKind>(e.subIndex));
                case ArmorKeywordKind::Fit:
                    return Core::IsFitKeywordActive(kwSet, static_cast<ClothingFit>(e.subIndex));
                case ArmorKeywordKind::Heels:
                    return Core::IsHeelsKeywordActive(kwSet);
                case ArmorKeywordKind::FurFeather:
                    return Core::IsFurFeatherKeywordActive(kwSet);
                default:
                    return false;
            }
        }

        void ApplyActorFactionsOnMainThread(std::uint32_t actorFormID, const Core::ActorFactionState& desired) noexcept {
            try {
                if (actorFormID == 0u ||
                    !g_formsReady.load(std::memory_order_acquire) ||
                    g_resolvedFactionCount == 0u ||
                    !CoverageRuntimeService::GetInstance().IsActorFactionsEnabled()) {
                    return;
                }

                auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
                if (!actor || actor->IsDeleted()) {
                    return;
                }

                const bool isPlayer = actor->IsPlayerRef();
                std::size_t updatedCount = 0u;
                std::string changes;

                for (std::size_t i = 0; i < Core::kActorFactionCount; ++i) {
                    RE::TESFaction* faction = g_factions[i];
                    if (!faction) {
                        continue;
                    }
                    const std::int8_t wantRank = desired.ranks[i];
                    const std::int32_t curRank = actor->GetFactionRank(faction, isPlayer);

                    if (wantRank >= 0) {
                        if (curRank != static_cast<std::int32_t>(wantRank)) {
                            actor->AddToFaction(faction, wantRank);
                            ++updatedCount;
                            if (spdlog::should_log(spdlog::level::debug)) {
                                if (!changes.empty()) {
                                    changes += ", ";
                                }
                                fmt::format_to(
                                    std::back_inserter(changes),
                                    "{}={}",
                                    Core::FactionIdToEditorID(static_cast<Core::ActorFactionId>(i)),
                                    static_cast<int>(wantRank));
                            }
                        }
                    } else if (curRank >= 0) {
                        actor->RemoveFromFaction(faction);
                        ++updatedCount;
                        if (spdlog::should_log(spdlog::level::debug)) {
                            if (!changes.empty()) {
                                changes += ", ";
                            }
                            fmt::format_to(
                                std::back_inserter(changes),
                                "-{}",
                                Core::FactionIdToEditorID(static_cast<Core::ActorFactionId>(i)));
                        }
                    }
                }

                if (updatedCount > 0u && spdlog::should_log(spdlog::level::debug)) {
                    const char* actorName = actor->GetName();
                    spdlog::debug(
                        "[FormSync] Synced factions on '{}' ({:08X}): {}",
                        (actorName && actorName[0] != '\0') ? actorName : "<unnamed>",
                        actorFormID,
                        changes);
                }
            } catch (const std::exception& e) {
                spdlog::error("[FormSync] Exception syncing actor factions ({:08X}): {}", actorFormID, e.what());
            } catch (...) {
                spdlog::error("[FormSync] Unknown exception syncing actor factions ({:08X}).", actorFormID);
            }
        }

        std::pair<std::size_t, std::size_t> ApplyKeywordSetToArmor(
            RE::TESObjectARMO* armor,
            const Core::ArmorKeywordSet& desired) {
            if (!armor || !g_formsReady.load(std::memory_order_acquire)) {
                return {0u, 0u};
            }

            const std::span<RE::BGSKeyword* const> existing = armor->GetKeywords();
            std::vector<RE::BGSKeyword*> toAdd;
            std::vector<RE::BGSKeyword*> toRemove;

            for (std::size_t i = 0; i < g_resolvedArmorKeywordCount; ++i) {
                const ArmorKeywordEntry& entry = g_armorKeywords[i];
                RE::BGSKeyword* kw = entry.ptr;
                if (!kw) {
                    continue;
                }
                const bool want = IsEntryActiveForArmor(entry, desired);
                const bool has = std::find(existing.begin(), existing.end(), kw) != existing.end();
                if (want && !has) {
                    toAdd.push_back(kw);
                } else if (!want && has) {
                    toRemove.push_back(kw);
                }
            }

            if (!toRemove.empty()) {
                armor->RemoveKeywords(toRemove);
            }
            if (!toAdd.empty()) {
                armor->AddKeywords(toAdd);
            }
            return {toAdd.size(), toRemove.size()};
        }

        void ApplyArmorKeywordsOnMainThread(const std::vector<Core::ArmorKeywordSyncItem>& armorUpdates) noexcept {
            try {
                if (!g_formsReady.load(std::memory_order_acquire) ||
                    g_resolvedArmorKeywordCount == 0u ||
                    !CoverageRuntimeService::GetInstance().IsArmorKeywordsEnabled()) {
                    return;
                }

                for (const auto& item : armorUpdates) {
                    if (item.armorFormID == 0u) {
                        continue;
                    }
                    auto* armor = RE::TESForm::LookupByID<RE::TESObjectARMO>(item.armorFormID);
                    if (!armor || armor->IsDeleted()) {
                        continue;
                    }
                    const auto [added, removed] = ApplyKeywordSetToArmor(armor, item.keywords);
                    if (added > 0u || removed > 0u) {
                        const char* armorName = armor->GetName();
                        spdlog::info(
                            "[FormSync] Synced armor '{}' ({:08X}): +{} / -{} FP keyword(s)",
                            (armorName && armorName[0] != '\0') ? armorName : "<unnamed>",
                            item.armorFormID,
                            added,
                            removed);
                    }
                }
            } catch (const std::exception& e) {
                spdlog::error("[FormSync] Exception syncing armor keywords: {}", e.what());
            } catch (...) {
                spdlog::error("[FormSync] Unknown exception syncing armor keywords.");
            }
        }

    }  // namespace

    void ResolvePluginForms() {
        g_mainThreadId.store(::GetCurrentThreadId(), std::memory_order_release);
        g_formsReady.store(false, std::memory_order_release);
        g_factions.fill(nullptr);
        g_armorKeywords.fill(ArmorKeywordEntry{});
        g_resolvedFactionCount = 0;
        g_resolvedArmorKeywordCount = 0;

        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            spdlog::warn("[FormSync] TESDataHandler unavailable; faction & armor keyword sync inactive.");
            return;
        }

        auto resolveFaction = [&](std::size_t idx, std::uint32_t localFormID, std::string_view expectedEdid) {
            RE::TESFaction* faction = dataHandler->LookupForm<RE::TESFaction>(
                static_cast<RE::FormID>(localFormID),
                kPluginName);
            if (faction && !expectedEdid.empty()) {
                const char* actualEdid = faction->GetFormEditorID();
                if (!actualEdid || expectedEdid != actualEdid) {
                    faction = nullptr;
                }
            }
            if (!faction && !expectedEdid.empty()) {
                for (RE::TESFaction* candidate : dataHandler->GetFormArray<RE::TESFaction>()) {
                    if (!candidate) {
                        continue;
                    }
                    const char* edid = candidate->GetFormEditorID();
                    if (edid && expectedEdid == edid) {
                        faction = candidate;
                        break;
                    }
                }
            }
            if (faction) {
                g_factions[idx] = faction;
                ++g_resolvedFactionCount;
            } else {
                spdlog::warn("[FormSync] Missing faction record '{}'.", expectedEdid);
            }
        };

        for (std::size_t i = 0; i < Core::kActorFactionCount; ++i) {
            const auto id = static_cast<Core::ActorFactionId>(i);
            resolveFaction(i, Core::FactionIdToLocalFormID(id), Core::FactionIdToEditorID(id));
        }

        auto resolveArmorKeyword = [&](std::uint32_t localFormID,
                                       std::string_view expectedEdid,
                                       ArmorKeywordKind kind,
                                       std::uint8_t subIndex) {
            RE::BGSKeyword* kw = dataHandler->LookupForm<RE::BGSKeyword>(
                static_cast<RE::FormID>(localFormID),
                kPluginName);
            if (kw && !expectedEdid.empty()) {
                const char* actualEdid = kw->GetFormEditorID();
                if (!actualEdid || expectedEdid != actualEdid) {
                    kw = nullptr;
                }
            }
            if (!kw && !expectedEdid.empty()) {
                for (RE::BGSKeyword* candidate : dataHandler->GetFormArray<RE::BGSKeyword>()) {
                    if (!candidate) {
                        continue;
                    }
                    const char* edid = candidate->GetFormEditorID();
                    if (edid && expectedEdid == edid) {
                        kw = candidate;
                        break;
                    }
                }
            }
            if (kw && g_resolvedArmorKeywordCount < kArmorKeywordCount) {
                g_armorKeywords[g_resolvedArmorKeywordCount++] = ArmorKeywordEntry{
                    .ptr = kw,
                    .kind = kind,
                    .subIndex = subIndex,
                };
            } else if (!kw) {
                spdlog::warn("[FormSync] Missing armor keyword record '{}'.", expectedEdid);
            }
        };

        for (std::size_t c = 1; c < static_cast<std::size_t>(ItemCategory::Count); ++c) {
            resolveArmorKeyword(
                kFirstGarmentLocalFormID + static_cast<std::uint32_t>(c - 1u),
                Core::ItemCategoryToKeywordEditorID(static_cast<ItemCategory>(c)),
                ArmorKeywordKind::Garment,
                static_cast<std::uint8_t>(c));
        }
        for (std::size_t m = 1; m < static_cast<std::size_t>(MaterialKind::Count); ++m) {
            resolveArmorKeyword(
                kFirstMaterialLocalFormID + static_cast<std::uint32_t>(m - 1u),
                Core::MaterialKindToKeywordEditorID(static_cast<MaterialKind>(m)),
                ArmorKeywordKind::Material,
                static_cast<std::uint8_t>(m));
        }
        for (std::size_t f = 0; f < static_cast<std::size_t>(ClothingFit::None); ++f) {
            resolveArmorKeyword(
                kFirstFitLocalFormID + static_cast<std::uint32_t>(f),
                Core::ClothingFitToKeywordEditorID(static_cast<ClothingFit>(f)),
                ArmorKeywordKind::Fit,
                static_cast<std::uint8_t>(f));
        }
        resolveArmorKeyword(kHeelsLocalFormID, "FP_Part_Heels", ArmorKeywordKind::Heels, 0u);
        resolveArmorKeyword(kFurFeatherLocalFormID, "FP_Trim_FurFeather", ArmorKeywordKind::FurFeather, 0u);

        if (g_resolvedFactionCount > 0u || g_resolvedArmorKeywordCount > 0u) {
            g_formsReady.store(true, std::memory_order_release);
        }

        spdlog::info(
            "[FormSync] Resolved {}/{} actor faction(s) and {}/{} armor keyword(s) from '{}'.",
            g_resolvedFactionCount,
            Core::kActorFactionCount,
            g_resolvedArmorKeywordCount,
            kArmorKeywordCount,
            kPluginName);
    }

    void SyncActorFactions(
        std::uint32_t actorFormID,
        Core::EvalTicket ticket,
        const Core::ActorFactionState& desired) noexcept {
        try {
            auto& service = CoverageRuntimeService::GetInstance();
            if (actorFormID == 0u ||
                !g_formsReady.load(std::memory_order_acquire) ||
                g_resolvedFactionCount == 0u ||
                !service.IsActorFactionsEnabled()) {
                return;
            }

            const DWORD mainTid = g_mainThreadId.load(std::memory_order_acquire);
            if (mainTid != 0u && ::GetCurrentThreadId() == mainTid) {
                if (const auto current = service.TryGetActorFactionStateForTicket(actorFormID, ticket);
                    current.has_value()) {
                    ApplyActorFactionsOnMainThread(actorFormID, *current);
                } else if (ticket.sessionEpoch == 0u) {
                    ApplyActorFactionsOnMainThread(actorFormID, desired);
                }
                return;
            }

            if (const auto* taskInterface = SKSE::GetTaskInterface()) {
                taskInterface->AddTask([actorFormID, ticket]() {
                    auto& runtime = CoverageRuntimeService::GetInstance();
                    if (!runtime.IsActorFactionsEnabled()) {
                        return;
                    }
                    if (const auto latest = runtime.TryGetActorFactionStateForTicket(actorFormID, ticket);
                        latest.has_value()) {
                        ApplyActorFactionsOnMainThread(actorFormID, *latest);
                    }
                });
            }
        } catch (const std::exception& e) {
            spdlog::error("[FormSync] Failed to schedule actor faction sync ({:08X}): {}", actorFormID, e.what());
        } catch (...) {
            spdlog::error("[FormSync] Unknown error scheduling actor faction sync ({:08X}).", actorFormID);
        }
    }

    void SyncArmorKeywordsToForms(std::vector<Core::ArmorKeywordSyncItem> armorUpdates) noexcept {
        try {
            if (armorUpdates.empty() ||
                !g_formsReady.load(std::memory_order_acquire) ||
                g_resolvedArmorKeywordCount == 0u ||
                !CoverageRuntimeService::GetInstance().IsArmorKeywordsEnabled()) {
                return;
            }

            const DWORD mainTid = g_mainThreadId.load(std::memory_order_acquire);
            if (mainTid != 0u && ::GetCurrentThreadId() == mainTid) {
                ApplyArmorKeywordsOnMainThread(armorUpdates);
                return;
            }

            if (const auto* taskInterface = SKSE::GetTaskInterface()) {
                taskInterface->AddTask([updates = std::move(armorUpdates)]() {
                    ApplyArmorKeywordsOnMainThread(updates);
                });
            }
        } catch (const std::exception& e) {
            spdlog::error("[FormSync] Failed to schedule armor keyword sync: {}", e.what());
        } catch (...) {
            spdlog::error("[FormSync] Unknown error scheduling armor keyword sync.");
        }
    }

}  // namespace FashionPolice
