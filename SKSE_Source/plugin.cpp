#include "PCH.h"

#include <Windows.h>
#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include <spdlog/sinks/base_sink.h>
#include <spdlog/spdlog.h>

#include "FashionPoliceAPI.h"
#include "plugin/CoverageRuntimeService.h"
#include "plugin/DebugBundleWriter.h"
#include "plugin/DebugConsoleCommand.h"
#include "plugin/EquipDebounceSink.h"
#include "plugin/FormSyncService.h"
#include "plugin/PapyrusBindings.h"
#include "plugin/SkyrimNetIntegration.h"

namespace {

    // Wide-path file sink using std::ofstream(const std::filesystem::path&) (_wfopen on MSVC)
    // so non-ACP Unicode Windows Documents folders never throw std::system_error via path::string().
    class WideFileSinkMt final : public spdlog::sinks::base_sink<std::mutex> {
    public:
        explicit WideFileSinkMt(const std::filesystem::path& filePath)
            : m_stream(filePath, std::ios::out | std::ios::trunc | std::ios::binary) {}

        [[nodiscard]] bool IsOpen() const noexcept {
            return m_stream.is_open();
        }

    protected:
        void sink_it_(const spdlog::details::log_msg& msg) override {
            if (!m_stream.is_open()) {
                return;
            }
            spdlog::memory_buf_t formatted;
            base_sink<std::mutex>::formatter_->format(msg, formatted);
            m_stream.write(formatted.data(), static_cast<std::streamsize>(formatted.size()));
        }

        void flush_() override {
            if (m_stream.is_open()) {
                m_stream.flush();
            }
        }

    private:
        std::ofstream m_stream;
    };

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
            logger->flush_on((std::max)(lvl, spdlog::level::info));
        }
    }

    void SetupLogging() noexcept {
        try {
            auto logDir = SKSE::log::log_directory();
            if (!logDir) {
                return;
            }

            std::error_code ec;
            std::filesystem::path logPath = *logDir;
            if (!std::filesystem::is_directory(logPath, ec)) {
                logPath = logPath.parent_path();
            }
            logPath /= L"FashionPolice.log";

            std::filesystem::create_directories(logPath.parent_path(), ec);
            if (ec) {
                return;
            }

            auto sink = std::make_shared<WideFileSinkMt>(logPath);
            if (!sink->IsOpen()) {
                return;
            }
            auto logger = std::make_shared<spdlog::logger>("FashionPolice", std::move(sink));
            logger->set_level(spdlog::level::info);
            // Flush synchronously on info+ instead of spawning spdlog::flush_every's periodic_worker
            // thread, which calls std::thread::join() inside static destructors under DLL_PROCESS_DETACH.
            logger->flush_on(spdlog::level::info);
            logger->set_pattern("[%Y-%m-%d %T.%e] [%t] [%l] [%s:%#] %v");

            spdlog::set_default_logger(std::move(logger));
        } catch (...) {
        }
    }

}  // namespace

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    try {
        SetupLogging();
        FashionPolice::InitMainThreadId();

        const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
        const auto version = plugin ? plugin->GetVersion() : REL::Version{0, 1, 0, 0};

        SKSE::log::info("FashionPolice v{} plugin loading...", version);
        SKSE::log::info("  Skyrim v{}", REL::Module::get().version().string());

        SKSE::Init(skse, false);
        FashionPolice::CaptureSkseLoadInfo(skse);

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
                                // Do NOT call InitMainThreadId() here: Skyrim AE/SE dispatches kDataLoaded on the
                                // background data-loader thread, whereas SKSEPluginLoad runs on the real main thread.
                                const auto dataRoot = GetDataRoot();
                                auto& runtime = FashionPolice::CoverageRuntimeService::GetInstance();
                                runtime.LoadConfiguration(dataRoot);
                                ApplyConfiguredLogLevel(runtime.GetConfigSnapshot().logLevel);
                                runtime.WarnIfEditorIdExclusionsUnavailable();
                                runtime.InitializeCaches(dataRoot);
                                FashionPolice::EquipDebounceSink::GetInstance().Register();
                                FashionPolice::ResolvePluginForms();
                                FashionPolice::PatchVanillaNakedComments();
                                FashionPolice::InitializeSkyrimNetIntegration();
                                (void)FashionPolice::RegisterDebugConsoleCommand();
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
    } catch (...) {
        return false;
    }
}

extern "C" __declspec(dllexport) FashionPolice::IFashionPoliceInterfaceV1* RequestPluginAPI(
    std::uint32_t apiVersion) {
    if (apiVersion != FashionPolice::kAPIVersion && apiVersion != FashionPolice::kAPIVersionV2) {
        return nullptr;
    }
    return &FashionPolice::CoverageRuntimeService::GetInstance();
}
