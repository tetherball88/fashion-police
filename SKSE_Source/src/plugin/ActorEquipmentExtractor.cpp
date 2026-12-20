#include "PCH.h"

#include "plugin/ActorEquipmentExtractor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <string>
#include <string_view>

namespace FashionPolice {

    namespace {

        std::string ResolveArmaNifPath(
            const RE::TESObjectARMA* arma,
            RE::SEX primarySex,
            const Core::IVfsAssetReader& vfs,
            Core::RuntimeCoordinator& coordinator) {
            if (!arma) {
                return {};
            }

            const auto fallbackSex = (primarySex == RE::SEX::kFemale) ? RE::SEX::kMale : RE::SEX::kFemale;
            const char* rawModel = arma->bipedModels[primarySex].GetModel();
            if (!rawModel || rawModel[0] == '\0') {
                rawModel = arma->bipedModels[fallbackSex].GetModel();
            }
            if (!rawModel || rawModel[0] == '\0') {
                return {};
            }

            return coordinator.ResolveArmaNifPath(rawModel, vfs);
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
            RE::SEX sex,
            std::uint32_t slotMask,
            const RE::BipedAnim* biped) {
            std::vector<Core::SubmeshTextureOverride> overrides;
            if (!arma) {
                return overrides;
            }

            const auto& model = arma->bipedModels[sex];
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
            if (!addedSkinWildcard && arma->skinTextures[sex]) {
                if (auto ov = BuildNonSkinTextureOverride(arma->skinTextures[sex], -1, {}); ov.has_value()) {
                    overrides.push_back(std::move(*ov));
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

        Core::Tier1CacheKey BuildArmaKey(
            const RE::TESObjectARMA* arma,
            const RE::TESObjectARMO* fallbackOwner,
            bool isFemale,
            std::span<const Core::SubmeshTextureOverride> textureOverrides,
            std::uint64_t meshFingerprint,
            std::uint64_t bodyGridHash) noexcept {
            const RE::TESFile* file = arma ? arma->GetFile(0) : nullptr;
            if (!file && fallbackOwner) {
                file = fallbackOwner->GetFile(0);
            }
            const std::string_view pluginName = file ? std::string_view{file->GetFilename()} : std::string_view{};
            const bool isESL = file ? file->IsLight() : false;
            const std::uint32_t localFormID = arma ? arma->GetLocalFormID() : 0u;
            return Core::MakeTier1CacheKey(
                pluginName,
                localFormID,
                isESL,
                isFemale,
                textureOverrides,
                meshFingerprint,
                bodyGridHash);
        }

        constexpr RE::FormID kActorTypeNpcKeywordFormID = 0x00013794u;
        constexpr RE::FormID kManakinRaceFormID = 0x0010760Au;
        constexpr RE::FormID kArmorManakinFormID = 0x00107611u;
        constexpr RE::FormID kPlayerHouseMannequinFormID = 0x00089A85u;
        constexpr std::uint32_t kHearthfireMannequinLocalFormID = 0x0008B32u;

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

        // Cycle-safe replacement for CommonLibSSE-NG's TESObjectARMA::IsValidRace, preventing
        // infinite loops when modded races set RNAM (armorParentRace) to themselves or a cycle.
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

        Core::PaintedFurTier LookupFormPaintedFurTier(
            const RE::TESForm* form,
            const Core::RuntimeCoordinator& coordinator) noexcept {
            if (!form) {
                return Core::PaintedFurTier::None;
            }
            const auto* srcFile = form->GetFile(0);
            if (!srcFile) {
                return Core::PaintedFurTier::None;
            }
            return coordinator.LookupPaintedFur(
                std::string_view{srcFile->GetFilename()},
                form->GetLocalFormID(),
                srcFile->IsLight());
        }

        Core::PaintedFurTier ResolveArmorPaintedFurTier(
            const RE::TESObjectARMO* armor,
            const RE::TESObjectARMA* arma,
            const Core::RuntimeCoordinator& coordinator) noexcept {
            if (coordinator.GetPaintedFurRegistrySize() == 0u) {
                return Core::PaintedFurTier::None;
            }
            if (armor) {
                if (const auto direct = LookupFormPaintedFurTier(armor, coordinator);
                    direct != Core::PaintedFurTier::None) {
                    return direct;
                }
                constexpr std::size_t kMaxTemplateHops = 8u;
                std::array<const RE::TESObjectARMO*, kMaxTemplateHops> visited{};
                std::size_t visitedCount = 0u;
                visited[visitedCount++] = armor;
                const RE::TESObjectARMO* cur = armor->templateArmor;
                while (cur && visitedCount < kMaxTemplateHops) {
                    for (std::size_t i = 0u; i < visitedCount; ++i) {
                        if (visited[i] == cur) {
                            cur = nullptr;
                            break;
                        }
                    }
                    if (!cur) {
                        break;
                    }
                    if (const auto tmplTier = LookupFormPaintedFurTier(cur, coordinator);
                        tmplTier != Core::PaintedFurTier::None) {
                        return tmplTier;
                    }
                    visited[visitedCount++] = cur;
                    cur = cur->templateArmor;
                }
            }
            return LookupFormPaintedFurTier(arma, coordinator);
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

        const Core::ActorEligibilitySignals signals{
            .isDeleted = actor->IsDeleted(),
            .isChild = actor->IsChild(),
            .hasRace = race != nullptr,
            .isChildRace = race ? race->IsChildRace() : false,
            .isMannequin = isMannequin,
            .hasActorTypeNpc = hasActorTypeNpc,
            .primaryBehaviorGraph = bgPrimary ? std::string_view{bgPrimary} : std::string_view{},
            .fallbackBehaviorGraph = bgFallback ? std::string_view{bgFallback} : std::string_view{},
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

    ExtractedActorEquipment ExtractActorEquipment(
        RE::Actor* actor,
        const Core::IVfsAssetReader& vfs,
        Core::RuntimeCoordinator& coordinator) {
        ExtractedActorEquipment extracted{};
        if (!actor || !IsEligibleHumanoidActor(actor)) {
            return extracted;
        }
        extracted.validActor = true;

        const auto* base = actor->GetActorBase();
        if (base) {
            extracted.isFemale = base->IsFemale();
        }
        const auto sex = extracted.isFemale ? RE::SEX::kFemale : RE::SEX::kMale;

        auto* race = actor->GetRace();
        if (race) {
            extracted.raceFormID = race->GetFormID();
        }

        const auto& bipedPtr = actor->GetBiped(false);
        const RE::BipedAnim* biped = bipedPtr.get();

        // 1. Resolve actor's skin NIFs (body, optional hands/feet) and NakedTorso fallback.
        RE::TESObjectARMO* skinArmor = actor->GetSkin();
        if (!skinArmor && base) {
            skinArmor = base->skin;
        }
        if (!skinArmor && race) {
            skinArmor = race->skin;
        }

        const RE::TESObjectARMA* skinBodyArma = nullptr;
        auto scanSkinAddons = [&](RE::TESObjectARMO* srcSkin) {
            if (!srcSkin) {
                return;
            }
            for (const RE::TESObjectARMA* arma : srcSkin->armorAddons) {
                if (!arma || (race && !IsArmaValidForRace(arma, race))) {
                    continue;
                }
                const auto slotMask = arma->GetSlotMask().underlying();
                if (extracted.bodyGridPaths.bodyNifVfsPath.empty() && (slotMask & Core::kSlotMask32Body) != 0u) {
                    if (std::string path = ResolveArmaNifPath(arma, sex, vfs, coordinator); !path.empty()) {
                        extracted.bodyGridPaths.bodyNifVfsPath = std::move(path);
                        skinBodyArma = arma;
                    }
                }
                if (extracted.bodyGridPaths.handsNifVfsPath.empty() &&
                    (slotMask & static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kHands)) != 0u) {
                    if (std::string path = ResolveArmaNifPath(arma, sex, vfs, coordinator); !path.empty()) {
                        extracted.bodyGridPaths.handsNifVfsPath = std::move(path);
                    }
                }
                if (extracted.bodyGridPaths.feetNifVfsPath.empty() &&
                    (slotMask & static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kFeet)) != 0u) {
                    if (std::string path = ResolveArmaNifPath(arma, sex, vfs, coordinator); !path.empty()) {
                        extracted.bodyGridPaths.feetNifVfsPath = std::move(path);
                    }
                }
            }
        };

        scanSkinAddons(skinArmor);
        if (extracted.bodyGridPaths.handsNifVfsPath.empty()) {
            scanSkinAddons(actor->GetSkin(RE::BGSBipedObjectForm::BipedObjectSlot::kHands, true));
        }
        if (extracted.bodyGridPaths.feetNifVfsPath.empty()) {
            scanSkinAddons(actor->GetSkin(RE::BGSBipedObjectForm::BipedObjectSlot::kFeet, true));
        }

        extracted.bodyGrid = coordinator.GetOrBuildBodyGrid(extracted.bodyGridPaths, vfs);
        if (!extracted.bodyGrid) {
            return extracted;
        }
        const std::uint64_t bodyGridHash = Core::GetBodyGridHash(*extracted.bodyGrid);

        if (skinBodyArma && !extracted.bodyGridPaths.bodyNifVfsPath.empty()) {
            const std::uint64_t skinFp =
                coordinator.GetOrComputeMeshFingerprint(extracted.bodyGridPaths.bodyNifVfsPath, vfs);
            if (skinFp != 0u) {
                auto skinOverrides = ResolveTextureOverrides(skinBodyArma, sex, Core::kSlotMask32Body, biped);
                const Core::Tier1CacheKey skinKey =
                    BuildArmaKey(skinBodyArma, skinArmor, extracted.isFemale, skinOverrides, skinFp, bodyGridHash);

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
                    .textureOverrides = std::move(skinOverrides),
                    .armorFormID = 0u,
                    .slotMask = Core::kSlotMask32Body,
                    .priority = 0,
                    .isFemale = extracted.isFemale,
                    .isNakedTorso = true,
                    .bodyGridHash = bodyGridHash,
                });
            }
        }

        // 2. Collect worn armors from InventoryChanges (with defaultOutfit/sleepOutfit fallback for unloaded NPCs).
        std::vector<const RE::TESObjectARMO*> wornArmors;
        auto appendArmor = [&](const RE::TESObjectARMO* armor) {
            if (!armor || armor->IsShield()) {
                return;
            }
            if (std::find(wornArmors.begin(), wornArmors.end(), armor) == wornArmors.end()) {
                wornArmors.push_back(armor);
            }
        };

        auto* invChanges = actor->GetInventoryChanges(true);
        if (invChanges && invChanges->entryList) {
            for (const RE::InventoryEntryData* entry : *invChanges->entryList) {
                if (!entry || !entry->object || !entry->object->IsArmor() || !entry->IsWorn()) {
                    continue;
                }
                appendArmor(entry->object->As<RE::TESObjectARMO>());
            }
        }

        // Also collect non-skin armors that are visibly attached on the loaded 3D BipedAnim.
        // Outfit managers (e.g. Tailor) can swap outfits while a menu/console is open, leaving
        // InventoryChanges IsWorn() temporarily false while the armor meshes remain rendered on 3D.
        if (actor->Is3DLoaded() && biped) {
            const RE::TESObjectARMO* baseSkin = base ? base->skin : nullptr;
            const RE::TESObjectARMO* raceSkin = race ? race->skin : nullptr;
            for (std::uint32_t slot = 0u; slot < RE::BIPED_OBJECTS::kEditorTotal; ++slot) {
                const auto& obj = biped->objects[slot];
                if (!obj.item || !obj.item->IsArmor() || !obj.partClone || obj.partClone->GetAppCulled()) {
                    continue;
                }
                const auto* bipedArmor = obj.item->As<RE::TESObjectARMO>();
                if (!bipedArmor || bipedArmor == skinArmor || bipedArmor == baseSkin || bipedArmor == raceSkin) {
                    continue;
                }
                appendArmor(bipedArmor);
            }
        }

        if (wornArmors.empty() && base && (!actor->Is3DLoaded() || !invChanges)) {
            const auto* actorState = actor->AsActorState();
            const bool isSleeping =
                actorState && actorState->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSleeping;
            const RE::BGSOutfit* outfit =
                (isSleeping && base->sleepOutfit) ? base->sleepOutfit : base->defaultOutfit;
            if (outfit) {
                for (const RE::TESForm* item : outfit->outfitItems) {
                    if (item && item->IsArmor()) {
                        appendArmor(item->As<RE::TESObjectARMO>());
                    }
                }
            }
        }

        // 3. Expand worn armors into valid-race TESObjectARMA candidates + PieceAssetDescriptors.
        constexpr std::uint32_t kReplacementSlotBits =
            Core::kSlotMask32Body |
            static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kHands) |
            static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kFeet);

        for (const RE::TESObjectARMO* armor : wornArmors) {
            const std::uint32_t armorFormID = armor->GetFormID();
            const std::uint32_t armoSlotMask = armor->GetSlotMask().underlying();

            // Collect valid-race ARMAs first so any Body/Hands/Feet replacement slot claimed by the
            // ARMO (which Skyrim uses to unequip NakedBody/NakedHands/NakedFeet) but accidentally
            // omitted from all of its ARMAs is inherited by the primary ARMA of this armor.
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
                if (slotMask == 0u) {
                    continue;
                }

                auto texOverrides = ResolveTextureOverrides(arma, sex, slotMask, biped);
                const Core::ArmaCacheKey cacheKey{
                    .armaFormID = arma->GetFormID(),
                    .armorFormID = armorFormID,
                    .textureOverrides = texOverrides,
                    .bodyGridHash = bodyGridHash,
                    .isFemale = extracted.isFemale,
                };

                Core::CachedArmaResolution resolvedArma{};
                if (auto cachedOpt = coordinator.FindArmaResolution(cacheKey); cachedOpt.has_value()) {
                    resolvedArma = std::move(*cachedOpt);
                } else {
                    std::string nifPath = ResolveArmaNifPath(arma, sex, vfs, coordinator);
                    if (!nifPath.empty() && !Core::IsNonClothingAddonSlotMask(slotMask)) {
                        const std::uint64_t meshFp = coordinator.GetOrComputeMeshFingerprint(nifPath, vfs);
                        if (meshFp != 0u) {
                            resolvedArma.valid = true;
                            resolvedArma.tier1Key =
                                BuildArmaKey(arma, armor, extracted.isFemale, texOverrides, meshFp, bodyGridHash);
                            resolvedArma.nifPath = std::move(nifPath);
                            resolvedArma.textureOverrides = std::move(texOverrides);
                            resolvedArma.primarySlotHint = Core::ComputePrimarySlotHint(slotMask);
                            resolvedArma.slotMask = slotMask;
                            resolvedArma.priority = static_cast<std::int16_t>(arma->data.priorities[sex]);
                        }
                    }
                    coordinator.StoreArmaResolution(cacheKey, resolvedArma);
                }

                if (!resolvedArma.valid) {
                    continue;
                }

                const std::uint32_t effectiveSlotMask = resolvedArma.slotMask | slotMask;
                const bool visible = IsArmaNodeVisibleIn3D(actor, biped, arma, effectiveSlotMask);
                const Core::PaintedFurTier paintedFurTier =
                    ResolveArmorPaintedFurTier(armor, arma, coordinator);
                extracted.candidates.push_back(Core::CandidatePieceInput{
                    .key = resolvedArma.tier1Key,
                    .slotMask = effectiveSlotMask,
                    .armorFormID = armorFormID,
                    .priority = resolvedArma.priority,
                    .primarySlotHint = resolvedArma.primarySlotHint,
                    .isNakedTorso = false,
                    .is3DNodeVisible = visible,
                    .paintedFurTier = paintedFurTier,
                });
                extracted.assetDescriptors.push_back(Core::PieceAssetDescriptor{
                    .key = resolvedArma.tier1Key,
                    .nifVfsPath = std::move(resolvedArma.nifPath),
                    .textureOverrides = std::move(resolvedArma.textureOverrides),
                    .armorFormID = armorFormID,
                    .slotMask = effectiveSlotMask,
                    .priority = resolvedArma.priority,
                    .isFemale = extracted.isFemale,
                    .isNakedTorso = false,
                    .bodyGridHash = bodyGridHash,
                });
            }
        }

        return extracted;
    }

}  // namespace FashionPolice
