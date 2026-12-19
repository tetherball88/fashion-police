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
#include "plugin/VfsStreamReader.h"

namespace FashionPolice {

    class CoverageRuntimeService final : public IFashionPoliceInterfaceV1 {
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

        // SKSE lifecycle hooks
        void LoadConfiguration(const std::filesystem::path& dataRoot);
        void InitializeCaches(const std::filesystem::path& dataRoot);
        void FlushCachesToDisk() noexcept;
        void OnGameSaveOrLoad() noexcept;
        void NotifyActorSettled(std::uint32_t actorFormID) noexcept;

        // Thread-safe config & ticket helpers
        [[nodiscard]] Core::PluginConfig GetConfigSnapshot() const;
        [[nodiscard]] bool IsActorFactionsEnabled() const noexcept;
        [[nodiscard]] bool IsArmorKeywordsEnabled() const noexcept;
        [[nodiscard]] std::uint32_t GetEquipDebounceMs() const noexcept;
        [[nodiscard]] std::optional<Core::ActorFactionState> TryGetActorFactionStateForTicket(
            std::uint32_t actorFormID,
            Core::EvalTicket ticket) const noexcept;

    private:
        struct AsyncEvalJob {
            std::uint32_t actorFormID = 0;
            std::string actorName;
            Core::EvalTicket ticket{};
            Core::OpaqueBodyGridPtr bodyGrid;
            Core::ResolvedEquipmentSet resolved{};
            std::vector<Core::PieceAssetDescriptor> descriptors;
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
            Core::ActorExclusionMatcher exclusionMatcher;
            std::atomic<bool> enableActorFactions{true};
            std::atomic<bool> enableArmorKeywords{true};
            std::atomic<bool> enableDiskCache{true};
            std::atomic<std::uint32_t> equipDebounceMs{250u};
            std::atomic<float> actorCacheTtlSeconds{30.0f};
            std::atomic<std::uint32_t> workerThreads{2u};
            SkseVfsStreamReader vfsReader;
            Core::RuntimeCoordinator coordinator;
        };

        CoverageRuntimeService();
        ~CoverageRuntimeService();

        [[nodiscard]] bool IsActorExcluded(RE::Actor* actor) const;
        void EnsureWorkerPoolStarted(std::uint32_t threadCount);
        void EnqueueAsyncJob(AsyncEvalJob job);

        std::shared_ptr<RuntimeState> m_state;
        std::mutex m_poolInitMutex;
        std::shared_ptr<WorkerPoolState> m_poolState;
        std::vector<std::thread> m_workers;
    };

}  // namespace FashionPolice
