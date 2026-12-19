#include "PCH.h"

#include "plugin/EquipDebounceSink.h"

#include <chrono>
#include <exception>
#include <vector>

#include <spdlog/spdlog.h>

#include "plugin/ActorEquipmentExtractor.h"
#include "plugin/CoverageRuntimeService.h"

namespace FashionPolice {

    namespace {

        void DispatchSettledActors(std::vector<std::uint32_t> settled) {
            if (settled.empty()) {
                return;
            }
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([ids = std::move(settled)]() {
                    auto& service = CoverageRuntimeService::GetInstance();
                    for (const std::uint32_t id : ids) {
                        service.NotifyActorSettled(id);
                    }
                });
                return;
            }
            auto& service = CoverageRuntimeService::GetInstance();
            for (const std::uint32_t id : settled) {
                service.NotifyActorSettled(id);
            }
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

    void EquipDebounceSink::EnsureSweepThreadStarted() {
        std::scoped_lock lock(m_initMutex);
        if (m_sweepThread.joinable()) {
            return;
        }
        if (!m_sweepState) {
            m_sweepState = std::make_shared<SweepState>();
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

                auto settled = state->debounceQueue.CollectSettledActors(std::chrono::steady_clock::now());
                if (!settled.empty()) {
                    try {
                        DispatchSettledActors(std::move(settled));
                    } catch (const std::exception& e) {
                        spdlog::error("[EquipDebounceSink] Exception dispatching settled actors: {}", e.what());
                    } catch (...) {
                        spdlog::error("[EquipDebounceSink] Unknown exception dispatching settled actors.");
                    }
                }
            }
        });
    }

    void EquipDebounceSink::Register() {
        if (m_registered) {
            return;
        }
        EnsureSweepThreadStarted();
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

    void EquipDebounceSink::ScheduleActorUpdate(std::uint32_t actorFormID) {
        if (actorFormID == 0u) {
            return;
        }
        EnsureSweepThreadStarted();

        auto& service = CoverageRuntimeService::GetInstance();
        service.InvalidateActor(actorFormID);

        const auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorFormID);
        if (!actor || !IsEligibleHumanoidActor(actor)) {
            return;
        }

        std::shared_ptr<SweepState> state;
        {
            std::scoped_lock lock(m_initMutex);
            state = m_sweepState;
        }
        if (!state) {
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
        if (const auto* player = RE::PlayerCharacter::GetSingleton();
            player && player->Is3DLoaded() && IsEligibleHumanoidActor(player)) {
            ScheduleActorUpdate(player->GetFormID());
            ++count;
        }
        if (const auto* processLists = RE::ProcessLists::GetSingleton()) {
            for (const auto& handle : processLists->highActorHandles) {
                if (const auto actorPtr = handle.get();
                    actorPtr &&
                    !actorPtr->IsPlayerRef() &&
                    actorPtr->Is3DLoaded() &&
                    IsEligibleHumanoidActor(actorPtr.get())) {
                    ScheduleActorUpdate(actorPtr->GetFormID());
                    ++count;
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
        ScheduleActorUpdate(event->actor->GetFormID());
        return RE::BSEventNotifyControl::kContinue;
    }

    RE::BSEventNotifyControl EquipDebounceSink::ProcessEvent(
        const RE::TESObjectLoadedEvent* event,
        RE::BSTEventSource<RE::TESObjectLoadedEvent>*) {
        if (!event || !event->loaded || event->formID == 0u) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (const auto* actor = RE::TESForm::LookupByID<RE::Actor>(event->formID)) {
            ScheduleActorUpdate(actor->GetFormID());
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
            ScheduleActorUpdate(actor->GetFormID());
        }
        return RE::BSEventNotifyControl::kContinue;
    }

}  // namespace FashionPolice
