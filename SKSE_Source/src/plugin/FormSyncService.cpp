#include "PCH.h"

#include "plugin/FormSyncService.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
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
        constexpr std::uint32_t kSkirtLocalFormID = 0x82Au;
        constexpr RE::FormID kVanillaWICommentNakedQuestFormID = 0x000A8655u;

        constexpr std::size_t kGarmentKeywordCount = static_cast<std::size_t>(ItemCategory::Count) - 1u;
        constexpr std::size_t kMaterialKeywordCount = static_cast<std::size_t>(MaterialKind::Count) - 1u;
        constexpr std::size_t kFitKeywordCount = static_cast<std::size_t>(ClothingFit::None);
        constexpr std::size_t kExtraKeywordCount = 3u;
        constexpr std::size_t kArmorKeywordCount =
            kGarmentKeywordCount + kMaterialKeywordCount + kFitKeywordCount + kExtraKeywordCount;

        enum class ArmorKeywordKind : std::uint8_t {
            Garment = 0,
            Material = 1,
            Fit = 2,
            Heels = 3,
            FurFeather = 4,
            Skirt = 5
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
        std::atomic<bool> g_vanillaNakedCommentsPatched{false};
        std::size_t g_vanillaNakedCommentsRemovedCount = 0;
        std::size_t g_vanillaNakedCommentsInsertedCount = 0;
        // Monotonic record of synced keyword masks per TESObjectARMO FormID.
        // Guarded by g_syncedArmorKeywordsMutex because SKSE TaskInterface::AddTask callbacks can
        // execute on Skyrim BSJobs threads while direct callers (e.g. WarmthHook/console) run on the main thread.
        // Prevents multi-actor male/female or occlusion differences from repeatedly calling
        // RemoveKeywords/AddKeywords (avoiding BGSKeywordForm::keywords free() UAF windows & log spam).
        std::mutex g_syncedArmorKeywordsMutex;
        std::unordered_map<std::uint32_t, Core::ArmorKeywordSet> g_syncedArmorKeywords;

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
                case ArmorKeywordKind::Skirt:
                    return Core::IsSkirtKeywordActive(kwSet);
                default:
                    return false;
            }
        }

        std::size_t ApplyMonotonicKeywordSetToArmor(
            RE::TESObjectARMO* armor,
            std::uint32_t armorFormID,
            const Core::ArmorKeywordSet& desired) {
            if (!armor || !g_formsReady.load(std::memory_order_acquire)) {
                return 0u;
            }

            std::scoped_lock lock(g_syncedArmorKeywordsMutex);
            const std::span<RE::BGSKeyword* const> existing = armor->GetKeywords();

            // Check whether this global TESObjectARMO already carries an FP_Fit_* keyword (either from a
            // previous evaluation in this session or pre-tagged in an ESP). Lock fitMask once established
            // so shared armors never accumulate conflicting fit tiers or ping-pong RemoveKeywords.
            std::uint16_t existingFitMask = 0u;
            if (const auto it = g_syncedArmorKeywords.find(armorFormID); it != g_syncedArmorKeywords.end()) {
                existingFitMask = it->second.fitMask;
            }
            if (existingFitMask == 0u) {
                for (std::size_t i = 0; i < g_resolvedArmorKeywordCount; ++i) {
                    const ArmorKeywordEntry& entry = g_armorKeywords[i];
                    if (entry.ptr && entry.kind == ArmorKeywordKind::Fit &&
                        std::find(existing.begin(), existing.end(), entry.ptr) != existing.end()) {
                        existingFitMask |= static_cast<std::uint16_t>(1u << entry.subIndex);
                    }
                }
            }

            Core::ArmorKeywordSet& cumulative = g_syncedArmorKeywords[armorFormID];
            const Core::ArmorKeywordSet target{
                .garmentMask = cumulative.garmentMask | desired.garmentMask,
                .materialMask = static_cast<std::uint16_t>(cumulative.materialMask | desired.materialMask),
                .fitMask = (existingFitMask != 0u) ? existingFitMask : desired.fitMask,
                .extraMask = static_cast<std::uint16_t>(cumulative.extraMask | desired.extraMask),
            };
            if (target == cumulative && cumulative != Core::ArmorKeywordSet{}) {
                return 0u;
            }
            cumulative = target;

            std::vector<RE::BGSKeyword*> toAdd;
            for (std::size_t i = 0; i < g_resolvedArmorKeywordCount; ++i) {
                const ArmorKeywordEntry& entry = g_armorKeywords[i];
                RE::BGSKeyword* kw = entry.ptr;
                if (!kw || !IsEntryActiveForArmor(entry, target)) {
                    continue;
                }
                if (std::find(existing.begin(), existing.end(), kw) == existing.end()) {
                    toAdd.push_back(kw);
                }
            }

            if (!toAdd.empty()) {
                armor->AddKeywords(toAdd);
            }
            return toAdd.size();
        }

        [[nodiscard]] bool IsRemovableTargetNudityCondition(const RE::TESConditionItem* item) noexcept {
            if (!item || item->data.object != RE::CONDITIONITEMOBJECT::kTarget) {
                return false;
            }
            using FunctionID = RE::FUNCTION_DATA::FunctionID;
            switch (*item->data.functionData.function) {
                case FunctionID::kGetClothingValue:
                case FunctionID::kWornHasKeyword:
                case FunctionID::kGetEquipped:
                case FunctionID::kGetInFaction:
                case FunctionID::kGetFactionRank:
                case FunctionID::kHasKeyword:
                    return true;
                default:
                    return false;
            }
        }

        [[nodiscard]] std::unique_ptr<RE::TESConditionItem> MakeTargetFactionRankCondition(
            RE::TESFaction* faction,
            RE::CONDITION_ITEM_DATA::OpCode opCode,
            float value) {
            auto node = std::make_unique<RE::TESConditionItem>();
            node->next = nullptr;
            node->data.object = RE::CONDITIONITEMOBJECT::kTarget;
            node->data.functionData.function = RE::FUNCTION_DATA::FunctionID::kGetFactionRank;
            node->data.functionData.params[0] = faction;
            node->data.functionData.params[1] = nullptr;
            node->data.comparisonValue.f = value;
            node->data.flags.isOR = false;
            node->data.flags.usesAliases = false;
            node->data.flags.global = false;
            node->data.flags.usePackData = false;
            node->data.flags.swapTarget = false;
            node->data.flags.opCode = opCode;
            return node;
        }

    }  // namespace

    void InitMainThreadId() noexcept {
        g_mainThreadId.store(::GetCurrentThreadId(), std::memory_order_release);
    }

    bool IsOnMainThread() noexcept {
        const DWORD mainTid = g_mainThreadId.load(std::memory_order_acquire);
        return mainTid != 0u && ::GetCurrentThreadId() == mainTid;
    }

    void ApplyActorFactionsDirectOnMainThread(
        std::uint32_t actorFormID,
        const Core::ActorFactionState& desired) noexcept {
        try {
            auto& service = CoverageRuntimeService::GetInstance();
            if (actorFormID == 0u ||
                service.IsShuttingDown() ||
                !g_formsReady.load(std::memory_order_acquire) ||
                g_resolvedFactionCount == 0u ||
                !service.IsActorFactionsEnabled()) {
                return;
            }

            auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
            if (!actor || actor->IsDeleted()) {
                return;
            }

            const bool allAbsent = std::all_of(
                desired.ranks.begin(),
                desired.ranks.end(),
                [](std::int8_t r) noexcept { return r < 0; });
            if (allAbsent && !actor->extraList.HasType(RE::ExtraDataType::kFactionChanges)) {
                return;
            }

            const bool isPlayer = actor->IsPlayerRef();
            const bool isDeadNpc = !isPlayer && actor->IsDead(false);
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
                    // Avoid writing new ExtraFactionChanges onto dead NPC corpses in save games.
                    if (isDeadNpc && curRank < 0) {
                        continue;
                    }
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

    void ClearActorFactions(std::uint32_t actorFormID) noexcept {
        try {
            auto& service = CoverageRuntimeService::GetInstance();
            if (actorFormID == 0u ||
                service.IsShuttingDown() ||
                !g_formsReady.load(std::memory_order_acquire) ||
                g_resolvedFactionCount == 0u ||
                !service.IsActorFactionsEnabled()) {
                return;
            }
            if (IsOnMainThread()) {
                ApplyActorFactionsDirectOnMainThread(actorFormID, Core::ActorFactionState{});
                return;
            }
            const std::uint64_t epoch = service.GetLoadEpoch();
            if (const auto* taskInterface = SKSE::GetTaskInterface()) {
                taskInterface->AddTask([actorFormID, epoch]() {
                    auto& runtime = CoverageRuntimeService::GetInstance();
                    if (runtime.IsShuttingDown() || runtime.GetLoadEpoch() != epoch) {
                        return;
                    }
                    ApplyActorFactionsDirectOnMainThread(actorFormID, Core::ActorFactionState{});
                });
            }
        } catch (...) {
        }
    }

    void ApplyArmorKeywordsDirectOnMainThread(
        const std::vector<Core::ArmorKeywordSyncItem>& armorUpdates) noexcept {
        try {
            auto& service = CoverageRuntimeService::GetInstance();
            if (service.IsShuttingDown() ||
                !g_formsReady.load(std::memory_order_acquire) ||
                g_resolvedArmorKeywordCount == 0u ||
                !service.IsArmorKeywordsEnabled()) {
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
                const std::size_t added = ApplyMonotonicKeywordSetToArmor(armor, item.armorFormID, item.keywords);
                if (added > 0u) {
                    const char* armorName = armor->GetName();
                    spdlog::info(
                        "[FormSync] Synced armor '{}' ({:08X}): +{} FP keyword(s)",
                        (armorName && armorName[0] != '\0') ? armorName : "<unnamed>",
                        item.armorFormID,
                        added);
                }
            }
        } catch (const std::exception& e) {
            spdlog::error("[FormSync] Exception syncing armor keywords: {}", e.what());
        } catch (...) {
            spdlog::error("[FormSync] Unknown exception syncing armor keywords.");
        }
    }

    void ResolvePluginForms() {
        // Note: ResolvePluginForms() is invoked from kDataLoaded (which runs on Skyrim's background
        // data-loader thread, not the primary main thread), so never overwrite g_mainThreadId here.
        g_formsReady.store(false, std::memory_order_release);
        g_factions.fill(nullptr);
        g_armorKeywords.fill(ArmorKeywordEntry{});
        g_resolvedFactionCount = 0;
        g_resolvedArmorKeywordCount = 0;
        {
            std::scoped_lock lock(g_syncedArmorKeywordsMutex);
            g_syncedArmorKeywords.clear();
        }

        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            spdlog::warn("[FormSync] TESDataHandler unavailable; faction & armor keyword sync inactive.");
            return;
        }

        auto resolveFaction = [&](std::size_t idx, std::uint32_t localFormID, std::string_view expectedEdid) {
            RE::TESFaction* faction = dataHandler->LookupForm<RE::TESFaction>(
                static_cast<RE::FormID>(localFormID),
                kPluginName);
            // TESFaction does not store EDID in memory in vanilla Skyrim SE/AE/VR unless po3_Tweaks
            // ("Load EditorIDs") is installed, so GetFormEditorID() returns "". Only enforce the
            // EditorID mismatch guard when a non-empty runtime EditorID is actually present.
            if (faction && !expectedEdid.empty()) {
                const char* actualEdid = faction->GetFormEditorID();
                if (actualEdid && actualEdid[0] != '\0' && expectedEdid != actualEdid) {
                    faction = nullptr;
                }
            }
            if (!faction && !expectedEdid.empty()) {
                for (RE::TESFaction* candidate : dataHandler->GetFormArray<RE::TESFaction>()) {
                    if (!candidate) {
                        continue;
                    }
                    const char* edid = candidate->GetFormEditorID();
                    if (edid && edid[0] != '\0' && expectedEdid == edid) {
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
        resolveArmorKeyword(kSkirtLocalFormID, "FP_Cut_Skirt", ArmorKeywordKind::Skirt, 0u);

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

    void PatchVanillaNakedComments() noexcept {
        try {
            const auto& runtime = CoverageRuntimeService::GetInstance();
            const Core::PluginConfig cfg = runtime.GetConfigSnapshot();
            if (cfg.vanillaNakedComments == Core::VanillaNakedCommentsMode::Off) {
                spdlog::info("[FormSync] VanillaNakedComments=off; leaving WICommentNaked (000A8655) untouched.");
                return;
            }
            if (!cfg.enableActorFactions) {
                spdlog::warn(
                    "[FormSync] VanillaNakedComments={} requires EnableActorFactions=true; skipping WICommentNaked patch.",
                    Core::VanillaNakedCommentsModeToString(cfg.vanillaNakedComments));
                return;
            }
            RE::TESFaction* modestyFaction =
                g_factions[static_cast<std::size_t>(Core::ActorFactionId::Modesty)];
            if (!modestyFaction) {
                spdlog::warn(
                    "[FormSync] FP_ModestyFaction unavailable (is '{}' loaded?); skipping WICommentNaked patch.",
                    kPluginName);
                return;
            }
            if (g_vanillaNakedCommentsPatched.load(std::memory_order_acquire)) {
                return;
            }

            auto* quest = RE::TESForm::LookupByID<RE::TESQuest>(kVanillaWICommentNakedQuestFormID);
            if (!quest) {
                spdlog::warn(
                    "[FormSync] Vanilla quest WICommentNaked ({:08X}) not found; skipping patch.",
                    kVanillaWICommentNakedQuestFormID);
                return;
            }

            // Pre-allocate the replacement FP_ModestyFaction condition node(s) before mutating the list.
            // Using OpCode::kGreaterThanOrEqualTo 0 guards against GetFactionRank returning -1 when an
            // actor is not in FP_ModestyFaction (excluded, beast form, or not yet evaluated).
            using OpCode = RE::CONDITION_ITEM_DATA::OpCode;
            std::vector<std::unique_ptr<RE::TESConditionItem>> replacementNodes;
            switch (cfg.vanillaNakedComments) {
                case Core::VanillaNakedCommentsMode::Naked:
                    replacementNodes.push_back(
                        MakeTargetFactionRankCondition(modestyFaction, OpCode::kEqualTo, 0.0f));
                    break;
                case Core::VanillaNakedCommentsMode::Explicit:
                    replacementNodes.push_back(
                        MakeTargetFactionRankCondition(modestyFaction, OpCode::kGreaterThanOrEqualTo, 0.0f));
                    replacementNodes.push_back(
                        MakeTargetFactionRankCondition(modestyFaction, OpCode::kLessThanOrEqualTo, 1.0f));
                    break;
                case Core::VanillaNakedCommentsMode::Skimpy:
                    replacementNodes.push_back(
                        MakeTargetFactionRankCondition(modestyFaction, OpCode::kGreaterThanOrEqualTo, 0.0f));
                    replacementNodes.push_back(
                        MakeTargetFactionRankCondition(modestyFaction, OpCode::kLessThanOrEqualTo, 2.0f));
                    break;
                case Core::VanillaNakedCommentsMode::Off:
                default:
                    return;
            }

            // Walk quest->objConditions and surgically unlink Target clothing/nudity condition nodes
            // while preserving all Subject/voice/cooldown/USSEP conditions intact.
            std::size_t removedCount = 0u;
            RE::TESConditionItem** spliceSlot = nullptr;
            RE::TESConditionItem* lastKept = nullptr;
            RE::TESConditionItem** link = &quest->objConditions.head;
            while (RE::TESConditionItem* cur = *link) {
                if (IsRemovableTargetNudityCondition(cur)) {
                    if (!spliceSlot) {
                        spliceSlot = link;
                    }
                    // If a kept node directly before this removed node had isOR=true, clear it so it
                    // never accidentally ORs into the next unrelated condition after removal.
                    if (lastKept && lastKept->next == cur && lastKept->data.flags.isOR) {
                        lastKept->data.flags.isOR = false;
                    }
                    *link = cur->next;
                    cur->next = nullptr;
                    // Destroy via RAII wrapper (uses TESConditionItem's Skyrim heap operator delete).
                    std::unique_ptr<RE::TESConditionItem> toDelete(cur);
                    ++removedCount;
                } else {
                    lastKept = cur;
                    link = &cur->next;
                }
            }

            if (!spliceSlot) {
                spliceSlot = &quest->objConditions.head;
            }

            // Chain replacement nodes and splice into quest->objConditions at spliceSlot.
            const std::size_t insertedCount = replacementNodes.size();
            RE::TESConditionItem* tailNext = *spliceSlot;
            for (std::size_t i = insertedCount; i-- > 0u;) {
                RE::TESConditionItem* raw = replacementNodes[i].release();
                raw->next = tailNext;
                tailNext = raw;
            }
            *spliceSlot = tailNext;

            g_vanillaNakedCommentsRemovedCount = removedCount;
            g_vanillaNakedCommentsInsertedCount = insertedCount;
            g_vanillaNakedCommentsPatched.store(true, std::memory_order_release);

            spdlog::info(
                "[FormSync] Patched WICommentNaked ({:08X}) -> FP_ModestyFaction (mode={}, removed {} old Target condition(s), inserted {} FP condition(s)).",
                kVanillaWICommentNakedQuestFormID,
                Core::VanillaNakedCommentsModeToString(cfg.vanillaNakedComments),
                removedCount,
                insertedCount);
        } catch (const std::exception& e) {
            spdlog::error("[FormSync] Exception patching WICommentNaked: {}", e.what());
        } catch (...) {
            spdlog::error("[FormSync] Unknown exception patching WICommentNaked.");
        }
    }

    void SyncActorFactions(
        std::uint32_t actorFormID,
        Core::EvalTicket ticket,
        const Core::ActorFactionState& desired) noexcept {
        try {
            auto& service = CoverageRuntimeService::GetInstance();
            if (actorFormID == 0u ||
                service.IsShuttingDown() ||
                !g_formsReady.load(std::memory_order_acquire) ||
                g_resolvedFactionCount == 0u ||
                !service.IsActorFactionsEnabled()) {
                return;
            }

            if (IsOnMainThread()) {
                if (const auto current = service.TryGetActorFactionStateForTicket(actorFormID, ticket);
                    current.has_value()) {
                    ApplyActorFactionsDirectOnMainThread(actorFormID, *current);
                } else if (ticket.sessionEpoch == 0u) {
                    ApplyActorFactionsDirectOnMainThread(actorFormID, desired);
                }
                return;
            }

            const std::uint64_t epoch = service.GetLoadEpoch();
            if (const auto* taskInterface = SKSE::GetTaskInterface()) {
                taskInterface->AddTask([actorFormID, ticket, epoch]() {
                    auto& runtime = CoverageRuntimeService::GetInstance();
                    if (runtime.IsShuttingDown() ||
                        runtime.GetLoadEpoch() != epoch ||
                        !runtime.IsActorFactionsEnabled()) {
                        return;
                    }
                    if (const auto latest = runtime.TryGetActorFactionStateForTicket(actorFormID, ticket);
                        latest.has_value()) {
                        ApplyActorFactionsDirectOnMainThread(actorFormID, *latest);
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
            auto& service = CoverageRuntimeService::GetInstance();
            if (armorUpdates.empty() ||
                service.IsShuttingDown() ||
                !g_formsReady.load(std::memory_order_acquire) ||
                g_resolvedArmorKeywordCount == 0u ||
                !service.IsArmorKeywordsEnabled()) {
                return;
            }

            if (IsOnMainThread()) {
                ApplyArmorKeywordsDirectOnMainThread(armorUpdates);
                return;
            }

            const std::uint64_t epoch = service.GetLoadEpoch();
            if (const auto* taskInterface = SKSE::GetTaskInterface()) {
                taskInterface->AddTask([updates = std::move(armorUpdates), epoch]() {
                    auto& runtime = CoverageRuntimeService::GetInstance();
                    if (runtime.IsShuttingDown() || runtime.GetLoadEpoch() != epoch) {
                        return;
                    }
                    ApplyArmorKeywordsDirectOnMainThread(updates);
                });
            }
        } catch (const std::exception& e) {
            spdlog::error("[FormSync] Failed to schedule armor keyword sync: {}", e.what());
        } catch (...) {
            spdlog::error("[FormSync] Unknown error scheduling armor keyword sync.");
        }
    }

    FormSyncDiagnosticsSnapshot GetFormSyncDiagnostics() noexcept {
        std::size_t syncedCount = 0u;
        {
            std::scoped_lock lock(g_syncedArmorKeywordsMutex);
            syncedCount = g_syncedArmorKeywords.size();
        }
        return FormSyncDiagnosticsSnapshot{
            .formsReady = g_formsReady.load(std::memory_order_acquire),
            .resolvedFactionCount = g_resolvedFactionCount,
            .totalFactionCount = Core::kActorFactionCount,
            .resolvedArmorKeywordCount = g_resolvedArmorKeywordCount,
            .totalArmorKeywordCount = kArmorKeywordCount,
            .syncedArmorCount = syncedCount,
            .mainThreadId = static_cast<std::uint32_t>(g_mainThreadId.load(std::memory_order_acquire)),
            .vanillaNakedCommentsPatched = g_vanillaNakedCommentsPatched.load(std::memory_order_acquire),
            .vanillaNakedCommentsRemovedCount = g_vanillaNakedCommentsRemovedCount,
            .vanillaNakedCommentsInsertedCount = g_vanillaNakedCommentsInsertedCount,
        };
    }

    std::vector<std::pair<std::string_view, std::int32_t>> InspectActorActiveFactions(RE::Actor* actor) {
        std::vector<std::pair<std::string_view, std::int32_t>> active;
        if (!actor || !g_formsReady.load(std::memory_order_acquire)) {
            return active;
        }
        const bool isPlayer = actor->IsPlayerRef();
        for (std::size_t i = 0; i < Core::kActorFactionCount; ++i) {
            RE::TESFaction* faction = g_factions[i];
            if (!faction) {
                continue;
            }
            const std::int32_t rank = actor->GetFactionRank(faction, isPlayer);
            if (rank >= 0) {
                active.emplace_back(
                    Core::FactionIdToEditorID(static_cast<Core::ActorFactionId>(i)),
                    rank);
            }
        }
        return active;
    }

    std::vector<std::string_view> InspectArmorActiveKeywords(const RE::TESObjectARMO* armor) {
        std::vector<std::string_view> active;
        if (!armor || !g_formsReady.load(std::memory_order_acquire)) {
            return active;
        }
        const std::span<RE::BGSKeyword* const> existing = armor->GetKeywords();
        for (std::size_t i = 0; i < g_resolvedArmorKeywordCount; ++i) {
            const ArmorKeywordEntry& entry = g_armorKeywords[i];
            if (!entry.ptr) {
                continue;
            }
            if (std::find(existing.begin(), existing.end(), entry.ptr) == existing.end()) {
                continue;
            }
            std::string_view name;
            switch (entry.kind) {
                case ArmorKeywordKind::Garment:
                    name = Core::ItemCategoryToKeywordEditorID(static_cast<ItemCategory>(entry.subIndex));
                    break;
                case ArmorKeywordKind::Material:
                    name = Core::MaterialKindToKeywordEditorID(static_cast<MaterialKind>(entry.subIndex));
                    break;
                case ArmorKeywordKind::Fit:
                    name = Core::ClothingFitToKeywordEditorID(static_cast<ClothingFit>(entry.subIndex));
                    break;
                case ArmorKeywordKind::Heels:
                    name = "FP_Part_Heels";
                    break;
                case ArmorKeywordKind::FurFeather:
                    name = "FP_Trim_FurFeather";
                    break;
                case ArmorKeywordKind::Skirt:
                    name = "FP_Cut_Skirt";
                    break;
                default:
                    break;
            }
            if (!name.empty()) {
                active.push_back(name);
            }
        }
        return active;
    }

}  // namespace FashionPolice
