#include "PCH.h"

#include <Windows.h>
#include <chrono>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include "FashionPoliceAPI.h"
#include "plugin/CoverageRuntimeService.h"
#include "plugin/EquipDebounceSink.h"
#include "plugin/FormSyncService.h"
#include "plugin/PapyrusBindings.h"
#include "plugin/SkyrimNetIntegration.h"

namespace {

    std::filesystem::path QueryModulePath(HMODULE module) {
        std::wstring buf(MAX_PATH, L'\0');
        while (true) {
            const DWORD len = ::GetModuleFileNameW(module, buf.data(), static_cast<DWORD>(buf.size()));
            if (len == 0u) {
                return {};
            }
            if (len < buf.size() - 1u) {
                buf.resize(len);
                return std::filesystem::path(std::move(buf));
            }
            if (buf.size() >= 32768u) {
                return {};
            }
            buf.resize(buf.size() * 2u, L'\0');
        }
    }

    std::filesystem::path GetDataRoot() {
        // Resolve SkyrimSE.exe / SkyrimVR.exe directory + "\Data" first so Mod Organizer 2 USVFS
        // virtualized INI overrides and overwrite\ disk cache routing work transparently, with
        // dynamic buffer growth supporting deep paths (> MAX_PATH).
        if (const auto exePath = QueryModulePath(nullptr); !exePath.empty()) {
            const auto exeData = exePath.parent_path() / L"Data";
            std::error_code ec;
            if (std::filesystem::is_directory(exeData, ec)) {
                return exeData;
            }
        }

        HMODULE hSelf = nullptr;
        ::GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&GetDataRoot),
            &hSelf);
        if (const auto dllPath = QueryModulePath(hSelf); !dllPath.empty()) {
            return dllPath.parent_path().parent_path().parent_path();
        }
        return std::filesystem::path(L"Data");
    }

    spdlog::level::level_enum ParseSpdlogLevel(std::string_view levelStr) noexcept {
        if (levelStr == "trace") {
            return spdlog::level::trace;
        }
        if (levelStr == "debug") {
            return spdlog::level::debug;
        }
        if (levelStr == "warn") {
            return spdlog::level::warn;
        }
        if (levelStr == "error") {
            return spdlog::level::err;
        }
        if (levelStr == "critical") {
            return spdlog::level::critical;
        }
        if (levelStr == "off") {
            return spdlog::level::off;
        }
        return spdlog::level::info;
    }

    void ApplyConfiguredLogLevel(std::string_view levelStr) noexcept {
        if (auto logger = spdlog::default_logger()) {
            const auto lvl = ParseSpdlogLevel(levelStr);
            logger->set_level(lvl);
            logger->flush_on(spdlog::level::warn);
        }
    }

    void SetupLogging() {
        auto logDir = SKSE::log::log_directory();
        if (!logDir) {
            if (auto* console = RE::ConsoleLog::GetSingleton()) {
                console->Print("FashionPolice: log directory unavailable");
            }
            return;
        }

        std::filesystem::path logPath = *logDir;
        if (!std::filesystem::is_directory(logPath)) {
            logPath = logPath.parent_path();
        }
        logPath /= "FashionPolice.log";

        std::error_code ec;
        std::filesystem::create_directories(logPath.parent_path(), ec);
        if (ec) {
            return;
        }

        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(), true);
        auto logger = std::make_shared<spdlog::logger>("FashionPolice", std::move(sink));
        logger->set_level(spdlog::level::info);
        logger->flush_on(spdlog::level::warn);
        logger->set_pattern("[%Y-%m-%d %T.%e] [%t] [%l] [%s:%#] %v");

        spdlog::set_default_logger(std::move(logger));
        spdlog::flush_every(std::chrono::seconds(3));
    }

}  // namespace

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SetupLogging();
    FashionPolice::InitMainThreadId();

    const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
    const auto version = plugin ? plugin->GetVersion() : REL::Version{0, 1, 0, 0};

    SKSE::log::info("FashionPolice v{} plugin loading...", version);
    SKSE::log::info("  Skyrim v{}", REL::Module::get().version().string());

    SKSE::Init(skse, false);

    if (const auto* papyrus = SKSE::GetPapyrusInterface()) {
        papyrus->Register(FashionPolice::RegisterPapyrusFunctions);
    }

    if (const auto* messaging = SKSE::GetMessagingInterface()) {
        if (!messaging->RegisterListener([](SKSE::MessagingInterface::Message* message) {
                if (!message) {
                    return;
                }
                try {
                    switch (message->type) {
                        case SKSE::MessagingInterface::kPostLoad: {
                            auto& runtime = FashionPolice::CoverageRuntimeService::GetInstance();
                            runtime.LoadConfiguration(GetDataRoot());
                            ApplyConfiguredLogLevel(runtime.GetConfigSnapshot().logLevel);
                            break;
                        }

                        case SKSE::MessagingInterface::kDataLoaded: {
                            FashionPolice::InitMainThreadId();
                            const auto dataRoot = GetDataRoot();
                            auto& runtime = FashionPolice::CoverageRuntimeService::GetInstance();
                            runtime.LoadConfiguration(dataRoot);
                            ApplyConfiguredLogLevel(runtime.GetConfigSnapshot().logLevel);
                            runtime.WarnIfEditorIdExclusionsUnavailable();
                            runtime.InitializeCaches(dataRoot);
                            FashionPolice::EquipDebounceSink::GetInstance().Register();
                            FashionPolice::ResolvePluginForms();
                            FashionPolice::InitializeSkyrimNetIntegration();
                            break;
                        }

                        case SKSE::MessagingInterface::kSaveGame:
                            FashionPolice::CoverageRuntimeService::GetInstance().FlushCachesToDisk();
                            break;

                        case SKSE::MessagingInterface::kPreLoadGame:
                            FashionPolice::EquipDebounceSink::GetInstance().ClearPending();
                            FashionPolice::OnSkyrimNetGameTransition();
                            FashionPolice::CoverageRuntimeService::GetInstance().OnPreLoadGame();
                            break;

                        case SKSE::MessagingInterface::kPostLoadGame:
                        case SKSE::MessagingInterface::kNewGame:
                            FashionPolice::EquipDebounceSink::GetInstance().ClearPending();
                            FashionPolice::OnSkyrimNetGameTransition();
                            FashionPolice::CoverageRuntimeService::GetInstance().OnPostLoadOrNewGame();
                            FashionPolice::EquipDebounceSink::GetInstance().ScheduleLoadedHighActors();
                            break;

                        default:
                            break;
                    }
                } catch (const std::exception& e) {
                    SKSE::log::error("Unhandled exception in SKSE message listener: {}", e.what());
                } catch (...) {
                    SKSE::log::error("Unknown unhandled exception in SKSE message listener.");
                }
            })) {
            SKSE::log::critical("Failed to register messaging listener.");
            return false;
        }
    } else {
        SKSE::log::critical("Messaging interface unavailable.");
        return false;
    }

    return true;
}

extern "C" __declspec(dllexport) FashionPolice::IFashionPoliceInterfaceV1* RequestPluginAPI(
    std::uint32_t apiVersion) {
    if (apiVersion != FashionPolice::kAPIVersion && apiVersion != FashionPolice::kAPIVersionV2) {
        return nullptr;
    }
    return &FashionPolice::CoverageRuntimeService::GetInstance();
}
