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

#include "Config.h"
#include "FashionPoliceAPI.h"
#include "WarmthHook.h"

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

    void SetupLogging() {
        auto logDir = SKSE::log::log_directory();
        if (!logDir) {
            return;
        }
        std::filesystem::path logPath = *logDir;
        if (!std::filesystem::is_directory(logPath)) {
            logPath = logPath.parent_path();
        }
        logPath /= "FashionPoliceSurvivalBridge.log";

        std::error_code ec;
        std::filesystem::create_directories(logPath.parent_path(), ec);
        if (ec) {
            return;
        }

        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(), true);
        auto logger = std::make_shared<spdlog::logger>("FashionPoliceSurvivalBridge", std::move(sink));
        logger->set_level(spdlog::level::info);
        logger->flush_on(spdlog::level::warn);
        logger->set_pattern("[%Y-%m-%d %T.%e] [%t] [%l] %v");

        spdlog::set_default_logger(std::move(logger));
        spdlog::flush_every(std::chrono::seconds(3));
    }

    void AcquireFashionPoliceAPI() {
        HMODULE fpModule = ::GetModuleHandleW(L"FashionPolice.dll");
        if (!fpModule) {
            spdlog::warn(
                "[Bridge] FashionPolice.dll is not loaded. Survival warmth bridge will remain inactive (vanilla warmth used).");
            return;
        }

        const auto requestApi = reinterpret_cast<FashionPolice::RequestPluginAPIFn>(
            ::GetProcAddress(fpModule, "RequestPluginAPI"));
        if (!requestApi) {
            spdlog::error("[Bridge] FashionPolice.dll found, but RequestPluginAPI export is missing.");
            return;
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
            return;
        }

        FashionPoliceSurvival::WarmthHook::SetFashionPoliceAPI(apiV1, apiV2);
    }

}  // namespace

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SetupLogging();

    const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
    const auto version = plugin ? plugin->GetVersion() : REL::Version{1, 0, 0, 0};

    spdlog::info("FashionPoliceSurvivalBridge v{} loading...", version.string());
    spdlog::info("  Skyrim v{}", REL::Module::get().version().string());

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
                            logger->set_level(ParseLogLevel(cfg.logLevel));
                        }
                        FashionPoliceSurvival::WarmthHook::SetConfig(cfg);
                        if (cfg.enableNativeWarmthHook || cfg.enableItemCardWarmth) {
                            FashionPoliceSurvival::WarmthHook::Install();
                        } else {
                            spdlog::info("[Bridge] Both native warmth and ItemCard hooks disabled via INI.");
                        }
                        break;
                    }
                    case SKSE::MessagingInterface::kPostPostLoad: {
                        AcquireFashionPoliceAPI();
                        break;
                    }
                    case SKSE::MessagingInterface::kDataLoaded: {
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
}
