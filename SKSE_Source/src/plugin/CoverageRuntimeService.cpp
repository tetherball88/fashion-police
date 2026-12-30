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
#include "plugin/EquipDebounceSink.h"
#include "plugin/FormSyncService.h"
#include "plugin/SkyrimNetIntegration.h"

namespace FashionPolice {

    namespace {

        std::string PathToUtf8(const std::filesystem::path& path) noexcept {
            try {
                const auto u8 = path.u8string();
                return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
            } catch (...) {
                return "<path>";
            }
        }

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

        void LogColdEvaluatedPieces(
            bool shuttingDown,
            std::span<const Core::ColdPieceEvalTiming> timings) {
            if (shuttingDown) {
                return;
            }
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
            bool shuttingDown,
            std::uint32_t actorFormID,
            std::string_view actorName,
            std::string_view triggerSource,
            double totalMs,
            const ActorCoverageReport& report) {
            if (shuttingDown || !spdlog::should_log(spdlog::level::debug)) {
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

    }  // namespace

    void CoverageRuntimeService::DispatchCommitSideEffects(
        const std::shared_ptr<RuntimeState>& runtime,
        std::uint64_t jobLoadEpoch,
        std::uint32_t actorFormID,
        std::string_view actorName,
        std::string_view triggerSource,
        double totalMs,
        Core::EvaluationCommitResult& result) {
        if (!runtime) {
            return;
        }
        const bool shuttingDown = runtime->shuttingDown.load(std::memory_order_acquire);
        LogColdEvaluatedPieces(shuttingDown, result.newlyEvaluatedPieces);
        if (!result.committed || shuttingDown ||
            runtime->loadEpoch.load(std::memory_order_acquire) != jobLoadEpoch) {
            return;
        }

        LogActorEvaluationDebug(shuttingDown, actorFormID, actorName, triggerSource, totalMs, result.report);

        // Keep SkyrimNet's thread-safe JSON decorator cache fresh on every committed evaluation
        // regardless of whether shouldNotifyListeners fired (zero RE:: calls, mutex-protected).
        UpdateSkyrimNetActorOutfitState(actorFormID, result.report);

        // If already on the Skyrim main thread, commit factions, armor keywords, and listener
        // notifications inline in strict causal order so callers immediately observe updated state.
        if (IsOnMainThread()) {
            ApplyActorFactionsDirectOnMainThread(actorFormID, result.desiredFactions);
            if (!result.armorUpdates.empty()) {
                ApplyArmorKeywordsDirectOnMainThread(result.armorUpdates);
            }
            if (result.shouldNotifyListeners) {
                runtime->coordinator.NotifyListeners(actorFormID, result.report);
            }
            return;
        }

        // Off-thread worker completion: marshal faction sync, armor keyword sync, AND
        // CoverageChangedCallback invocation onto the Skyrim main thread in one epoch-guarded task
        // (invoked strictly outside all internal locks).
        if (const auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([runtime,
                            jobLoadEpoch,
                            actorFormID,
                            ticket = result.ticket,
                            report = result.report,
                            shouldNotify = result.shouldNotifyListeners,
                            armorUpdates = std::move(result.armorUpdates)]() {
                if (runtime->shuttingDown.load(std::memory_order_acquire) ||
                    runtime->loadEpoch.load(std::memory_order_acquire) != jobLoadEpoch) {
                    return;
                }
                if (!armorUpdates.empty()) {
                    ApplyArmorKeywordsDirectOnMainThread(armorUpdates);
                }
                if (const auto latestFactions =
                        runtime->coordinator.TryGetFactionStateForTicket(actorFormID, ticket);
                    latestFactions.has_value()) {
                    ApplyActorFactionsDirectOnMainThread(actorFormID, *latestFactions);
                    if (shouldNotify) {
                        runtime->coordinator.NotifyListeners(actorFormID, report);
                    }
                }
            });
        }
    }

    CoverageRuntimeService::CoverageRuntimeService()
        : m_state(std::make_shared<RuntimeState>()) {}

    CoverageRuntimeService& CoverageRuntimeService::GetInstance() noexcept {
        static CoverageRuntimeService instance;
        return instance;
    }

    CoverageRuntimeService::~CoverageRuntimeService() {
        if (m_state) {
            m_state->shuttingDown.store(true, std::memory_order_release);
            m_state->vfsReader.SetShuttingDown();
        }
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
        // Workers own a std::shared_ptr<RuntimeState> by value and gate all VFS/logging calls on shuttingDown.
        for (auto& t : workers) {
            if (t.joinable()) {
                t.detach();
            }
        }
    }

    std::uint32_t CoverageRuntimeService::GetVersion() const noexcept {
        return kAPIVersionV2;
    }

    Core::PluginConfig CoverageRuntimeService::GetConfigSnapshot() const {
        std::shared_lock lock(m_state->configMutex);
        return m_state->config;
    }

    CoverageRuntimeService::RuntimeDiagnosticsSnapshot CoverageRuntimeService::GetDiagnosticsSnapshot() const {
        RuntimeDiagnosticsSnapshot snap{};
        {
            std::shared_lock lock(m_state->configMutex);
            snap.dataRoot = m_state->dataRoot;
            snap.cacheFilePath = m_state->cacheFilePath;
            snap.hasEditorIdExclusionRules = m_state->exclusionMatcher.HasEditorIdRules();
        }
        snap.tier1PieceCount = m_state->coordinator.GetTier1PieceCount();
        snap.loadEpoch = m_state->loadEpoch.load(std::memory_order_acquire);

        std::shared_ptr<WorkerPoolState> poolState;
        {
            std::scoped_lock initLock(m_poolInitMutex);
            snap.workerThreadCount = m_workers.size();
            poolState = m_poolState;
        }
        if (poolState) {
            std::scoped_lock qlock(poolState->mutex);
            snap.pendingWorkerJobs = poolState->jobs.size();
        }
        return snap;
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

    bool CoverageRuntimeService::IsShuttingDown() const noexcept {
        return m_state->shuttingDown.load(std::memory_order_acquire);
    }

    std::uint64_t CoverageRuntimeService::GetLoadEpoch() const noexcept {
        return m_state->loadEpoch.load(std::memory_order_acquire);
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
                        if (poolState->shuttingDown ||
                            runtime->shuttingDown.load(std::memory_order_acquire)) {
                            return;
                        }
                        job = std::move(poolState->jobs.front());
                        poolState->jobs.pop_front();
                    }

                    bool evaluatedColdPieces = job.maintenanceOnly;
                    try {
                        if (job.maintenanceOnly ||
                            job.actorFormID == 0u ||
                            runtime->shuttingDown.load(std::memory_order_acquire) ||
                            runtime->loadEpoch.load(std::memory_order_acquire) != job.loadEpoch) {
                            if (!job.maintenanceOnly) {
                                continue;
                            }
                        } else {

                        const auto evalStart = std::chrono::steady_clock::now();
                        if (job.pendingSnapshot.has_value()) {
                            auto finalized = FinalizeExtractedEquipment(
                                *job.pendingSnapshot,
                                runtime->vfsReader,
                                runtime->coordinator);
                            if (!finalized.validActor || !finalized.bodyGrid ||
                                runtime->shuttingDown.load(std::memory_order_acquire) ||
                                runtime->loadEpoch.load(std::memory_order_acquire) != job.loadEpoch) {
                                continue;
                            }
                            job.bodyGrid = std::move(finalized.bodyGrid);
                            job.resolved = Core::ResolveWornEquipment(
                                finalized.isFemale,
                                finalized.raceFormID,
                                finalized.candidates,
                                finalized.nakedTorsoFallback);
                            job.descriptors = std::move(finalized.assetDescriptors);
                            job.pendingSnapshot.reset();
                        }

                        if (!job.bodyGrid) {
                            continue;
                        }

                        auto result = runtime->coordinator.EvaluateAsync(
                            job.actorFormID,
                            job.ticket,
                            *job.bodyGrid,
                            job.resolved,
                            job.descriptors,
                            runtime->vfsReader,
                            std::chrono::steady_clock::now(),
                            job.ttl);
                        evaluatedColdPieces = !result.newlyEvaluatedPieces.empty();
                        const double totalMs = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - evalStart).count();
                        DispatchCommitSideEffects(
                            runtime,
                            job.loadEpoch,
                            job.actorFormID,
                            job.actorName,
                            "settled-async",
                            totalMs,
                            result);
                        }
                    } catch (const std::exception& e) {
                        if (!runtime->shuttingDown.load(std::memory_order_acquire)) {
                            spdlog::error(
                                "[CoverageRuntimeService] Worker exception for {:08X}: {}",
                                job.actorFormID,
                                e.what());
                        }
                    } catch (...) {
                        if (!runtime->shuttingDown.load(std::memory_order_acquire)) {
                            spdlog::error(
                                "[CoverageRuntimeService] Unknown worker exception for {:08X}",
                                job.actorFormID);
                        }
                    }

                    // When the background queue drains after cold evaluations, immediately release
                    // transient decoded DDS mips from RAM and persist dirty Tier-1 records in the
                    // background so subsequent quicksaves do zero main-thread disk I/O.
                    if (evaluatedColdPieces && !runtime->shuttingDown.load(std::memory_order_acquire)) {
                        bool queueIdle = false;
                        {
                            std::scoped_lock qlock(poolState->mutex);
                            queueIdle = !poolState->shuttingDown && poolState->jobs.empty();
                        }
                        if (queueIdle && !runtime->shuttingDown.load(std::memory_order_acquire)) {
                            runtime->coordinator.TrimTransientCaches();
                            if (runtime->enableDiskCache.load(std::memory_order_acquire)) {
                                try {
                                    runtime->coordinator.FlushTier1CacheIfDirty();
                                } catch (...) {
                                }
                            }
                        }
                    }
                }
            });
        }
        spdlog::info("[CoverageRuntimeService] Started {} background evaluation worker thread(s).", clamped);
    }

    void CoverageRuntimeService::EnqueueAsyncJob(AsyncEvalJob job) {
        if (IsShuttingDown()) {
            return;
        }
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
                if ((job.maintenanceOnly && it->maintenanceOnly) ||
                    (!job.maintenanceOnly && !it->maintenanceOnly && it->actorFormID == job.actorFormID)) {
                    it = state->jobs.erase(it);
                } else {
                    ++it;
                }
            }
            state->jobs.push_back(std::move(job));
        }
        state->cv.notify_one();
    }

    void CoverageRuntimeService::ScheduleIdleCacheMaintenance() noexcept {
        try {
            EnqueueAsyncJob(AsyncEvalJob{
                .actorFormID = 0u,
                .maintenanceOnly = true,
                .loadEpoch = GetLoadEpoch(),
            });
        } catch (...) {
        }
    }

    void CoverageRuntimeService::LoadConfiguration(const std::filesystem::path& dataRoot) {
        const auto iniPath = dataRoot / "SKSE" / "Plugins" / "FashionPolice.ini";
        Core::PluginConfig loaded = Core::LoadConfigFromFile(iniPath);
        {
            std::unique_lock lock(m_state->configMutex);
            m_state->dataRoot = dataRoot;
            m_state->config = std::move(loaded);
            m_state->exclusionMatcher.Configure(m_state->config.excludedNpcs);
            m_state->enableActorFactions.store(m_state->config.enableActorFactions, std::memory_order_release);
            m_state->enableArmorKeywords.store(m_state->config.enableArmorKeywords, std::memory_order_release);
            m_state->enableDiskCache.store(m_state->config.enableDiskCache, std::memory_order_release);
            m_state->equipDebounceMs.store(m_state->config.equipDebounceMs, std::memory_order_release);
            m_state->actorCacheTtlSeconds.store(m_state->config.actorCacheTtlSeconds, std::memory_order_release);
            m_state->workerThreads.store(m_state->config.workerThreads, std::memory_order_release);
        }

        spdlog::info("[CoverageRuntimeService] Configuration loaded from '{}'", PathToUtf8(iniPath));
    }

    void CoverageRuntimeService::WarnIfEditorIdExclusionsUnavailable() const {
        bool hasEdidRules = false;
        {
            std::shared_lock lock(m_state->configMutex);
            hasEdidRules = m_state->exclusionMatcher.HasEditorIdRules();
        }
        if (!hasEdidRules) {
            return;
        }
        if (RE::TESForm::LookupByEditorID("Player") == nullptr) {
            spdlog::warn(
                "[CoverageRuntimeService] ExcludedNPCs contains bare EditorID entries, but runtime EditorIDs "
                "are stripped by Skyrim (po3_Tweaks 'Load EditorIDs' not detected). Use 'Plugin.esp:FormID' "
                "format or enable po3_Tweaks EditorID loading.");
        }
    }

    void CoverageRuntimeService::InitializeCaches(const std::filesystem::path& dataRoot) {
        const auto cacheDir = dataRoot / "SKSE" / "Plugins" / "FashionPolice" / "cache";
        std::error_code ec;
        std::filesystem::remove(cacheDir / "armor_coverage_v2.bin", ec);

        const auto cachePath = cacheDir / "armor_coverage_v3.bin";
        {
            std::unique_lock lock(m_state->configMutex);
            m_state->dataRoot = dataRoot;
            m_state->cacheFilePath = cachePath;
        }
        auto& coordinator = m_state->coordinator;
        coordinator.SetCacheFilePath(cachePath);
        if (m_state->enableDiskCache.load(std::memory_order_acquire)) {
            if (coordinator.LoadTier1CacheFromDisk()) {
                spdlog::info(
                    "[CoverageRuntimeService] Loaded {} cached piece record(s) from '{}'",
                    coordinator.GetTier1PieceCount(),
                    PathToUtf8(cachePath));
            } else {
                spdlog::info("[CoverageRuntimeService] Starting fresh Tier-1 cache at '{}'", PathToUtf8(cachePath));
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

    void CoverageRuntimeService::ResetRuntimeForGameTransition(bool flushDiskCache) noexcept {
        try {
            m_state->loadEpoch.fetch_add(1u, std::memory_order_acq_rel);
            std::shared_ptr<WorkerPoolState> poolState;
            {
                std::scoped_lock initLock(m_poolInitMutex);
                poolState = m_poolState;
            }
            if (poolState) {
                std::scoped_lock qlock(poolState->mutex);
                poolState->jobs.clear();
            }
            m_state->coordinator.ClearRuntimeCaches();
            if (flushDiskCache) {
                FlushCachesToDisk();
            }
            spdlog::debug(
                "[CoverageRuntimeService] Save/load transition: cleared runtime caches ({} Tier-1 piece(s) retained).",
                m_state->coordinator.GetTier1PieceCount());
        } catch (const std::exception& e) {
            spdlog::error("[CoverageRuntimeService] Exception during save/load transition: {}", e.what());
        } catch (...) {
            spdlog::error("[CoverageRuntimeService] Unknown exception during save/load transition.");
        }
    }

    void CoverageRuntimeService::OnPreLoadGame() noexcept {
        ResetRuntimeForGameTransition(/*flushDiskCache=*/true);
    }

    void CoverageRuntimeService::OnPostLoadOrNewGame() noexcept {
        ResetRuntimeForGameTransition(/*flushDiskCache=*/false);
    }

    void CoverageRuntimeService::MarkActorDirty(std::uint32_t actorFormID) noexcept {
        // Mark coordinator entry dirty so the debounced settle re-checks equipment, while keeping
        // SkyrimNet's last-known JSON cached (stale-while-revalidate) so off-thread prompts never
        // black out during debounce windows or matching-signature NiNodeUpdate/equip bursts.
        m_state->coordinator.InvalidateActor(actorFormID);
    }

    void CoverageRuntimeService::EraseActorState(std::uint32_t actorFormID) noexcept {
        m_state->coordinator.EraseActor(actorFormID);
        OnSkyrimNetActorErased(actorFormID);
    }

    void CoverageRuntimeService::HandleIneligibleOrExcludedActor(std::uint32_t actorFormID) noexcept {
        m_state->coordinator.EraseActor(actorFormID);
        ClearActorFactions(actorFormID);
        OnSkyrimNetActorErased(actorFormID);
    }

    bool CoverageRuntimeService::TryGetCachedActorCoverage(
        std::uint32_t actorFormID,
        ActorCoverageReport* outReport) const noexcept {
        if (!outReport || actorFormID == 0u || IsShuttingDown()) {
            return false;
        }
        try {
            if (auto cached =
                    m_state->coordinator.TryGetValidActorReport(actorFormID, std::chrono::steady_clock::now());
                cached.has_value()) {
                *outReport = *cached;
                return true;
            }
        } catch (...) {
        }
        return false;
    }

    bool CoverageRuntimeService::GetActorCoverage(std::uint32_t actorFormID, ActorCoverageReport* outReport) noexcept {
        if (!outReport || actorFormID == 0u || IsShuttingDown()) {
            return false;
        }
        if (!IsOnMainThread()) {
            if (TryGetCachedActorCoverage(actorFormID, outReport)) {
                return true;
            }
            InvalidateActor(actorFormID);
            return false;
        }
        try {
            const auto now = std::chrono::steady_clock::now();
            auto& coordinator = m_state->coordinator;
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
            if (!actor || actor->IsDeleted()) {
                coordinator.EraseActor(actorFormID);
                return false;
            }
            if (!IsEligibleHumanoidActor(actor) || IsActorExcluded(actor)) {
                HandleIneligibleOrExcludedActor(actorFormID);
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
                UpdateSkyrimNetActorOutfitState(actorFormID, *matched);
                *outReport = *matched;
                return true;
            }

            const std::string actorName = SafeActorName(actor);
            const std::uint64_t epoch = GetLoadEpoch();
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
            DispatchCommitSideEffects(m_state, epoch, actorFormID, actorName, "sync-query", totalMs, result);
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
        if (actorFormID == 0u || IsShuttingDown()) {
            return;
        }
        try {
            if (IsOnMainThread()) {
                EquipDebounceSink::GetInstance().ScheduleActorUpdate(actorFormID, true);
                return;
            }
            MarkActorDirty(actorFormID);
            const std::uint64_t epoch = GetLoadEpoch();
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([actorFormID, epoch]() {
                    auto& runtime = CoverageRuntimeService::GetInstance();
                    if (runtime.IsShuttingDown() || runtime.GetLoadEpoch() != epoch) {
                        return;
                    }
                    EquipDebounceSink::GetInstance().ScheduleActorUpdate(actorFormID, false);
                });
            }
        } catch (...) {
            MarkActorDirty(actorFormID);
        }
    }

    void CoverageRuntimeService::RegisterCallback(CoverageChangedCallback cb, void* userData) noexcept {
        m_state->coordinator.RegisterCallback(cb, userData);
    }

    bool CoverageRuntimeService::PreviewArmorWarmth(
        std::uint32_t actorFormID,
        std::uint32_t armorFormID,
        ArmorWarmthPreview* outPreview) noexcept {
        if (!outPreview || actorFormID == 0u || armorFormID == 0u || IsShuttingDown() || !IsOnMainThread()) {
            return false;
        }
        try {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
            auto* armor = RE::TESForm::LookupByID<RE::TESObjectARMO>(armorFormID);
            if (!actor || actor->IsDeleted() || !armor || armor->IsShield()) {
                return false;
            }
            if (!IsEligibleHumanoidActor(actor) || IsActorExcluded(actor)) {
                return false;
            }

            // Evaluate strictly the single hovered piece alone (passing std::nullopt instead of
            // nakedTorsoFallback so built-in vanilla/NeverNude underwear on the bare body mesh
            // never inflates standalone warmth of boots, gloves, helmets, cloaks, or jewelry).
            const auto pieceSnap = ExtractActorFormSnapshotForPreview(
                actor,
                armor,
                PreviewArmorMode::StandaloneOnly,
                nullptr);
            if (!pieceSnap.validActor || pieceSnap.wornArmas.empty()) {
                return false;
            }

            auto& coordinator = m_state->coordinator;
            const auto pieceExtracted = FinalizeExtractedEquipment(pieceSnap, m_state->vfsReader, coordinator);
            if (!pieceExtracted.validActor || !pieceExtracted.bodyGrid || pieceExtracted.candidates.empty()) {
                return false;
            }

            const auto pieceResolved = Core::ResolveWornEquipment(
                pieceExtracted.isFemale,
                pieceExtracted.raceFormID,
                pieceExtracted.candidates,
                std::nullopt);

            auto pieceResult = coordinator.EvaluatePreview(
                *pieceExtracted.bodyGrid,
                pieceResolved,
                pieceExtracted.assetDescriptors,
                m_state->vfsReader);

            const bool shuttingDown = IsShuttingDown();
            bool evaluatedAnyColdPieces = !pieceResult.newlyEvaluatedPieces.empty();
            if (evaluatedAnyColdPieces) {
                LogColdEvaluatedPieces(shuttingDown, pieceResult.newlyEvaluatedPieces);
            }

            if (!pieceResult.valid ||
                (pieceResult.report.wornGarmentCount == 0u && pieceResult.report.garmentMask == 0ull)) {
                if (evaluatedAnyColdPieces) {
                    ScheduleIdleCacheMaintenance();
                }
                return false;
            }

            // Optionally synchronize FP_* keywords onto the newly raycasted armor form on main thread
            // so More Informative Console / inventory keyword filters immediately see it too.
            if (IsArmorKeywordsEnabled() && !pieceResult.armorUpdates.empty()) {
                ApplyArmorKeywordsDirectOnMainThread(pieceResult.armorUpdates);
            }

            // Get actor's current outfit warmth (uses Fashion Police's normal cached/sync report).
            ActorCoverageReport currentReport{};
            if (!GetActorCoverage(actorFormID, &currentReport)) {
                if (evaluatedAnyColdPieces) {
                    ScheduleIdleCacheMaintenance();
                }
                return false;
            }
            const float currentWarmth = ComputeOutfitWarmth(currentReport);

            // Simulate equipping (or unequipping if currently worn) the hovered armor piece on the
            // actor's live outfit. All pieces are already warm in Tier-1 RAM cache at this point.
            bool alreadyEquipped = false;
            const auto swapSnap = ExtractActorFormSnapshotForPreview(
                actor,
                armor,
                PreviewArmorMode::SwapToggle,
                &alreadyEquipped);

            float swappedWarmth = currentWarmth;
            if (swapSnap.validActor) {
                const auto swapExtracted = FinalizeExtractedEquipment(swapSnap, m_state->vfsReader, coordinator);
                if (swapExtracted.validActor && swapExtracted.bodyGrid) {
                    const auto swapResolved = Core::ResolveWornEquipment(
                        swapExtracted.isFemale,
                        swapExtracted.raceFormID,
                        swapExtracted.candidates,
                        swapExtracted.nakedTorsoFallback);
                    auto swapResult = coordinator.EvaluatePreview(
                        *swapExtracted.bodyGrid,
                        swapResolved,
                        swapExtracted.assetDescriptors,
                        m_state->vfsReader);
                    if (!swapResult.newlyEvaluatedPieces.empty()) {
                        evaluatedAnyColdPieces = true;
                        LogColdEvaluatedPieces(shuttingDown, swapResult.newlyEvaluatedPieces);
                    }
                    if (swapResult.valid) {
                        swappedWarmth = ComputeOutfitWarmth(swapResult.report);
                    }
                }
            }

            if (evaluatedAnyColdPieces) {
                ScheduleIdleCacheMaintenance();
            }

            *outPreview = ArmorWarmthPreview{
                .standaloneWarmth0to100 = ComputeStandalonePieceWarmth(pieceResult.report),
                .currentOutfitWarmth0to100 = currentWarmth,
                .swappedOutfitWarmth0to100 = swappedWarmth,
                .alreadyEquipped = alreadyEquipped,
                .reserved = {0u, 0u, 0u},
            };
            return true;
        } catch (const std::exception& e) {
            spdlog::error(
                "[CoverageRuntimeService] Exception in PreviewArmorWarmth(actor={:08X}, armor={:08X}): {}",
                actorFormID,
                armorFormID,
                e.what());
            return false;
        } catch (...) {
            spdlog::error(
                "[CoverageRuntimeService] Unknown exception in PreviewArmorWarmth(actor={:08X}, armor={:08X})",
                actorFormID,
                armorFormID);
            return false;
        }
    }

    void CoverageRuntimeService::NotifyActorSettled(std::uint32_t actorFormID) noexcept {
        if (actorFormID == 0u || IsShuttingDown()) {
            return;
        }
        try {
            auto& coordinator = m_state->coordinator;
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
            if (!actor || actor->IsDeleted()) {
                coordinator.EraseActor(actorFormID);
                return;
            }
            if (!IsEligibleHumanoidActor(actor) || IsActorExcluded(actor)) {
                HandleIneligibleOrExcludedActor(actorFormID);
                return;
            }

            const std::uint64_t epoch = GetLoadEpoch();
            const auto ttl = Core::RuntimeCoordinator::SecondsToTtl(
                m_state->actorCacheTtlSeconds.load(std::memory_order_acquire));
            std::string actorName = SafeActorName(actor);

            // Fast zero-I/O main-thread form extraction. If the actor's BodyAnchorGrid or any mesh
            // fingerprint is cold, immediately offload VFS reads, BodyAnchorGrid BVH construction, and
            // piece evaluation to the background worker pool without stalling the Skyrim main thread.
            ExtractedActorFormSnapshot snapshot = ExtractActorFormSnapshot(actor);
            if (!snapshot.validActor) {
                return;
            }

            if (!AreSnapshotAssetsWarm(snapshot, coordinator)) {
                const Core::EvalTicket ticket = coordinator.PrepareAsyncTicket(actorFormID);
                EnqueueAsyncJob(AsyncEvalJob{
                    .actorFormID = actorFormID,
                    .actorName = std::move(actorName),
                    .loadEpoch = epoch,
                    .ticket = ticket,
                    .pendingSnapshot = std::move(snapshot),
                    .ttl = ttl,
                });
                return;
            }

            auto extracted = FinalizeExtractedEquipment(snapshot, m_state->vfsReader, coordinator);
            if (!extracted.validActor || !extracted.bodyGrid) {
                return;
            }

            const auto resolved = Core::ResolveWornEquipment(
                extracted.isFemale,
                extracted.raceFormID,
                extracted.candidates,
                extracted.nakedTorsoFallback);

            const auto now = std::chrono::steady_clock::now();
            if (auto settled = coordinator.TrySettleMatchingSignature(actorFormID, resolved.equipmentSignature, now, ttl);
                settled.has_value()) {
                UpdateSkyrimNetActorOutfitState(actorFormID, settled->report);
                SyncActorFactions(actorFormID, settled->ticket, settled->desiredFactions);
                if (settled->shouldNotify) {
                    coordinator.NotifyListeners(actorFormID, settled->report);
                }
                return;
            }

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
                DispatchCommitSideEffects(m_state, epoch, actorFormID, actorName, "settled-warm", totalMs, result);
                return;
            }

            const Core::EvalTicket ticket = coordinator.PrepareAsyncTicket(actorFormID);
            EnqueueAsyncJob(AsyncEvalJob{
                .actorFormID = actorFormID,
                .actorName = std::move(actorName),
                .loadEpoch = epoch,
                .ticket = ticket,
                .bodyGrid = std::move(extracted.bodyGrid),
                .resolved = resolved,
                .descriptors = std::move(extracted.assetDescriptors),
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
