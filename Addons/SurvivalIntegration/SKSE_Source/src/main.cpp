#include "PCH.h"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include <spdlog/sinks/base_sink.h>
#include <spdlog/spdlog.h>

#include "Config.h"
#include "FashionPoliceAPI.h"
#include "WarmthHook.h"

namespace {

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

    std::atomic<bool> g_hasFashionPoliceApi{false};
    std::atomic<bool> g_wantHooksInstalled{true};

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

    spdlog::level::level_enum ParseLogLevel(std::string_view levelStr) noexcept {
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
            logPath /= L"FashionPoliceSurvivalBridge.log";

            std::filesystem::create_directories(logPath.parent_path(), ec);
            if (ec) {
                return;
            }

            auto sink = std::make_shared<WideFileSinkMt>(logPath);
            if (!sink->IsOpen()) {
                return;
            }
            auto logger = std::make_shared<spdlog::logger>("FashionPoliceSurvivalBridge", std::move(sink));
            logger->set_level(spdlog::level::info);
            // Flush synchronously on info+ rather than spawning spdlog::flush_every's periodic_worker
            // thread, which deadlocks on join() under the Windows loader lock during DLL_PROCESS_DETACH.
            logger->flush_on(spdlog::level::info);
            logger->set_pattern("[%Y-%m-%d %T.%e] [%t] [%l] %v");

            spdlog::set_default_logger(std::move(logger));
        } catch (...) {
        }
    }

    bool AcquireFashionPoliceAPI() {
        HMODULE fpModule = ::GetModuleHandleW(L"FashionPolice.dll");
        if (!fpModule) {
            spdlog::warn(
                "[Bridge] FashionPolice.dll is not loaded. Survival warmth bridge will remain inactive (vanilla warmth used).");
            return false;
        }

        const auto requestApi = reinterpret_cast<FashionPolice::RequestPluginAPIFn>(
            ::GetProcAddress(fpModule, "RequestPluginAPI"));
        if (!requestApi) {
            spdlog::error("[Bridge] FashionPolice.dll found, but RequestPluginAPI export is missing.");
            return false;
        }

        FashionPolice::IFashionPoliceInterfaceV2* apiV2 = nullptr;
        FashionPolice::IFashionPoliceInterfaceV1* apiV1 = nullptr;

        if (auto* rawV2 = requestApi(FashionPolice::kAPIVersionV2)) {
            apiV2 = static_cast<FashionPolice::IFashionPoliceInterfaceV2*>(rawV2);
            apiV1 = apiV2;
            spdlog::info(
                "[Bridge] Connected to FashionPolice.dll API v{} (ItemCard lazy preview enabled).",
                FashionPolice::kAPIVersionV2);
        } else if (auto* rawV1 = requestApi(FashionPolice::kAPIVersion)) {
            apiV1 = rawV1;
            spdlog::warn(
                "[Bridge] Connected to FashionPolice.dll API v{} (update FashionPolice.dll for ItemCard lazy warmth preview).",
                FashionPolice::kAPIVersion);
        } else {
            spdlog::error(
                "[Bridge] RequestPluginAPI(v{}/v{}) returned nullptr.",
                FashionPolice::kAPIVersionV2,
                FashionPolice::kAPIVersion);
            return false;
        }

        FashionPoliceSurvival::WarmthHook::SetFashionPoliceAPI(apiV1, apiV2);
        return true;
    }

}  // namespace

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    try {
        SetupLogging();

        const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
        const auto version = plugin ? plugin->GetVersion() : REL::Version{1, 0, 0, 0};

        spdlog::info("FashionPoliceSurvivalBridge v{} loading...", version.string());
        spdlog::info("  Skyrim v{}", REL::Module::get().version().string());

        if (REL::Module::IsVR()) {
            spdlog::info(
                "[Bridge] Skyrim VR detected: native SE/AE Actor::GetWarmthRating and ItemCard hooks skipped "
                "(use Papyrus FOMOD overrides for SunHelm VR / Frostfall / Frostbite / Hypothermia Plus).");
            return true;
        }

        SKSE::Init(skse, false);

        if (const auto* messaging = SKSE::GetMessagingInterface()) {
            messaging->RegisterListener([](SKSE::MessagingInterface::Message* message) {
                if (!message) {
                    return;
                }
                try {
                    switch (message->type) {
                        case SKSE::MessagingInterface::kPostLoad: {
                            const auto cfg = FashionPoliceSurvival::LoadBridgeConfig(GetDataRoot());
                            if (auto logger = spdlog::default_logger()) {
                                const auto lvl = ParseLogLevel(cfg.logLevel);
                                logger->set_level(lvl);
                                logger->flush_on((std::max)(lvl, spdlog::level::info));
                            }
                            FashionPoliceSurvival::WarmthHook::SetConfig(cfg);
                            g_wantHooksInstalled.store(
                                cfg.enableNativeWarmthHook || cfg.enableItemCardWarmth,
                                std::memory_order_release);
                            if (!g_wantHooksInstalled.load(std::memory_order_acquire)) {
                                spdlog::info("[Bridge] Both native warmth and ItemCard hooks disabled via INI.");
                            }
                            break;
                        }
                        case SKSE::MessagingInterface::kPostPostLoad: {
                            g_hasFashionPoliceApi.store(AcquireFashionPoliceAPI(), std::memory_order_release);
                            break;
                        }
                        case SKSE::MessagingInterface::kDataLoaded: {
                            // Install hooks at kDataLoaded (only after FashionPolice.dll API is acquired
                            // and after other plugins finish kPostLoad/kPostPostLoad vtable patching so
                            // WarmthCalcFuncVisitHook sits outermost in VTABLE___WarmthCalcFunc).
                            if (g_hasFashionPoliceApi.load(std::memory_order_acquire) &&
                                g_wantHooksInstalled.load(std::memory_order_acquire)) {
                                FashionPoliceSurvival::WarmthHook::Install();
                            }
                            FashionPoliceSurvival::WarmthHook::OnDataLoaded();
                            break;
                        }
                        default:
                            break;
                    }
                } catch (const std::exception& e) {
                    spdlog::error("[Bridge] Unhandled exception in SKSE message handler: {}", e.what());
                } catch (...) {
                    spdlog::error("[Bridge] Unknown exception in SKSE message handler.");
                }
            });
        } else {
            spdlog::error("[Bridge] SKSE MessagingInterface unavailable.");
        }

        return true;
    } catch (...) {
        return false;
    }
}
