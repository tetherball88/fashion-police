#include "PCH.h"

#include "plugin/CoverageRuntimeService.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "plugin/ActorEquipmentExtractor.h"
#include "plugin/FormSyncService.h"

namespace FashionPolice {

    namespace {

        std::string SafeActorName(const RE::Actor* actor) {
            if (!actor) {
                return "<null>";
            }
            const char* rawName = actor->GetName();
            if ((!rawName || rawName[0] == '\0') && actor->GetActorBase()) {
                rawName = actor->GetActorBase()->GetName();
            }
            return (rawName && rawName[0] != '\0') ? std::string(rawName) : std::string("<unnamed>");
        }

        void LogColdEvaluatedPieces(std::span<const Core::ColdPieceEvalTiming> timings) {
            for (const auto& t : timings) {
                spdlog::info(
                    "[CoverageRuntimeService] Analyzed piece '{}' (armor={:08X}, slotMask=0x{:X}) "
                    "in {:.2f} ms -> {} sub-garment(s): {}",
                    t.nifVfsPath,
                    t.armorFormID,
                    t.slotMask,
                    t.elapsedMs,
                    t.subGarmentCount,
                    t.summary);
            }
        }

        void LogActorEvaluationDebug(
            std::uint32_t actorFormID,
            std::string_view actorName,
            std::string_view triggerSource,
            double totalMs,
            const ActorCoverageReport& report) {
            if (!spdlog::should_log(spdlog::level::debug)) {
                return;
            }
            spdlog::debug(
                "[CoverageRuntimeService] Evaluated '{}' ({:08X}) [src={}, {:.2f} ms]: "
                "exp={:.1f}% cont={:.1f}% flags=[{}] worn=[{}]",
                actorName.empty() ? std::string_view{"<unnamed>"} : actorName,
                actorFormID,
                triggerSource,
                totalMs,
                report.overallSkinExposure,
                report.overallContourFidelity,
                Core::FormatSummaryFlags(report.summaryFlags),
                Core::FormatWornGarments(report));
        }

        void DispatchCommitSideEffects(
            std::uint32_t actorFormID,
            std::string_view actorName,
            std::string_view triggerSource,
            double totalMs,
            Core::EvaluationCommitResult& result,
            Core::RuntimeCoordinator& coordinator) {
            LogColdEvaluatedPieces(result.newlyEvaluatedPieces);
            if (!result.committed) {
                return;
            }
            SyncActorFactions(actorFormID, result.ticket, result.desiredFactions);
            if (!result.armorUpdates.empty()) {
                SyncArmorKeywordsToForms(std::move(result.armorUpdates));
            }
            LogActorEvaluationDebug(actorFormID, actorName, triggerSource, totalMs, result.report);
            if (result.shouldNotifyListeners) {
                coordinator.NotifyListeners(actorFormID, result.report);
            }
        }

    }  // namespace

    CoverageRuntimeService::CoverageRuntimeService()
        : m_state(std::make_shared<RuntimeState>()) {}

    CoverageRuntimeService& CoverageRuntimeService::GetInstance() noexcept {
        static CoverageRuntimeService instance;
        return instance;
    }

    CoverageRuntimeService::~CoverageRuntimeService() {
        std::shared_ptr<WorkerPoolState> state;
        std::vector<std::thread> workers;
        {
            std::scoped_lock lock(m_poolInitMutex);
            state = m_poolState;
            workers = std::move(m_workers);
        }
        if (state) {
            {
                std::scoped_lock qlock(state->mutex);
                state->shuttingDown = true;
                state->jobs.clear();
            }
            state->cv.notify_all();
        }
        // Detach instead of join() so DLL_PROCESS_DETACH never deadlocks on loader lock.
        // Workers own a std::shared_ptr<RuntimeState> by value, keeping runtime state alive until exit.
        for (auto& t : workers) {
            if (t.joinable()) {
                t.detach();
            }
        }
    }

    std::uint32_t CoverageRuntimeService::GetVersion() const noexcept {
        return kAPIVersion;
    }

    Core::PluginConfig CoverageRuntimeService::GetConfigSnapshot() const {
        std::shared_lock lock(m_state->configMutex);
        return m_state->config;
    }

    bool CoverageRuntimeService::IsActorFactionsEnabled() const noexcept {
        return m_state->enableActorFactions.load(std::memory_order_acquire);
    }

    bool CoverageRuntimeService::IsArmorKeywordsEnabled() const noexcept {
        return m_state->enableArmorKeywords.load(std::memory_order_acquire);
    }

    std::uint32_t CoverageRuntimeService::GetEquipDebounceMs() const noexcept {
        return m_state->equipDebounceMs.load(std::memory_order_acquire);
    }

    std::optional<Core::ActorFactionState> CoverageRuntimeService::TryGetActorFactionStateForTicket(
        std::uint32_t actorFormID,
        Core::EvalTicket ticket) const noexcept {
        return m_state->coordinator.TryGetFactionStateForTicket(actorFormID, ticket);
    }

    bool CoverageRuntimeService::IsActorExcluded(RE::Actor* actor) const {
        std::shared_lock lock(m_state->configMutex);
        return IsActorExcludedByConfig(actor, m_state->exclusionMatcher);
    }

    void CoverageRuntimeService::EnsureWorkerPoolStarted(std::uint32_t threadCount) {
        std::scoped_lock initLock(m_poolInitMutex);
        if (!m_workers.empty()) {
            return;
        }
        const std::uint32_t clamped = std::clamp(threadCount, 1u, 16u);
        if (!m_poolState) {
            m_poolState = std::make_shared<WorkerPoolState>();
        }
        auto poolState = m_poolState;
        auto runtime = m_state;
        m_workers.reserve(clamped);
        for (std::uint32_t i = 0u; i < clamped; ++i) {
            m_workers.emplace_back([runtime, poolState]() {
                while (true) {
                    AsyncEvalJob job{};
                    {
                        std::unique_lock qlock(poolState->mutex);
                        poolState->cv.wait(qlock, [&] {
                            return poolState->shuttingDown || !poolState->jobs.empty();
                        });
                        if (poolState->shuttingDown) {
                            return;
                        }
                        job = std::move(poolState->jobs.front());
                        poolState->jobs.pop_front();
                    }

                    try {
                        if (!job.bodyGrid || job.actorFormID == 0u) {
                            continue;
                        }
                        const auto evalStart = std::chrono::steady_clock::now();
                        auto result = runtime->coordinator.EvaluateAsync(
                            job.actorFormID,
                            job.ticket,
                            *job.bodyGrid,
                            job.resolved,
                            job.descriptors,
                            runtime->vfsReader,
                            std::chrono::steady_clock::now(),
                            job.ttl);
                        const double totalMs = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - evalStart).count();
                        DispatchCommitSideEffects(
                            job.actorFormID,
                            job.actorName,
                            "settled-async",
                            totalMs,
                            result,
                            runtime->coordinator);
                    } catch (const std::exception& e) {
                        spdlog::error(
                            "[CoverageRuntimeService] Worker exception for {:08X}: {}",
                            job.actorFormID,
                            e.what());
                    } catch (...) {
                        spdlog::error(
                            "[CoverageRuntimeService] Unknown worker exception for {:08X}",
                            job.actorFormID);
                    }
                }
            });
        }
        spdlog::info("[CoverageRuntimeService] Started {} background evaluation worker thread(s).", clamped);
    }

    void CoverageRuntimeService::EnqueueAsyncJob(AsyncEvalJob job) {
        EnsureWorkerPoolStarted(m_state->workerThreads.load(std::memory_order_acquire));
        std::shared_ptr<WorkerPoolState> state;
        {
            std::scoped_lock initLock(m_poolInitMutex);
            state = m_poolState;
        }
        if (!state) {
            return;
        }
        {
            std::scoped_lock qlock(state->mutex);
            if (state->shuttingDown) {
                return;
            }
            for (auto it = state->jobs.begin(); it != state->jobs.end();) {
                if (it->actorFormID == job.actorFormID) {
                    it = state->jobs.erase(it);
                } else {
                    ++it;
                }
            }
            state->jobs.push_back(std::move(job));
        }
        state->cv.notify_one();
    }

    void CoverageRuntimeService::LoadConfiguration(const std::filesystem::path& dataRoot) {
        const auto iniPath = dataRoot / "SKSE" / "Plugins" / "FashionPolice.ini";
        const auto paintedFurPath =
            dataRoot / "SKSE" / "Plugins" / "FashionPolice" / "PaintedFurArmors.json";
        Core::PluginConfig loaded = Core::LoadConfigFromFile(iniPath);
        {
            std::unique_lock lock(m_state->configMutex);
            m_state->config = std::move(loaded);
            m_state->exclusionMatcher.Configure(m_state->config.excludedNpcs);
            m_state->enableActorFactions.store(m_state->config.enableActorFactions, std::memory_order_release);
            m_state->enableArmorKeywords.store(m_state->config.enableArmorKeywords, std::memory_order_release);
            m_state->enableDiskCache.store(m_state->config.enableDiskCache, std::memory_order_release);
            m_state->equipDebounceMs.store(m_state->config.equipDebounceMs, std::memory_order_release);
            m_state->actorCacheTtlSeconds.store(m_state->config.actorCacheTtlSeconds, std::memory_order_release);
            m_state->workerThreads.store(m_state->config.workerThreads, std::memory_order_release);
        }

        std::error_code fsErr;
        if (std::filesystem::exists(paintedFurPath, fsErr) && !fsErr) {
            if (m_state->coordinator.LoadPaintedFurRegistryFromFile(paintedFurPath)) {
                spdlog::info(
                    "[CoverageRuntimeService] Loaded {} painted-fur armor entries from '{}'",
                    m_state->coordinator.GetPaintedFurRegistrySize(),
                    paintedFurPath.string());
            } else {
                spdlog::warn(
                    "[CoverageRuntimeService] Failed to parse painted-fur registry '{}'; retaining {} existing entries",
                    paintedFurPath.string(),
                    m_state->coordinator.GetPaintedFurRegistrySize());
            }
        } else {
            m_state->coordinator.ClearPaintedFurRegistry();
        }

        spdlog::info("[CoverageRuntimeService] Configuration loaded from '{}'", iniPath.string());
    }

    void CoverageRuntimeService::InitializeCaches(const std::filesystem::path& dataRoot) {
        const auto cacheDir = dataRoot / "SKSE" / "Plugins" / "FashionPolice" / "cache";
        std::error_code ec;
        std::filesystem::remove(cacheDir / "armor_coverage_v2.bin", ec);

        const auto cachePath = cacheDir / "armor_coverage_v3.bin";
        auto& coordinator = m_state->coordinator;
        coordinator.SetCacheFilePath(cachePath);
        if (m_state->enableDiskCache.load(std::memory_order_acquire)) {
            if (coordinator.LoadTier1CacheFromDisk()) {
                spdlog::info(
                    "[CoverageRuntimeService] Loaded {} cached piece record(s) from '{}'",
                    coordinator.GetTier1PieceCount(),
                    cachePath.string());
            } else {
                spdlog::info("[CoverageRuntimeService] Starting fresh Tier-1 cache at '{}'", cachePath.string());
            }
        }
        EnsureWorkerPoolStarted(m_state->workerThreads.load(std::memory_order_acquire));
    }

    void CoverageRuntimeService::FlushCachesToDisk() noexcept {
        try {
            if (m_state->enableDiskCache.load(std::memory_order_acquire)) {
                m_state->coordinator.FlushTier1CacheIfDirty();
            }
        } catch (const std::exception& e) {
            spdlog::error("[CoverageRuntimeService] Exception flushing Tier-1 cache: {}", e.what());
        } catch (...) {
            spdlog::error("[CoverageRuntimeService] Unknown exception flushing Tier-1 cache.");
        }
    }

    void CoverageRuntimeService::OnGameSaveOrLoad() noexcept {
        try {
            m_state->coordinator.ClearRuntimeCaches();
            FlushCachesToDisk();
            spdlog::debug(
                "[CoverageRuntimeService] Save/load lifecycle: cleared runtime caches ({} Tier-1 piece(s) retained).",
                m_state->coordinator.GetTier1PieceCount());
        } catch (const std::exception& e) {
            spdlog::error("[CoverageRuntimeService] Exception during save/load lifecycle: {}", e.what());
        } catch (...) {
            spdlog::error("[CoverageRuntimeService] Unknown exception during save/load lifecycle.");
        }
    }

    bool CoverageRuntimeService::GetActorCoverage(std::uint32_t actorFormID, ActorCoverageReport* outReport) noexcept {
        if (!outReport || actorFormID == 0u) {
            return false;
        }
        try {
            const auto now = std::chrono::steady_clock::now();
            auto& coordinator = m_state->coordinator;
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
            if (!actor ||
                !IsEligibleHumanoidActor(actor) ||
                IsActorExcluded(actor)) {
                coordinator.EraseActor(actorFormID);
                return false;
            }
            if (auto cached = coordinator.TryGetValidActorReport(actorFormID, now); cached.has_value()) {
                *outReport = *cached;
                return true;
            }

            const auto extracted = ExtractActorEquipment(actor, m_state->vfsReader, coordinator);
            if (!extracted.validActor || !extracted.bodyGrid) {
                return false;
            }

            const auto resolved = Core::ResolveWornEquipment(
                extracted.isFemale,
                extracted.raceFormID,
                extracted.candidates,
                extracted.nakedTorsoFallback);

            const auto ttl = Core::RuntimeCoordinator::SecondsToTtl(
                m_state->actorCacheTtlSeconds.load(std::memory_order_acquire));
            if (auto matched = coordinator.TryGetMatchingSignatureReport(actorFormID, resolved.equipmentSignature, now, ttl);
                matched.has_value()) {
                *outReport = *matched;
                return true;
            }

            const std::string actorName = SafeActorName(actor);
            const auto evalStart = std::chrono::steady_clock::now();
            auto result = coordinator.EvaluateSync(
                actorFormID,
                *extracted.bodyGrid,
                resolved,
                extracted.assetDescriptors,
                m_state->vfsReader,
                std::chrono::steady_clock::now(),
                ttl,
                /*isSettledWarm=*/false);
            const double totalMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - evalStart).count();
            DispatchCommitSideEffects(actorFormID, actorName, "sync-query", totalMs, result, coordinator);
            *outReport = result.report;
            return true;
        } catch (const std::exception& e) {
            spdlog::error("[CoverageRuntimeService] Exception in GetActorCoverage({:08X}): {}", actorFormID, e.what());
            return false;
        } catch (...) {
            spdlog::error("[CoverageRuntimeService] Unknown exception in GetActorCoverage({:08X})", actorFormID);
            return false;
        }
    }

    ZoneState CoverageRuntimeService::GetZoneState(std::uint32_t actorFormID, Zone zone) noexcept {
        ActorCoverageReport report{};
        const auto zoneIdx = static_cast<std::size_t>(zone);
        if (zoneIdx >= static_cast<std::size_t>(Zone::Count) || !GetActorCoverage(actorFormID, &report)) {
            return ZoneState::Bare;
        }
        return report.zones[zoneIdx].state;
    }

    float CoverageRuntimeService::GetZoneSkinVisibility(std::uint32_t actorFormID, Zone zone) noexcept {
        ActorCoverageReport report{};
        const auto zoneIdx = static_cast<std::size_t>(zone);
        if (zoneIdx >= static_cast<std::size_t>(Zone::Count) || !GetActorCoverage(actorFormID, &report)) {
            return 1.0f;
        }
        return report.zones[zoneIdx].skinVisibility;
    }

    float CoverageRuntimeService::GetZoneContourFidelity(std::uint32_t actorFormID, Zone zone) noexcept {
        ActorCoverageReport report{};
        const auto zoneIdx = static_cast<std::size_t>(zone);
        if (zoneIdx >= static_cast<std::size_t>(Zone::Count) || !GetActorCoverage(actorFormID, &report)) {
            return 1.0f;
        }
        return report.zones[zoneIdx].contourFidelity;
    }

    ModestyTier CoverageRuntimeService::GetModestyTier(std::uint32_t actorFormID) noexcept {
        ActorCoverageReport report{};
        if (!GetActorCoverage(actorFormID, &report)) {
            return ModestyTier::Naked;
        }
        return Core::GetModestyTierFromFlags(report.summaryFlags);
    }

    std::uint32_t CoverageRuntimeService::GetSummaryFlags(std::uint32_t actorFormID) noexcept {
        ActorCoverageReport report{};
        if (!GetActorCoverage(actorFormID, &report)) {
            return kFlagNone;
        }
        return report.summaryFlags;
    }

    float CoverageRuntimeService::GetOverallSkinExposure(std::uint32_t actorFormID) noexcept {
        ActorCoverageReport report{};
        if (!GetActorCoverage(actorFormID, &report)) {
            return 100.0f;
        }
        return report.overallSkinExposure;
    }

    float CoverageRuntimeService::GetOverallContourFidelity(std::uint32_t actorFormID) noexcept {
        ActorCoverageReport report{};
        if (!GetActorCoverage(actorFormID, &report)) {
            return 100.0f;
        }
        return report.overallContourFidelity;
    }

    void CoverageRuntimeService::InvalidateActor(std::uint32_t actorFormID) noexcept {
        m_state->coordinator.InvalidateActor(actorFormID);
    }

    void CoverageRuntimeService::RegisterCallback(CoverageChangedCallback cb, void* userData) noexcept {
        m_state->coordinator.RegisterCallback(cb, userData);
    }

    void CoverageRuntimeService::NotifyActorSettled(std::uint32_t actorFormID) noexcept {
        if (actorFormID == 0u) {
            return;
        }
        try {
            auto& coordinator = m_state->coordinator;
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
            if (!actor ||
                !IsEligibleHumanoidActor(actor) ||
                IsActorExcluded(actor)) {
                coordinator.EraseActor(actorFormID);
                return;
            }

            const auto extracted = ExtractActorEquipment(actor, m_state->vfsReader, coordinator);
            if (!extracted.validActor || !extracted.bodyGrid) {
                return;
            }

            const auto resolved = Core::ResolveWornEquipment(
                extracted.isFemale,
                extracted.raceFormID,
                extracted.candidates,
                extracted.nakedTorsoFallback);

            const auto now = std::chrono::steady_clock::now();
            const auto ttl = Core::RuntimeCoordinator::SecondsToTtl(
                m_state->actorCacheTtlSeconds.load(std::memory_order_acquire));

            if (auto settled = coordinator.TrySettleMatchingSignature(actorFormID, resolved.equipmentSignature, now, ttl);
                settled.has_value()) {
                if (settled->shouldNotify) {
                    coordinator.NotifyListeners(actorFormID, settled->report);
                }
                return;
            }

            std::string actorName = SafeActorName(actor);
            if (coordinator.AreAllPiecesWarm(resolved)) {
                const auto evalStart = std::chrono::steady_clock::now();
                auto result = coordinator.EvaluateSync(
                    actorFormID,
                    *extracted.bodyGrid,
                    resolved,
                    extracted.assetDescriptors,
                    m_state->vfsReader,
                    std::chrono::steady_clock::now(),
                    ttl,
                    /*isSettledWarm=*/true);
                const double totalMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - evalStart).count();
                DispatchCommitSideEffects(actorFormID, actorName, "settled-warm", totalMs, result, coordinator);
                return;
            }

            const Core::EvalTicket ticket = coordinator.PrepareAsyncTicket(actorFormID);
            EnqueueAsyncJob(AsyncEvalJob{
                .actorFormID = actorFormID,
                .actorName = std::move(actorName),
                .ticket = ticket,
                .bodyGrid = extracted.bodyGrid,
                .resolved = resolved,
                .descriptors = extracted.assetDescriptors,
                .ttl = ttl,
            });
        } catch (const std::exception& e) {
            spdlog::error(
                "[CoverageRuntimeService] Exception in NotifyActorSettled({:08X}): {}",
                actorFormID,
                e.what());
        } catch (...) {
            spdlog::error("[CoverageRuntimeService] Unknown exception in NotifyActorSettled({:08X})", actorFormID);
        }
    }

}  // namespace FashionPolice
