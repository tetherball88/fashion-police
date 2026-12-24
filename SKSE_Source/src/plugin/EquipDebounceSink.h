#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#include "fashion_police/core/FashionPoliceCore.h"

namespace FashionPolice {

    class EquipDebounceSink final :
        public RE::BSTEventSink<RE::TESEquipEvent>,
        public RE::BSTEventSink<RE::TESObjectLoadedEvent>,
        public RE::BSTEventSink<SKSE::NiNodeUpdateEvent> {
    public:
        static EquipDebounceSink& GetInstance() noexcept;

        void Register();
        void ScheduleActorUpdate(std::uint32_t actorFormID, bool invalidateImmediately = true);
        void ClearPending();
        void ScheduleLoadedHighActors();

        [[nodiscard]] bool IsRegistered() const noexcept;
        [[nodiscard]] std::size_t GetPendingActorCount() const noexcept;

        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESEquipEvent* event,
            RE::BSTEventSource<RE::TESEquipEvent>* source) override;

        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESObjectLoadedEvent* event,
            RE::BSTEventSource<RE::TESObjectLoadedEvent>* source) override;

        RE::BSEventNotifyControl ProcessEvent(
            const SKSE::NiNodeUpdateEvent* event,
            RE::BSTEventSource<SKSE::NiNodeUpdateEvent>* source) override;

    private:
        struct SweepState {
            Core::DebounceQueue debounceQueue;
            std::mutex cvMutex;
            std::condition_variable cv;
            std::uint64_t generation = 0;
            bool shuttingDown = false;
        };

        EquipDebounceSink() = default;
        ~EquipDebounceSink() override;

        std::shared_ptr<SweepState> EnsureSweepThreadStarted();

        mutable std::mutex m_initMutex;
        std::shared_ptr<SweepState> m_sweepState;
        std::thread m_sweepThread;
        bool m_registered = false;
    };

}  // namespace FashionPolice
