#include "PCH.h"

#include "plugin/ActorEquipmentExtractor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>

namespace FashionPolice {

    namespace {

        struct SelectedArmaModel {
            const char* rawModel = nullptr;
            RE::SEX modelSex = RE::SEX::kFemale;
        };

        SelectedArmaModel SelectArmaRawModel(const RE::TESObjectARMA* arma, RE::SEX primarySex) noexcept {
            if (!arma) {
                return {};
            }
            const auto fallbackSex = (primarySex == RE::SEX::kFemale) ? RE::SEX::kMale : RE::SEX::kFemale;
            const char* rawModel = arma->bipedModels[primarySex].GetModel();
            if (rawModel && rawModel[0] != '\0') {
                return SelectedArmaModel{.rawModel = rawModel, .modelSex = primarySex};
            }
            rawModel = arma->bipedModels[fallbackSex].GetModel();
            if (rawModel && rawModel[0] != '\0') {
                return SelectedArmaModel{.rawModel = rawModel, .modelSex = fallbackSex};
            }
            return {};
        }

        std::string_view SafeCStr(const char* s) noexcept {
            return s ? std::string_view{s} : std::string_view{};
        }

        std::optional<Core::SubmeshTextureOverride> BuildNonSkinTextureOverride(
            const RE::BGSTextureSet* texSet,
            std::int32_t index3D,
            std::string_view name3D) {
            if (!texSet) {
                return std::nullopt;
            }
            const bool isFacegen = texSet->flags.any(RE::BGSTextureSet::Flag::kFacegenTextures);
            using Tex = RE::BSTextureSet::Textures;
            return Core::NormalizeNonSkinTextureOverride(
                index3D,
                name3D,
                SafeCStr(texSet->textures[Tex::kDiffuse].textureName.c_str()),
                SafeCStr(texSet->textures[Tex::kNormal].textureName.c_str()),
                SafeCStr(texSet->textures[Tex::kGlowMap].textureName.c_str()),
                SafeCStr(texSet->textures[Tex::kEnvironment].textureName.c_str()),
                SafeCStr(texSet->textures[Tex::kEnvironmentMask].textureName.c_str()),
                isFacegen);
        }

        std::vector<Core::SubmeshTextureOverride> ResolveTextureOverrides(
            const RE::TESObjectARMA* arma,
            RE::SEX actorSex,
            RE::SEX effectiveModelSex,
            std::uint32_t slotMask,
            const RE::BipedAnim* biped) {
            std::vector<Core::SubmeshTextureOverride> overrides;
            if (!arma) {
                return overrides;
            }

            const auto& model = arma->bipedModels[effectiveModelSex];
            if (model.alternateTextures && model.numAlternateTextures > 0u) {
                overrides.reserve(model.numAlternateTextures + 1u);
                for (std::uint32_t i = 0u; i < model.numAlternateTextures; ++i) {
                    const auto& alt = model.alternateTextures[i];
                    if (auto ov = BuildNonSkinTextureOverride(
                            alt.textureSet,
                            static_cast<std::int32_t>(alt.index3D),
                            SafeCStr(alt.name3D.c_str()));
                        ov.has_value()) {
                        overrides.push_back(std::move(*ov));
                    }
                }
            }

            bool addedSkinWildcard = false;
            if (biped) {
                for (std::uint32_t slot = 0u; slot < RE::BIPED_OBJECTS::kEditorTotal; ++slot) {
                    if ((slotMask & (1u << slot)) == 0u) {
                        continue;
                    }
                    const auto& obj = biped->objects[slot];
                    if (obj.addon != arma) {
                        continue;
                    }
                    if (auto ov = BuildNonSkinTextureOverride(obj.skinTexture, -1, {}); ov.has_value()) {
                        overrides.push_back(std::move(*ov));
                        addedSkinWildcard = true;
                        break;
                    }
                }
            }
            if (!addedSkinWildcard) {
                const RE::BGSTextureSet* skinTex =
                    arma->skinTextures[actorSex] ? arma->skinTextures[actorSex]
                                                 : arma->skinTextures[effectiveModelSex];
                if (skinTex) {
                    if (auto ov = BuildNonSkinTextureOverride(skinTex, -1, {}); ov.has_value()) {
                        overrides.push_back(std::move(*ov));
                    }
                }
            }

            return Core::NormalizeSubmeshTextureOverrides(overrides);
        }

        bool IsArmaNodeVisibleIn3D(
            const RE::Actor* actor,
            const RE::BipedAnim* biped,
            const RE::TESObjectARMA* arma,
            std::uint32_t slotMask) noexcept {
            if (!actor || !actor->Is3DLoaded() || !biped) {
                return true;
            }

            bool foundInBiped = false;
            for (std::uint32_t slot = 0u; slot < RE::BIPED_OBJECTS::kEditorTotal; ++slot) {
                if ((slotMask & (1u << slot)) == 0u) {
                    continue;
                }
                const auto& obj = biped->objects[slot];
                if (obj.addon != arma) {
                    continue;
                }
                foundInBiped = true;
                if (obj.partClone && !obj.partClone->GetAppCulled()) {
                    return true;
                }
            }

            return !foundInBiped;
        }

        struct ArmaOriginInfo {
            std::string pluginName;
            std::uint32_t localFormID = 0;
            bool isESL = false;
        };

        ArmaOriginInfo ExtractArmaOrigin(
            const RE::TESObjectARMA* arma,
            const RE::TESObjectARMO* fallbackOwner) {
            const RE::TESFile* file = arma ? arma->GetFile(0) : nullptr;
            if (!file && fallbackOwner) {
                file = fallbackOwner->GetFile(0);
            }
            return ArmaOriginInfo{
                .pluginName = file ? std::string{file->GetFilename()} : std::string{},
                .localFormID = arma ? arma->GetLocalFormID() : 0u,
                .isESL = file ? file->IsLight() : false,
            };
        }

        constexpr RE::FormID kActorTypeNpcKeywordFormID = 0x00013794u;
        constexpr RE::FormID kManakinRaceFormID = 0x0010760Au;
        constexpr RE::FormID kArmorManakinFormID = 0x00107611u;
        constexpr RE::FormID kPlayerHouseMannequinFormID = 0x00089A85u;
        constexpr std::uint32_t kHearthfireMannequinLocalFormID = 0x0008B32u;
        constexpr std::uint32_t kChildClassSkyrimLocalID = 0x013279u;
        constexpr std::uint32_t kMaleChildVoiceSkyrimLocalID = 0x013AE8u;
        constexpr std::uint32_t kFemaleChildVoiceSkyrimLocalID = 0x013AE9u;
        constexpr std::uint32_t kAdoptableFactionHearthfireLocalID = 0x004290u;

        bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) {
                return false;
            }
            for (std::size_t i = 0; i < a.size(); ++i) {
                const auto ca = static_cast<unsigned char>(a[i]);
                const auto cb = static_cast<unsigned char>(b[i]);
                if (std::tolower(ca) != std::tolower(cb)) {
                    return false;
                }
            }
            return true;
        }

        bool IsMannequinRace(const RE::TESRace* race) noexcept {
            if (!race) {
                return false;
            }
            if (race->GetFormID() == kManakinRaceFormID) {
                return true;
            }
            if (race->morphRace && race->morphRace->GetFormID() == kManakinRaceFormID) {
                return true;
            }
            return race->armorParentRace && race->armorParentRace->GetFormID() == kManakinRaceFormID;
        }

        // Cycle-safe replacement for TESObjectARMA::IsValidRace, preventing infinite loops when
        // modded races set RNAM (armorParentRace) to themselves or a cycle.
        bool HasArmorRaceSafe(const RE::TESRace* sourceRace, const RE::TESRace* targetRace) noexcept {
            if (!sourceRace || !targetRace) {
                return false;
            }
            if (sourceRace == targetRace) {
                return true;
            }

            constexpr std::size_t kMaxRaceParentHops = 16;
            std::array<const RE::TESRace*, kMaxRaceParentHops> visited{};
            std::size_t visitedCount = 0;
            visited[visitedCount++] = sourceRace;

            const RE::TESRace* current = sourceRace->armorParentRace;
            while (current && visitedCount < kMaxRaceParentHops) {
                if (current == targetRace) {
                    return true;
                }
                for (std::size_t i = 0; i < visitedCount; ++i) {
                    if (visited[i] == current) {
                        return false;
                    }
                }
                visited[visitedCount++] = current;
                current = current->armorParentRace;
            }
            return false;
        }

        bool IsArmaValidForRace(const RE::TESObjectARMA* arma, const RE::TESRace* sourceRace) noexcept {
            if (!arma || !sourceRace) {
                return false;
            }
            if (HasArmorRaceSafe(sourceRace, arma->race)) {
                return true;
            }
            for (const auto* targetRace : arma->additionalRaces) {
                if (HasArmorRaceSafe(sourceRace, targetRace)) {
                    return true;
                }
            }
            return false;
        }

        bool IsMannequinNpcOrTemplate(const RE::TESNPC* startNpc) noexcept {
            const RE::TESNPC* cur = startNpc;
            for (int depth = 0; cur && depth < 8; ++depth) {
                if (cur->GetFormID() == kPlayerHouseMannequinFormID) {
                    return true;
                }
                const auto* srcFile = cur->GetFile(0);
                if (srcFile &&
                    cur->GetLocalFormID() == kHearthfireMannequinLocalFormID &&
                    EqualsIgnoreCaseAscii(srcFile->GetFilename(), "HearthFires.esm")) {
                    return true;
                }
                if (IsMannequinRace(cur->race)) {
                    return true;
                }
                if (cur->skin && cur->skin->GetFormID() == kArmorManakinFormID) {
                    return true;
                }
                cur = cur->baseTemplateForm ? cur->baseTemplateForm->As<RE::TESNPC>() : nullptr;
            }
            return false;
        }

        const RE::BGSKeyword* GetActorTypeNpcKeyword() noexcept {
            static std::atomic<const RE::BGSKeyword*> s_kw{nullptr};
            if (const auto* cached = s_kw.load(std::memory_order_acquire)) {
                return cached;
            }
            if (const auto* looked = RE::TESForm::LookupByID<RE::BGSKeyword>(kActorTypeNpcKeywordFormID)) {
                s_kw.store(looked, std::memory_order_release);
                return looked;
            }
            return nullptr;
        }

        std::uint32_t GetSkyrimOriginLocalID(const RE::TESForm* form) noexcept {
            if (!form) {
                return 0u;
            }
            const auto* origin = form->GetFile(0);
            if (!origin || !origin->fileName || origin->fileName[0] == '\0') {
                return 0u;
            }
            return EqualsIgnoreCaseAscii(origin->fileName, "Skyrim.esm") ? form->GetLocalFormID() : 0u;
        }

        bool IsCanonicalChildRaceLocalID(std::uint32_t localID) noexcept {
            switch (localID) {
                case 0x02C659u:  // ImperialRaceChild
                case 0x02C65Au:  // RedguardRaceChild
                case 0x02C65Bu:  // NordRaceChild
                case 0x02C65Cu:  // BretonRaceChild
                case 0x108272u:  // BretonRaceChildVampire
                    return true;
                default:
                    return false;
            }
        }

        std::uint32_t FindParentChildRaceSkyrimLocalID(const RE::TESRace* race) noexcept {
            if (!race) {
                return 0u;
            }
            if (race->morphRace) {
                const std::uint32_t morphId = GetSkyrimOriginLocalID(race->morphRace);
                if (IsCanonicalChildRaceLocalID(morphId)) {
                    return morphId;
                }
            }
            constexpr std::size_t kMaxHops = 8u;
            std::array<const RE::TESRace*, kMaxHops> visited{};
            std::size_t visitedCount = 0u;
            visited[visitedCount++] = race;

            const RE::TESRace* current = race->armorParentRace;
            while (current && visitedCount < kMaxHops) {
                const std::uint32_t curId = GetSkyrimOriginLocalID(current);
                if (IsCanonicalChildRaceLocalID(curId)) {
                    return curId;
                }
                for (std::size_t i = 0u; i < visitedCount; ++i) {
                    if (visited[i] == current) {
                        return 0u;
                    }
                }
                visited[visitedCount++] = current;
                current = current->armorParentRace;
            }
            return 0u;
        }

        const RE::BGSVoiceType* GetMaleChildVoice() noexcept {
            static std::atomic<const RE::BGSVoiceType*> s_form{nullptr};
            if (const auto* cached = s_form.load(std::memory_order_acquire)) {
                return cached;
            }
            if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                if (const auto* looked = dh->LookupForm<RE::BGSVoiceType>(kMaleChildVoiceSkyrimLocalID, "Skyrim.esm")) {
                    s_form.store(looked, std::memory_order_release);
                    return looked;
                }
            }
            return nullptr;
        }

        const RE::BGSVoiceType* GetFemaleChildVoice() noexcept {
            static std::atomic<const RE::BGSVoiceType*> s_form{nullptr};
            if (const auto* cached = s_form.load(std::memory_order_acquire)) {
                return cached;
            }
            if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                if (const auto* looked =
                        dh->LookupForm<RE::BGSVoiceType>(kFemaleChildVoiceSkyrimLocalID, "Skyrim.esm")) {
                    s_form.store(looked, std::memory_order_release);
                    return looked;
                }
            }
            return nullptr;
        }

        const RE::TESClass* GetChildClass() noexcept {
            static std::atomic<const RE::TESClass*> s_form{nullptr};
            if (const auto* cached = s_form.load(std::memory_order_acquire)) {
                return cached;
            }
            if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                if (const auto* looked = dh->LookupForm<RE::TESClass>(kChildClassSkyrimLocalID, "Skyrim.esm")) {
                    s_form.store(looked, std::memory_order_release);
                    return looked;
                }
            }
            return nullptr;
        }

        const RE::TESFaction* GetAdoptableChildFaction() noexcept {
            static std::atomic<const RE::TESFaction*> s_form{nullptr};
            static std::atomic<bool> s_lookedUp{false};
            if (s_lookedUp.load(std::memory_order_acquire)) {
                return s_form.load(std::memory_order_acquire);
            }
            if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                const auto* looked =
                    dh->LookupForm<RE::TESFaction>(kAdoptableFactionHearthfireLocalID, "HearthFires.esm");
                s_form.store(looked, std::memory_order_release);
                s_lookedUp.store(true, std::memory_order_release);
                return looked;
            }
            return nullptr;
        }

        bool IsChildVoiceType(const RE::BGSVoiceType* voice) noexcept {
            if (!voice) {
                return false;
            }
            const auto* maleV = GetMaleChildVoice();
            const auto* femaleV = GetFemaleChildVoice();
            if (maleV || femaleV) {
                return voice == maleV || voice == femaleV;
            }
            const std::uint32_t skyrimId = GetSkyrimOriginLocalID(voice);
            return skyrimId == kMaleChildVoiceSkyrimLocalID || skyrimId == kFemaleChildVoiceSkyrimLocalID;
        }

        bool IsChildClassForm(const RE::TESClass* npcClass) noexcept {
            if (!npcClass) {
                return false;
            }
            if (const auto* childCls = GetChildClass()) {
                return npcClass == childCls;
            }
            return GetSkyrimOriginLocalID(npcClass) == kChildClassSkyrimLocalID;
        }

        bool HasBaseFactionAnyRank(const RE::TESNPC* base, const RE::TESFaction* faction) noexcept {
            if (!base || !faction) {
                return false;
            }
            for (const auto& fr : base->factions) {
                if (fr.faction == faction) {
                    return true;
                }
            }
            return false;
        }

        bool HasAnyOutfitItemInInventory(
            const RE::BGSOutfit* outfit,
            const RE::InventoryChanges* invChanges) noexcept {
            if (!outfit || !invChanges || !invChanges->entryList) {
                return false;
            }
            for (const RE::TESForm* outfitItem : outfit->outfitItems) {
                if (!outfitItem) {
                    continue;
                }
                if (const auto* armor = outfitItem->As<RE::TESObjectARMO>()) {
                    for (const RE::InventoryEntryData* entry : *invChanges->entryList) {
                        if (entry && entry->object == armor) {
                            return true;
                        }
                    }
                } else if (outfitItem->Is(RE::FormType::LeveledItem)) {
                    // For leveled outfits, check if any body-slot armor already exists in inventory
                    // (worn or unworn) indicating the engine already instantiated the outfit.
                    for (const RE::InventoryEntryData* entry : *invChanges->entryList) {
                        if (!entry || !entry->object || !entry->object->IsArmor()) {
                            continue;
                        }
                        if (const auto* invAr = entry->object->As<RE::TESObjectARMO>()) {
                            if ((invAr->GetSlotMask().underlying() & Core::kSlotMask32Body) != 0u) {
                                return true;
                            }
                        }
                    }
                }
            }
            return false;
        }

    }  // namespace

    bool IsEligibleHumanoidActor(const RE::Actor* actor) noexcept {
        if (!actor) {
            return false;
        }
        const auto* base = actor->GetActorBase();
        const RE::TESRace* race = actor->GetRace();
        if (!race && base) {
            race = base->race;
        }

        const auto* actorSkin = actor->GetSkin();
        const bool isMannequin =
            IsMannequinRace(race) ||
            (actorSkin && actorSkin->GetFormID() == kArmorManakinFormID) ||
            (race && race->skin && race->skin->GetFormID() == kArmorManakinFormID) ||
            IsMannequinNpcOrTemplate(base);

        const auto* npcKw = GetActorTypeNpcKeyword();
        const bool hasActorTypeNpc =
            npcKw != nullptr && ((race && race->HasKeyword(npcKw)) || actor->HasKeyword(npcKw));

        const auto primarySex = (base && base->IsFemale()) ? RE::SEXES::kFemale : RE::SEXES::kMale;
        const auto fallbackSex = (primarySex == RE::SEXES::kFemale) ? RE::SEXES::kMale : RE::SEXES::kFemale;
        const char* bgPrimary = race ? race->behaviorGraphs[primarySex].GetModel() : nullptr;
        const char* bgFallback = race ? race->behaviorGraphs[fallbackSex].GetModel() : nullptr;

        bool hasRaceDefaultChildVoice = false;
        bool hasRaceChargenPresetChildVoice = false;
        if (race) {
            for (const auto* vt : race->defaultVoiceTypes) {
                if (IsChildVoiceType(vt)) {
                    hasRaceDefaultChildVoice = true;
                    break;
                }
            }
            if (!hasRaceDefaultChildVoice) {
                for (std::size_t idx = 0u; idx < RE::SEXES::kTotal && !hasRaceChargenPresetChildVoice; ++idx) {
                    const auto* fr = race->faceRelatedData[idx];
                    if (!fr || !fr->presetNPCs) {
                        continue;
                    }
                    for (const auto* preset : *fr->presetNPCs) {
                        if (preset && !preset->IsDeleted() && IsChildVoiceType(preset->voiceType)) {
                            hasRaceChargenPresetChildVoice = true;
                            break;
                        }
                    }
                }
            }
        }

        const auto* adoptableFaction = GetAdoptableChildFaction();
        const bool isInAdoptableFaction =
            adoptableFaction != nullptr &&
            (actor->IsInFaction(adoptableFaction) || HasBaseFactionAnyRank(base, adoptableFaction));

        const bool isChildRace =
            race != nullptr &&
            (race->IsChildRace() || (race->morphRace != nullptr && race->morphRace->IsChildRace()));

        const Core::ActorEligibilitySignals signals{
            .isDeleted = actor->IsDeleted(),
            .isPlayer = actor->IsPlayerRef(),
            .isChild = actor->IsChild(),
            .hasRace = race != nullptr,
            .isChildRace = isChildRace,
            .isMannequin = isMannequin,
            .hasActorTypeNpc = hasActorTypeNpc,
            .primaryBehaviorGraph = bgPrimary ? std::string_view{bgPrimary} : std::string_view{},
            .fallbackBehaviorGraph = bgFallback ? std::string_view{bgFallback} : std::string_view{},
            .raceSkyrimLocalId = GetSkyrimOriginLocalID(race),
            .parentChildRaceSkyrimLocalId = FindParentChildRaceSkyrimLocalID(race),
            .raceMaleHeight = race ? race->data.height[RE::SEXES::kMale] : 1.0f,
            .raceFemaleHeight = race ? race->data.height[RE::SEXES::kFemale] : 1.0f,
            .hasRaceDefaultChildVoice = hasRaceDefaultChildVoice,
            .hasRaceChargenPresetChildVoice = hasRaceChargenPresetChildVoice,
            .hasNpcChildClass = base ? IsChildClassForm(base->npcClass) : false,
            .hasNpcChildVoice = base ? IsChildVoiceType(base->voiceType) : false,
            .isInAdoptableFaction = isInAdoptableFaction,
        };
        return Core::IsEligibleHumanoidSignals(signals);
    }

    bool IsActorExcludedByConfig(RE::Actor* actor, const Core::ActorExclusionMatcher& matcher) {
        if (!actor || matcher.Empty()) {
            return false;
        }
        const bool isPlayer = actor->IsPlayerRef();

        if (const auto* base = actor->GetActorBase()) {
            const auto* baseFile = base->GetFile(0);
            const char* baseEdid = base->GetFormEditorID();
            const Core::NpcIdentityView baseId{
                .isPlayer = isPlayer,
                .sourcePlugin = baseFile ? std::string_view{baseFile->GetFilename()} : std::string_view{},
                .localFormID = base->GetLocalFormID(),
                .editorID = baseEdid ? std::string_view{baseEdid} : std::string_view{},
                .isLightPlugin = baseFile != nullptr && baseFile->IsLight(),
            };
            if (matcher.IsExcluded(baseId)) {
                return true;
            }
        }

        const auto* refFile = actor->GetFile(0);
        const char* refEdid = actor->GetFormEditorID();
        const Core::NpcIdentityView refId{
            .isPlayer = isPlayer,
            .sourcePlugin = refFile ? std::string_view{refFile->GetFilename()} : std::string_view{},
            .localFormID = actor->GetLocalFormID(),
            .editorID = refEdid ? std::string_view{refEdid} : std::string_view{},
            .isLightPlugin = refFile != nullptr && refFile->IsLight(),
        };
        return matcher.IsExcluded(refId);
    }

    namespace {

        ExtractedActorFormSnapshot ExtractActorFormSnapshotImpl(
            RE::Actor* actor,
            const RE::TESObjectARMO* previewArmor,
            bool usePreviewOverride,
            PreviewArmorMode previewMode,
            bool* outAlreadyEquipped) {
            if (outAlreadyEquipped) {
                *outAlreadyEquipped = false;
            }
            ExtractedActorFormSnapshot snap{};
        if (!actor || !IsEligibleHumanoidActor(actor)) {
            return snap;
        }
        snap.validActor = true;

        const auto* base = actor->GetActorBase();
        if (base) {
            snap.isFemale = base->IsFemale();
        }
        const auto sex = snap.isFemale ? RE::SEX::kFemale : RE::SEX::kMale;

        auto* race = actor->GetRace();
        if (race) {
            snap.raceFormID = race->GetFormID();
        }

        const auto& bipedPtr = actor->GetBiped(false);
        const RE::BipedAnim* biped = bipedPtr.get();

        // 1. Walk bare skin forms directly (extraList skin -> base->skin -> race->skin).
        // NEVER call Actor::GetSkin(BipedObjectSlot, bool), which in CommonLibVR returns worn
        // gauntlets/boots via GetWornArmor first and allocates an entire inventory map!
        std::array<RE::TESObjectARMO*, 3> skinSources{
            actor->GetSkin(),
            base ? base->skin : nullptr,
            race ? race->skin : nullptr,
        };

        constexpr std::uint32_t kHandsBit =
            static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kHands);
        constexpr std::uint32_t kFeetBit =
            static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kFeet);

        for (std::size_t si = 0u; si < skinSources.size(); ++si) {
            RE::TESObjectARMO* srcSkin = skinSources[si];
            if (!srcSkin) {
                continue;
            }
            bool duplicate = false;
            for (std::size_t prev = 0u; prev < si; ++prev) {
                if (skinSources[prev] == srcSkin) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) {
                continue;
            }

            for (const RE::TESObjectARMA* arma : srcSkin->armorAddons) {
                if (!arma || (race && !IsArmaValidForRace(arma, race))) {
                    continue;
                }
                const auto slotMask = arma->GetSlotMask().underlying();
                const SelectedArmaModel sel = SelectArmaRawModel(arma, sex);
                if (!sel.rawModel) {
                    continue;
                }

                if ((slotMask & Core::kSlotMask32Body) != 0u) {
                    const ArmaOriginInfo origin = ExtractArmaOrigin(arma, srcSkin);
                    ExtractedSkinTorsoSnapshot torsoSnap{
                        .present = true,
                        .pluginName = origin.pluginName,
                        .localFormID = origin.localFormID,
                        .isESL = origin.isESL,
                        .textureOverrides =
                            ResolveTextureOverrides(arma, sex, sel.modelSex, Core::kSlotMask32Body, biped),
                    };
                    if (snap.primaryBodyRawModel.empty()) {
                        snap.primaryBodyRawModel = sel.rawModel;
                        snap.primarySkinTorso = std::move(torsoSnap);
                    } else if (snap.fallbackBodyRawModel.empty() && sel.rawModel != snap.primaryBodyRawModel) {
                        snap.fallbackBodyRawModel = sel.rawModel;
                        snap.fallbackSkinTorso = std::move(torsoSnap);
                    }
                }
                if ((slotMask & kHandsBit) != 0u) {
                    if (snap.primaryHandsRawModel.empty()) {
                        snap.primaryHandsRawModel = sel.rawModel;
                    } else if (snap.fallbackHandsRawModel.empty() && sel.rawModel != snap.primaryHandsRawModel) {
                        snap.fallbackHandsRawModel = sel.rawModel;
                    }
                }
                if ((slotMask & kFeetBit) != 0u) {
                    if (snap.primaryFeetRawModel.empty()) {
                        snap.primaryFeetRawModel = sel.rawModel;
                    } else if (snap.fallbackFeetRawModel.empty() && sel.rawModel != snap.primaryFeetRawModel) {
                        snap.fallbackFeetRawModel = sel.rawModel;
                    }
                }
            }
        }

        // 2. Collect worn armors from InventoryChanges + loaded 3D BipedAnim, plus uninstantiated
        // defaultOutfit/sleepOutfit fallback for unloaded NPCs (including partial SPID rings/cloaks).
        std::vector<const RE::TESObjectARMO*> wornArmors;
        std::vector<const RE::TESObjectARMO*> unwornInventoryArmors;
        std::uint32_t occupiedWornSlots = 0u;
        auto appendArmor = [&](const RE::TESObjectARMO* armor) {
            if (!armor || armor->IsShield()) {
                return;
            }
            if (std::find(wornArmors.begin(), wornArmors.end(), armor) == wornArmors.end()) {
                wornArmors.push_back(armor);
                occupiedWornSlots |= armor->GetSlotMask().underlying();
            }
        };

        auto* invChanges = actor->GetInventoryChanges(true);
        if (invChanges && invChanges->entryList) {
            for (const RE::InventoryEntryData* entry : *invChanges->entryList) {
                if (!entry || !entry->object || !entry->object->IsArmor()) {
                    continue;
                }
                const auto* armo = entry->object->As<RE::TESObjectARMO>();
                if (!armo || armo->IsShield()) {
                    continue;
                }
                if (entry->IsWorn()) {
                    appendArmor(armo);
                } else {
                    unwornInventoryArmors.push_back(armo);
                }
            }
        }

        if (actor->Is3DLoaded() && biped) {
            const RE::TESObjectARMO* actorSkin = skinSources[0];
            const RE::TESObjectARMO* baseSkin = skinSources[1];
            const RE::TESObjectARMO* raceSkin = skinSources[2];
            for (std::uint32_t slot = 0u; slot < RE::BIPED_OBJECTS::kEditorTotal; ++slot) {
                const auto& obj = biped->objects[slot];
                if (!obj.item || !obj.item->IsArmor() || !obj.partClone || obj.partClone->GetAppCulled()) {
                    continue;
                }
                const auto* bipedArmor = obj.item->As<RE::TESObjectARMO>();
                if (!bipedArmor || bipedArmor == actorSkin || bipedArmor == baseSkin || bipedArmor == raceSkin) {
                    continue;
                }
                // Do not let a stale 3D BipedAnim node (pending deferred NiNodeUpdate while paused in
                // InventoryMenu/ContainerMenu or during OnObjectUnequipped) resurrect an inventory
                // armor that InventoryChanges has already marked unworn.
                if (std::find(unwornInventoryArmors.begin(), unwornInventoryArmors.end(), bipedArmor) !=
                    unwornInventoryArmors.end()) {
                    continue;
                }
                appendArmor(bipedArmor);
            }
        }

        if (base && (!actor->Is3DLoaded() || !invChanges)) {
            const auto* actorState = actor->AsActorState();
            const bool isSleeping =
                actorState && actorState->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSleeping;
            const RE::BGSOutfit* outfit =
                (isSleeping && base->sleepOutfit) ? base->sleepOutfit : base->defaultOutfit;
            // Merge non-conflicting defaultOutfit/sleepOutfit armors when either wornArmors is empty
            // or the engine has not yet instantiated the NPC's outfit into InventoryChanges (e.g., an
            // unloaded town NPC given only a ring or cloak by SPID/quest scripts).
            if (outfit && (wornArmors.empty() || !HasAnyOutfitItemInInventory(outfit, invChanges))) {
                for (const RE::TESForm* item : outfit->outfitItems) {
                    if (!item || !item->IsArmor()) {
                        continue;
                    }
                    const auto* outfitArmor = item->As<RE::TESObjectARMO>();
                    if (!outfitArmor || outfitArmor->IsShield()) {
                        continue;
                    }
                    const std::uint32_t outfitSlots = outfitArmor->GetSlotMask().underlying();
                    if ((occupiedWornSlots & outfitSlots) == 0u) {
                        appendArmor(outfitArmor);
                    }
                }
            }
        }

        if (usePreviewOverride && previewArmor) {
            if (previewArmor->IsShield()) {
                snap.validActor = false;
                return snap;
            }
            const bool alreadyWorn =
                std::find(wornArmors.begin(), wornArmors.end(), previewArmor) != wornArmors.end();
            if (outAlreadyEquipped) {
                *outAlreadyEquipped = alreadyWorn;
            }
            if (previewMode == PreviewArmorMode::StandaloneOnly) {
                wornArmors.clear();
                wornArmors.push_back(previewArmor);
            } else if (alreadyWorn) {
                wornArmors.erase(
                    std::remove(wornArmors.begin(), wornArmors.end(), previewArmor),
                    wornArmors.end());
            } else {
                const std::uint32_t previewSlots = previewArmor->GetSlotMask().underlying();
                if (previewSlots != 0u) {
                    wornArmors.erase(
                        std::remove_if(
                            wornArmors.begin(),
                            wornArmors.end(),
                            [previewSlots](const RE::TESObjectARMO* existing) {
                                return existing &&
                                       (existing->GetSlotMask().underlying() & previewSlots) != 0u;
                            }),
                        wornArmors.end());
                }
                wornArmors.push_back(previewArmor);
            }
        }

        // 3. Expand worn armors into valid-race TESObjectARMA snapshots.
        constexpr std::uint32_t kReplacementSlotBits = Core::kSlotMask32Body | kHandsBit | kFeetBit;

        for (const RE::TESObjectARMO* armor : wornArmors) {
            const bool isSyntheticPreviewArmor = usePreviewOverride && (armor == previewArmor);
            const RE::BipedAnim* effectiveBiped = isSyntheticPreviewArmor ? nullptr : biped;
            const std::uint32_t armorFormID = armor->GetFormID();
            const std::uint32_t armoSlotMask = armor->GetSlotMask().underlying();

            std::vector<const RE::TESObjectARMA*> validArmas;
            validArmas.reserve(armor->armorAddons.size());
            std::uint32_t unionArmaSlots = 0u;
            std::size_t primaryArmaIdx = 0u;
            bool foundBodyArma = false;
            for (const RE::TESObjectARMA* arma : armor->armorAddons) {
                if (!arma || (race && !IsArmaValidForRace(arma, race))) {
                    continue;
                }
                const std::uint32_t rawMask = arma->GetSlotMask().underlying();
                if (rawMask == 0u && armoSlotMask == 0u) {
                    continue;
                }
                if (!foundBodyArma && (rawMask & Core::kSlotMask32Body) != 0u) {
                    primaryArmaIdx = validArmas.size();
                    foundBodyArma = true;
                }
                unionArmaSlots |= rawMask;
                validArmas.push_back(arma);
            }
            const std::uint32_t orphanedReplacementBits =
                (armoSlotMask & kReplacementSlotBits) & ~unionArmaSlots;

            for (std::size_t armaIdx = 0u; armaIdx < validArmas.size(); ++armaIdx) {
                const RE::TESObjectARMA* arma = validArmas[armaIdx];
                std::uint32_t slotMask = arma->GetSlotMask().underlying();
                if (slotMask == 0u) {
                    slotMask = armoSlotMask;
                }
                if (armaIdx == primaryArmaIdx) {
                    slotMask |= orphanedReplacementBits;
                }
                if (slotMask == 0u || Core::IsNonClothingAddonSlotMask(slotMask)) {
                    continue;
                }

                const SelectedArmaModel sel = SelectArmaRawModel(arma, sex);
                if (!sel.rawModel) {
                    continue;
                }

                const ArmaOriginInfo origin = ExtractArmaOrigin(arma, armor);
                const auto priority = static_cast<std::int16_t>(arma->data.priorities[sex]);
                snap.wornArmas.push_back(ExtractedArmaPieceSnapshot{
                    .armaFormID = arma->GetFormID(),
                    .armorFormID = armorFormID,
                    .pluginName = origin.pluginName,
                    .localFormID = origin.localFormID,
                    .isESL = origin.isESL,
                    .effectiveSlotMask = slotMask,
                    .priority = priority,
                    .primarySlotHint = Core::ComputePrimarySlotHint(slotMask),
                    .is3DNodeVisible = isSyntheticPreviewArmor
                        ? true
                        : IsArmaNodeVisibleIn3D(actor, effectiveBiped, arma, slotMask),
                    .rawModelPath = sel.rawModel,
                    .textureOverrides = ResolveTextureOverrides(arma, sex, sel.modelSex, slotMask, effectiveBiped),
                });
            }
        }

        return snap;
        }

    }  // namespace

    ExtractedActorFormSnapshot ExtractActorFormSnapshot(RE::Actor* actor) {
        return ExtractActorFormSnapshotImpl(actor, nullptr, false, PreviewArmorMode::StandaloneOnly, nullptr);
    }

    ExtractedActorFormSnapshot ExtractActorFormSnapshotForPreview(
        RE::Actor* actor,
        const RE::TESObjectARMO* previewArmor,
        PreviewArmorMode mode,
        bool* outAlreadyEquipped) {
        if (!actor || !previewArmor) {
            if (outAlreadyEquipped) {
                *outAlreadyEquipped = false;
            }
            return {};
        }
        return ExtractActorFormSnapshotImpl(actor, previewArmor, true, mode, outAlreadyEquipped);
    }

    namespace {

        std::pair<Core::BodyGridAssetPaths, const ExtractedSkinTorsoSnapshot*> ResolveSnapshotBodyPaths(
            const ExtractedActorFormSnapshot& snapshot,
            const Core::IVfsAssetReader& vfs,
            Core::RuntimeCoordinator& coordinator) {
            Core::BodyGridAssetPaths paths{};
            paths.isFemale = snapshot.isFemale;
            const ExtractedSkinTorsoSnapshot* chosenTorso = nullptr;

            if (!snapshot.primaryBodyRawModel.empty()) {
                paths.bodyNifVfsPath = coordinator.ResolveArmaNifPath(snapshot.primaryBodyRawModel, vfs);
                if (!paths.bodyNifVfsPath.empty()) {
                    chosenTorso = &snapshot.primarySkinTorso;
                }
            }
            if (paths.bodyNifVfsPath.empty() && !snapshot.fallbackBodyRawModel.empty()) {
                paths.bodyNifVfsPath = coordinator.ResolveArmaNifPath(snapshot.fallbackBodyRawModel, vfs);
                if (!paths.bodyNifVfsPath.empty()) {
                    chosenTorso = &snapshot.fallbackSkinTorso;
                }
            }

            if (!snapshot.primaryHandsRawModel.empty()) {
                paths.handsNifVfsPath = coordinator.ResolveArmaNifPath(snapshot.primaryHandsRawModel, vfs);
            }
            if (paths.handsNifVfsPath.empty() && !snapshot.fallbackHandsRawModel.empty()) {
                paths.handsNifVfsPath = coordinator.ResolveArmaNifPath(snapshot.fallbackHandsRawModel, vfs);
            }

            if (!snapshot.primaryFeetRawModel.empty()) {
                paths.feetNifVfsPath = coordinator.ResolveArmaNifPath(snapshot.primaryFeetRawModel, vfs);
            }
            if (paths.feetNifVfsPath.empty() && !snapshot.fallbackFeetRawModel.empty()) {
                paths.feetNifVfsPath = coordinator.ResolveArmaNifPath(snapshot.fallbackFeetRawModel, vfs);
            }

            return {std::move(paths), chosenTorso};
        }

    }  // namespace

    bool AreSnapshotAssetsWarm(
        const ExtractedActorFormSnapshot& snapshot,
        const Core::RuntimeCoordinator& coordinator) {
        if (!snapshot.validActor ||
            (snapshot.primaryBodyRawModel.empty() && snapshot.fallbackBodyRawModel.empty())) {
            return false;
        }

        auto normalizeWeightVariant = [](std::string_view raw, char weightDigit) -> std::string {
            std::string norm = Core::NormalizeAssetPath(raw, "meshes\\");
            if (norm.ends_with("_0.nif") || norm.ends_with("_1.nif")) {
                norm[norm.size() - 5u] = weightDigit;
            }
            return norm;
        };

        const std::string_view bodyRaw =
            snapshot.primaryBodyRawModel.empty() ? std::string_view{snapshot.fallbackBodyRawModel}
                                                 : std::string_view{snapshot.primaryBodyRawModel};
        const std::string_view handsRaw =
            snapshot.primaryHandsRawModel.empty() ? std::string_view{snapshot.fallbackHandsRawModel}
                                                  : std::string_view{snapshot.primaryHandsRawModel};
        const std::string_view feetRaw =
            snapshot.primaryFeetRawModel.empty() ? std::string_view{snapshot.fallbackFeetRawModel}
                                                 : std::string_view{snapshot.primaryFeetRawModel};

        Core::BodyGridAssetPaths guessedPaths{
            .bodyNifVfsPath = normalizeWeightVariant(bodyRaw, '1'),
            .handsNifVfsPath = normalizeWeightVariant(handsRaw, '1'),
            .feetNifVfsPath = normalizeWeightVariant(feetRaw, '1'),
            .isFemale = snapshot.isFemale,
        };
        Core::OpaqueBodyGridPtr grid = coordinator.FindCachedBodyGrid(guessedPaths);
        if (!grid) {
            guessedPaths.bodyNifVfsPath = normalizeWeightVariant(bodyRaw, '0');
            guessedPaths.handsNifVfsPath = normalizeWeightVariant(handsRaw, '0');
            guessedPaths.feetNifVfsPath = normalizeWeightVariant(feetRaw, '0');
            grid = coordinator.FindCachedBodyGrid(guessedPaths);
            if (!grid) {
                return false;
            }
        }

        if (!coordinator.FindCachedMeshFingerprint(guessedPaths.bodyNifVfsPath).has_value()) {
            return false;
        }

        const std::uint64_t bodyGridHash = Core::GetBodyGridHash(*grid);
        for (const auto& piece : snapshot.wornArmas) {
            const Core::ArmaCacheKey cacheKey{
                .armaFormID = piece.armaFormID,
                .armorFormID = piece.armorFormID,
                .textureOverrides = piece.textureOverrides,
                .bodyGridHash = bodyGridHash,
                .slotMask = piece.effectiveSlotMask,
                .priority = piece.priority,
                .isFemale = snapshot.isFemale,
            };
            if (!coordinator.FindArmaResolution(cacheKey).has_value()) {
                return false;
            }
        }
        return true;
    }

    ExtractedActorEquipment FinalizeExtractedEquipment(
        const ExtractedActorFormSnapshot& snapshot,
        const Core::IVfsAssetReader& vfs,
        Core::RuntimeCoordinator& coordinator) {
        ExtractedActorEquipment extracted{};
        if (!snapshot.validActor) {
            return extracted;
        }
        extracted.validActor = true;
        extracted.isFemale = snapshot.isFemale;
        extracted.raceFormID = snapshot.raceFormID;

        auto [bodyPaths, chosenTorso] = ResolveSnapshotBodyPaths(snapshot, vfs, coordinator);
        extracted.bodyGridPaths = std::move(bodyPaths);
        extracted.bodyGrid = coordinator.GetOrBuildBodyGrid(extracted.bodyGridPaths, vfs);
        if (!extracted.bodyGrid) {
            return extracted;
        }
        const std::uint64_t bodyGridHash = Core::GetBodyGridHash(*extracted.bodyGrid);

        if (chosenTorso && chosenTorso->present && !extracted.bodyGridPaths.bodyNifVfsPath.empty()) {
            const std::uint64_t skinFp =
                coordinator.GetOrComputeMeshFingerprint(extracted.bodyGridPaths.bodyNifVfsPath, vfs);
            if (skinFp != 0u) {
                const Core::Tier1CacheKey skinKey = Core::MakeTier1CacheKey(
                    chosenTorso->pluginName,
                    chosenTorso->localFormID,
                    chosenTorso->isESL,
                    extracted.isFemale,
                    chosenTorso->textureOverrides,
                    skinFp,
                    bodyGridHash,
                    Core::kSlotMask32Body,
                    0);

                extracted.nakedTorsoFallback = Core::CandidatePieceInput{
                    .key = skinKey,
                    .slotMask = Core::kSlotMask32Body,
                    .armorFormID = 0u,
                    .priority = 0,
                    .primarySlotHint = 32u,
                    .isNakedTorso = true,
                    .is3DNodeVisible = true,
                };
                extracted.assetDescriptors.push_back(Core::PieceAssetDescriptor{
                    .key = skinKey,
                    .nifVfsPath = extracted.bodyGridPaths.bodyNifVfsPath,
                    .textureOverrides = chosenTorso->textureOverrides,
                    .armorFormID = 0u,
                    .slotMask = Core::kSlotMask32Body,
                    .priority = 0,
                    .isFemale = extracted.isFemale,
                    .isNakedTorso = true,
                    .bodyGridHash = bodyGridHash,
                });
            }
        }

        extracted.candidates.reserve(snapshot.wornArmas.size());
        extracted.assetDescriptors.reserve(extracted.assetDescriptors.size() + snapshot.wornArmas.size());

        for (const auto& piece : snapshot.wornArmas) {
            const Core::ArmaCacheKey cacheKey{
                .armaFormID = piece.armaFormID,
                .armorFormID = piece.armorFormID,
                .textureOverrides = piece.textureOverrides,
                .bodyGridHash = bodyGridHash,
                .slotMask = piece.effectiveSlotMask,
                .priority = piece.priority,
                .isFemale = extracted.isFemale,
            };

            Core::CachedArmaResolution resolvedArma{};
            if (auto cachedOpt = coordinator.FindArmaResolution(cacheKey); cachedOpt.has_value()) {
                resolvedArma = std::move(*cachedOpt);
            } else {
                std::string nifPath = coordinator.ResolveArmaNifPath(piece.rawModelPath, vfs);
                if (!nifPath.empty()) {
                    const std::uint64_t meshFp = coordinator.GetOrComputeMeshFingerprint(nifPath, vfs);
                    if (meshFp != 0u) {
                        resolvedArma.valid = true;
                        resolvedArma.tier1Key = Core::MakeTier1CacheKey(
                            piece.pluginName,
                            piece.localFormID,
                            piece.isESL,
                            extracted.isFemale,
                            piece.textureOverrides,
                            meshFp,
                            bodyGridHash,
                            piece.effectiveSlotMask,
                            piece.priority);
                        resolvedArma.nifPath = std::move(nifPath);
                        resolvedArma.textureOverrides = piece.textureOverrides;
                        resolvedArma.primarySlotHint = piece.primarySlotHint;
                        resolvedArma.slotMask = piece.effectiveSlotMask;
                        resolvedArma.priority = piece.priority;
                    }
                }
                coordinator.StoreArmaResolution(cacheKey, resolvedArma);
            }

            if (!resolvedArma.valid) {
                continue;
            }

            extracted.candidates.push_back(Core::CandidatePieceInput{
                .key = resolvedArma.tier1Key,
                .slotMask = piece.effectiveSlotMask,
                .armorFormID = piece.armorFormID,
                .priority = resolvedArma.priority,
                .primarySlotHint = resolvedArma.primarySlotHint,
                .isNakedTorso = false,
                .is3DNodeVisible = piece.is3DNodeVisible,
            });
            extracted.assetDescriptors.push_back(Core::PieceAssetDescriptor{
                .key = resolvedArma.tier1Key,
                .nifVfsPath = std::move(resolvedArma.nifPath),
                .textureOverrides = std::move(resolvedArma.textureOverrides),
                .armorFormID = piece.armorFormID,
                .slotMask = piece.effectiveSlotMask,
                .priority = resolvedArma.priority,
                .isFemale = extracted.isFemale,
                .isNakedTorso = false,
                .bodyGridHash = bodyGridHash,
            });
        }

        return extracted;
    }

    ExtractedActorEquipment ExtractActorEquipment(
        RE::Actor* actor,
        const Core::IVfsAssetReader& vfs,
        Core::RuntimeCoordinator& coordinator) {
        const ExtractedActorFormSnapshot snap = ExtractActorFormSnapshot(actor);
        return FinalizeExtractedEquipment(snap, vfs, coordinator);
    }

}  // namespace FashionPolice
