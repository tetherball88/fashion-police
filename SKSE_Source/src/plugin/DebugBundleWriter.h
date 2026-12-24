#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace FashionPolice {

    struct CapturedSkseLoadInfo {
        std::uint32_t skseVersion = 0;
        std::string runtimeVersion;
        std::vector<std::pair<std::string, std::string>> sksePluginVersions;
    };

    struct LoadedModuleProbe {
        bool loaded = false;
        std::string version;
        std::string path;
    };

    struct GeneratedBundleEntry {
        std::string archivePath;
        std::string content;
    };

    struct DiskBundleEntrySpec {
        std::string archivePath;
        std::filesystem::path sourcePath;
        std::uint64_t maxTailBytes = 0;  // 0 = full file
        bool coreLog = false;
    };

    struct DebugBundleRequest {
        std::string userNote;
        std::filesystem::path dataRoot;
        std::vector<GeneratedBundleEntry> generatedEntries;
        std::vector<DiskBundleEntrySpec> extraDiskEntries;
    };

    struct DebugBundleOutcome {
        bool ok = false;
        std::string error;
        std::string zipPathUtf8;
        std::size_t entryCount = 0;
        std::uint64_t totalRawBytes = 0;
        std::uint64_t totalZipBytes = 0;
        std::int64_t elapsedMs = 0;
        bool copiedToClipboard = false;
        std::vector<std::string> missingCoreLogs;
    };

    // Captures SKSE version and queried companion SKSE plugin versions during SKSEPluginLoad.
    void CaptureSkseLoadInfo(const SKSE::LoadInterface* skse);

    [[nodiscard]] CapturedSkseLoadInfo GetCapturedSkseLoadInfo();

    [[nodiscard]] std::string FormatPackedSkseVersion(std::uint32_t packedVersion);
    [[nodiscard]] std::string FormatByteSize(std::uint64_t bytes);
    [[nodiscard]] std::string WideToUtf8(std::wstring_view ws);

    [[nodiscard]] std::filesystem::path GetSkseLogDirectory();
    [[nodiscard]] LoadedModuleProbe QueryLoadedModule(const wchar_t* moduleName);
    [[nodiscard]] std::string BuildActiveLoadOrderText();
    [[nodiscard]] std::vector<std::string> ListRecentCrashLogs(const std::filesystem::path& skseLogDir);

    // Creates a timestamped PKZIP v2.0 (DEFLATE + CRC-32) debug archive under
    // `<SKSE log dir>/FashionPolice_Debug/FashionPolice_Debug_<timestamp>.zip`,
    // copies the archive path to the clipboard, and returns bundle metadata.
    [[nodiscard]] DebugBundleOutcome WriteDebugBundleZip(const DebugBundleRequest& request);

}  // namespace FashionPolice
