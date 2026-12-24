#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

#include "FashionPoliceAPI.h"
#include "fashion_police/core/FashionPoliceCore.h"
#include "plugin/ActorEquipmentExtractor.h"
#include "plugin/VfsStreamReader.h"

namespace FashionPolice {

    class CoverageRuntimeService final : public IFashionPoliceInterfaceV2 {
    public:
        static CoverageRuntimeService& GetInstance() noexcept;

        // IFashionPoliceInterfaceV1
        std::uint32_t GetVersion() const noexcept override;
        bool GetActorCoverage(std::uint32_t actorFormID, ActorCoverageReport* outReport) noexcept override;
        ZoneState GetZoneState(std::uint32_t actorFormID, Zone zone) noexcept override;
        float GetZoneSkinVisibility(std::uint32_t actorFormID, Zone zone) noexcept override;
        float GetZoneContourFidelity(std::uint32_t actorFormID, Zone zone) noexcept override;
        ModestyTier GetModestyTier(std::uint32_t actorFormID) noexcept override;
        std::uint32_t GetSummaryFlags(std::uint32_t actorFormID) noexcept override;
        float GetOverallSkinExposure(std::uint32_t actorFormID) noexcept override;
        float GetOverallContourFidelity(std::uint32_t actorFormID) noexcept override;
        void InvalidateActor(std::uint32_t actorFormID) noexcept override;
        void RegisterCallback(CoverageChangedCallback cb, void* userData) noexcept override;

        // IFashionPoliceInterfaceV2
        bool PreviewArmorWarmth(
            std::uint32_t actorFormID,
            std::uint32_t armorFormID,
            ArmorWarmthPreview* outPreview) noexcept override;

        // SKSE lifecycle hooks
        void LoadConfiguration(const std::filesystem::path& dataRoot);
        void WarnIfEditorIdExclusionsUnavailable() const;
        void InitializeCaches(const std::filesystem::path& dataRoot);
        void FlushCachesToDisk() noexcept;
        void OnPreLoadGame() noexcept;
        void OnPostLoadOrNewGame() noexcept;
        void NotifyActorSettled(std::uint32_t actorFormID) noexcept;

        // Thread-safe read-only cache lookup (zero RE:: calls; safe from external worker threads)
        [[nodiscard]] bool TryGetCachedActorCoverage(
            std::uint32_t actorFormID,
            ActorCoverageReport* outReport) const noexcept;

        // Internal actor state & lifecycle helpers
        void MarkActorDirty(std::uint32_t actorFormID) noexcept;
        void EraseActorState(std::uint32_t actorFormID) noexcept;
        void HandleIneligibleOrExcludedActor(std::uint32_t actorFormID) noexcept;
        [[nodiscard]] bool IsActorExcluded(RE::Actor* actor) const;
        [[nodiscard]] bool IsShuttingDown() const noexcept;
        [[nodiscard]] std::uint64_t GetLoadEpoch() const noexcept;

        struct RuntimeDiagnosticsSnapshot {
            std::filesystem::path dataRoot;
            std::filesystem::path cacheFilePath;
            std::size_t tier1PieceCount = 0;
            std::size_t workerThreadCount = 0;
            std::size_t pendingWorkerJobs = 0;
            bool hasEditorIdExclusionRules = false;
            std::uint64_t loadEpoch = 0;
        };

        // Thread-safe config & ticket helpers
        [[nodiscard]] Core::PluginConfig GetConfigSnapshot() const;
        [[nodiscard]] RuntimeDiagnosticsSnapshot GetDiagnosticsSnapshot() const;
        [[nodiscard]] bool IsActorFactionsEnabled() const noexcept;
        [[nodiscard]] bool IsArmorKeywordsEnabled() const noexcept;
        [[nodiscard]] std::uint32_t GetEquipDebounceMs() const noexcept;
        [[nodiscard]] std::optional<Core::ActorFactionState> TryGetActorFactionStateForTicket(
            std::uint32_t actorFormID,
            Core::EvalTicket ticket) const noexcept;

    private:
        struct AsyncEvalJob {
            std::uint32_t actorFormID = 0;
            bool maintenanceOnly = false;
            std::string actorName;
            std::uint64_t loadEpoch = 0;
            Core::EvalTicket ticket{};
            Core::OpaqueBodyGridPtr bodyGrid;
            Core::ResolvedEquipmentSet resolved{};
            std::vector<Core::PieceAssetDescriptor> descriptors;
            std::optional<ExtractedActorFormSnapshot> pendingSnapshot;
            std::chrono::milliseconds ttl{};
        };

        struct WorkerPoolState {
            std::mutex mutex;
            std::condition_variable cv;
            std::deque<AsyncEvalJob> jobs;
            bool shuttingDown = false;
        };

        struct RuntimeState {
            mutable std::shared_mutex configMutex;
            Core::PluginConfig config{};
            std::filesystem::path dataRoot;
            std::filesystem::path cacheFilePath;
            Core::ActorExclusionMatcher exclusionMatcher;
            std::atomic<bool> enableActorFactions{true};
            std::atomic<bool> enableArmorKeywords{true};
            std::atomic<bool> enableDiskCache{true};
            std::atomic<std::uint32_t> equipDebounceMs{250u};
            std::atomic<float> actorCacheTtlSeconds{30.0f};
            std::atomic<std::uint32_t> workerThreads{2u};
            std::atomic<bool> shuttingDown{false};
            std::atomic<std::uint64_t> loadEpoch{1u};
            SkseVfsStreamReader vfsReader;
            Core::RuntimeCoordinator coordinator;
        };

        CoverageRuntimeService();
        ~CoverageRuntimeService();

        void ResetRuntimeForGameTransition(bool flushDiskCache) noexcept;
        void EnsureWorkerPoolStarted(std::uint32_t threadCount);
        void EnqueueAsyncJob(AsyncEvalJob job);
        void ScheduleIdleCacheMaintenance() noexcept;
        static void DispatchCommitSideEffects(
            const std::shared_ptr<RuntimeState>& runtime,
            std::uint64_t jobLoadEpoch,
            std::uint32_t actorFormID,
            std::string_view actorName,
            std::string_view triggerSource,
            double totalMs,
            Core::EvaluationCommitResult& result);

        std::shared_ptr<RuntimeState> m_state;
        mutable std::mutex m_poolInitMutex;
        std::shared_ptr<WorkerPoolState> m_poolState;
        std::vector<std::thread> m_workers;
    };

}  // namespace FashionPolice
