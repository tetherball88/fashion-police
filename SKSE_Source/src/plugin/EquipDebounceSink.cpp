#include "PCH.h"

#include "plugin/EquipDebounceSink.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "plugin/ActorEquipmentExtractor.h"
#include "plugin/CoverageRuntimeService.h"
#include "plugin/SkyrimNetIntegration.h"

namespace FashionPolice {

    namespace {

        constexpr std::size_t kMaxSettledActorsPerFrame = 6u;

        void DispatchSettledActorsChunk(
            std::vector<std::uint32_t> settled,
            std::size_t startOffset,
            std::uint64_t loadEpoch) {
            if (startOffset >= settled.size()) {
                return;
            }
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([ids = std::move(settled), startOffset, loadEpoch]() mutable {
                    auto& service = CoverageRuntimeService::GetInstance();
                    if (service.IsShuttingDown() || service.GetLoadEpoch() != loadEpoch) {
                        return;
                    }
                    const std::size_t endOffset =
                        std::min<std::size_t>(ids.size(), startOffset + kMaxSettledActorsPerFrame);
                    for (std::size_t i = startOffset; i < endOffset; ++i) {
                        if (service.IsShuttingDown() || service.GetLoadEpoch() != loadEpoch) {
                            return;
                        }
                        service.NotifyActorSettled(ids[i]);
                    }
                    if (endOffset < ids.size()) {
                        DispatchSettledActorsChunk(std::move(ids), endOffset, loadEpoch);
                    }
                });
                return;
            }
            auto& service = CoverageRuntimeService::GetInstance();
            if (service.IsShuttingDown() || service.GetLoadEpoch() != loadEpoch) {
                return;
            }
            for (std::size_t i = startOffset; i < settled.size(); ++i) {
                service.NotifyActorSettled(settled[i]);
            }
        }

        void DispatchSettledActors(std::vector<std::uint32_t> settled) {
            if (settled.empty()) {
                return;
            }
            auto& service = CoverageRuntimeService::GetInstance();
            if (service.IsShuttingDown()) {
                return;
            }
            DispatchSettledActorsChunk(std::move(settled), 0u, service.GetLoadEpoch());
        }

    }  // namespace

    EquipDebounceSink& EquipDebounceSink::GetInstance() noexcept {
        static EquipDebounceSink instance;
        return instance;
    }

    EquipDebounceSink::~EquipDebounceSink() {
        std::shared_ptr<SweepState> state;
        std::thread thread;
        {
            std::scoped_lock lock(m_initMutex);
            state = m_sweepState;
            thread = std::move(m_sweepThread);
        }
        if (state) {
            {
                std::scoped_lock cvLock(state->cvMutex);
                state->shuttingDown = true;
            }
            state->cv.notify_all();
        }
        // Detach instead of join() so DLL_PROCESS_DETACH never deadlocks on loader lock.
        if (thread.joinable()) {
            thread.detach();
        }
    }

    std::shared_ptr<EquipDebounceSink::SweepState> EquipDebounceSink::EnsureSweepThreadStarted() {
        std::scoped_lock lock(m_initMutex);
        if (!m_sweepState) {
            m_sweepState = std::make_shared<SweepState>();
        }
        if (m_sweepThread.joinable()) {
            return m_sweepState;
        }
        auto state = m_sweepState;
        m_sweepThread = std::thread([state]() {
            while (true) {
                std::uint64_t seenGen = 0;
                {
                    std::unique_lock cvLock(state->cvMutex);
                    seenGen = state->generation;
                    if (state->shuttingDown) {
                        return;
                    }
                }

                const auto nextDeadline = state->debounceQueue.NextDeadline();
                if (!nextDeadline.has_value()) {
                    std::unique_lock cvLock(state->cvMutex);
                    state->cv.wait(cvLock, [&] {
                        return state->shuttingDown || state->generation != seenGen;
                    });
                    if (state->shuttingDown) {
                        return;
                    }
                    continue;
                }

                const auto now = std::chrono::steady_clock::now();
                if (now < *nextDeadline) {
                    std::unique_lock cvLock(state->cvMutex);
                    state->cv.wait_until(cvLock, *nextDeadline, [&] {
                        return state->shuttingDown || state->generation != seenGen;
                    });
                    if (state->shuttingDown) {
                        return;
                    }
                    continue;
                }

                {
                    std::scoped_lock cvLock(state->cvMutex);
                    if (state->shuttingDown) {
                        return;
                    }
                }

                auto settled = state->debounceQueue.CollectSettledActors(std::chrono::steady_clock::now());
                if (!settled.empty()) {
                    try {
                        DispatchSettledActors(std::move(settled));
                    } catch (const std::exception& e) {
                        if (!CoverageRuntimeService::GetInstance().IsShuttingDown()) {
                            spdlog::error("[EquipDebounceSink] Exception dispatching settled actors: {}", e.what());
                        }
                    } catch (...) {
                        if (!CoverageRuntimeService::GetInstance().IsShuttingDown()) {
                            spdlog::error("[EquipDebounceSink] Unknown exception dispatching settled actors.");
                        }
                    }
                }
            }
        });
        return m_sweepState;
    }

    void EquipDebounceSink::Register() {
        if (m_registered) {
            return;
        }
        (void)EnsureSweepThreadStarted();
        if (auto* scriptEvents = RE::ScriptEventSourceHolder::GetSingleton()) {
            scriptEvents->AddEventSink<RE::TESEquipEvent>(this);
            scriptEvents->AddEventSink<RE::TESObjectLoadedEvent>(this);
        }
        if (auto* niNodeEvents = SKSE::GetNiNodeUpdateEventSource()) {
            niNodeEvents->AddEventSink(this);
        }
        m_registered = true;
        spdlog::info(
            "[EquipDebounceSink] Registered TESEquipEvent, TESObjectLoadedEvent, and NiNodeUpdateEvent sinks.");
    }

    void EquipDebounceSink::ScheduleActorUpdate(std::uint32_t actorFormID, bool invalidateImmediately) {
        if (actorFormID == 0u) {
            return;
        }
        auto state = EnsureSweepThreadStarted();
        if (!state) {
            return;
        }

        auto& service = CoverageRuntimeService::GetInstance();
        if (invalidateImmediately) {
            service.MarkActorDirty(actorFormID);
        }

        auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
        if (!actor || actor->IsDeleted()) {
            service.EraseActorState(actorFormID);
            return;
        }
        if (!IsEligibleHumanoidActor(actor) || service.IsActorExcluded(actor)) {
            service.HandleIneligibleOrExcludedActor(actorFormID);
            return;
        }

        const auto debounceMs = service.GetEquipDebounceMs();
        state->debounceQueue.RecordEvent(
            actorFormID,
            std::chrono::steady_clock::now(),
            std::chrono::milliseconds(debounceMs));
        {
            std::scoped_lock cvLock(state->cvMutex);
            ++state->generation;
        }
        state->cv.notify_one();
    }

    void EquipDebounceSink::ClearPending() {
        std::shared_ptr<SweepState> state;
        {
            std::scoped_lock lock(m_initMutex);
            state = m_sweepState;
        }
        if (!state) {
            return;
        }
        state->debounceQueue.Clear();
        {
            std::scoped_lock cvLock(state->cvMutex);
            ++state->generation;
        }
        state->cv.notify_one();
    }

    void EquipDebounceSink::ScheduleLoadedHighActors() {
        std::size_t count = 0;
        if (auto* player = RE::PlayerCharacter::GetSingleton();
            player && player->Is3DLoaded()) {
            ScheduleActorUpdate(player->GetFormID(), false);
            if (IsEligibleHumanoidActor(player)) {
                ++count;
            }
        }
        if (const auto* processLists = RE::ProcessLists::GetSingleton()) {
            for (const auto& handle : processLists->highActorHandles) {
                if (const auto actorPtr = handle.get();
                    actorPtr &&
                    !actorPtr->IsPlayerRef() &&
                    actorPtr->Is3DLoaded()) {
                    ScheduleActorUpdate(actorPtr->GetFormID(), false);
                    if (IsEligibleHumanoidActor(actorPtr.get())) {
                        ++count;
                    }
                }
            }
        }
        spdlog::debug("[EquipDebounceSink] Scheduled post-load pre-warm for {} loaded actor(s).", count);
    }

    RE::BSEventNotifyControl EquipDebounceSink::ProcessEvent(
        const RE::TESEquipEvent* event,
        RE::BSTEventSource<RE::TESEquipEvent>*) {
        if (!event || !event->actor) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (const auto* form = RE::TESForm::LookupByID(event->baseObject); !form || !form->IsArmor()) {
            return RE::BSEventNotifyControl::kContinue;
        }
        ScheduleActorUpdate(event->actor->GetFormID(), true);
        return RE::BSEventNotifyControl::kContinue;
    }

    RE::BSEventNotifyControl EquipDebounceSink::ProcessEvent(
        const RE::TESObjectLoadedEvent* event,
        RE::BSTEventSource<RE::TESObjectLoadedEvent>*) {
        if (!event || event->formID == 0u) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (!event->loaded) {
            if (event->formID != 0x14u &&
                RE::TESForm::LookupByID<RE::Actor>(event->formID) != nullptr) {
                OnSkyrimNetActorUnloaded(event->formID);
            }
            return RE::BSEventNotifyControl::kContinue;
        }
        if (const auto* actor = RE::TESForm::LookupByID<RE::Actor>(event->formID)) {
            ScheduleActorUpdate(actor->GetFormID(), false);
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    RE::BSEventNotifyControl EquipDebounceSink::ProcessEvent(
        const SKSE::NiNodeUpdateEvent* event,
        RE::BSTEventSource<SKSE::NiNodeUpdateEvent>*) {
        if (!event || !event->reference) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (const auto* actor = event->reference->As<RE::Actor>()) {
            ScheduleActorUpdate(actor->GetFormID(), false);
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    bool EquipDebounceSink::IsRegistered() const noexcept {
        std::scoped_lock lock(m_initMutex);
        return m_registered;
    }

    std::size_t EquipDebounceSink::GetPendingActorCount() const noexcept {
        std::shared_ptr<SweepState> state;
        {
            std::scoped_lock lock(m_initMutex);
            state = m_sweepState;
        }
        return state ? state->debounceQueue.PendingCount() : 0u;
    }

}  // namespace FashionPolice
