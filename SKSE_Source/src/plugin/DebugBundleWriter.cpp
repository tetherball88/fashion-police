#include "PCH.h"

#include "plugin/DebugBundleWriter.h"

#include <Windows.h>
#include <winver.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <limits>
#include <mutex>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <spdlog/spdlog.h>

namespace FashionPolice {

    namespace {

        constexpr std::uint16_t kZipVersionNeeded = 20u;
        constexpr std::uint16_t kZipUtf8Flag = 0x0800u;
        constexpr std::uint16_t kZipMethodStore = 0u;
        constexpr std::uint16_t kZipMethodDeflate = 8u;

        std::mutex g_loadInfoMutex;
        CapturedSkseLoadInfo g_loadInfo;
        std::atomic<bool> g_bundleInProgress{false};

        constexpr std::array<std::uint32_t, 256> BuildCrc32Table() noexcept {
            std::array<std::uint32_t, 256> table{};
            for (std::uint32_t i = 0; i < 256u; ++i) {
                std::uint32_t c = i;
                for (int bit = 0; bit < 8; ++bit) {
                    c = (c & 1u) != 0u ? (0xEDB88320u ^ (c >> 1u)) : (c >> 1u);
                }
                table[i] = c;
            }
            return table;
        }

        constexpr auto kCrc32Table = BuildCrc32Table();

        [[nodiscard]] std::uint32_t ComputeCrc32(std::span<const std::uint8_t> bytes) noexcept {
            std::uint32_t crc = 0xFFFFFFFFu;
            for (const std::uint8_t b : bytes) {
                crc = kCrc32Table[(crc ^ b) & 0xFFu] ^ (crc >> 8u);
            }
            return crc ^ 0xFFFFFFFFu;
        }

        void AppendU16Le(std::vector<std::uint8_t>& out, std::uint16_t v) {
            out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        }

        void AppendU32Le(std::vector<std::uint8_t>& out, std::uint32_t v) {
            out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
        }

        [[nodiscard]] std::string NormalizeZipPath(std::string_view rawPath) {
            std::vector<std::string_view> segments;
            std::size_t pos = 0;
            while (pos < rawPath.size()) {
                while (pos < rawPath.size() && (rawPath[pos] == '/' || rawPath[pos] == '\\')) {
                    ++pos;
                }
                if (pos >= rawPath.size()) {
                    break;
                }
                std::size_t end = pos;
                while (end < rawPath.size() && rawPath[end] != '/' && rawPath[end] != '\\') {
                    ++end;
                }
                const std::string_view seg = rawPath.substr(pos, end - pos);
                if (seg == ".") {
                    // Skip no-op segment
                } else if (seg == "..") {
                    if (!segments.empty()) {
                        segments.pop_back();
                    }
                } else if (!seg.empty()) {
                    segments.push_back(seg);
                }
                pos = end;
            }

            std::string out;
            for (std::size_t i = 0; i < segments.size(); ++i) {
                if (i > 0u) {
                    out.push_back('/');
                }
                out.append(segments[i]);
            }
            return out;
        }

        struct ZipDosDateTime {
            std::uint16_t dosTime = 0;
            std::uint16_t dosDate = 0x0021u;  // 1980-01-01
        };

        [[nodiscard]] ZipDosDateTime EncodeDosDateTime(const std::tm& tmLocal) noexcept {
            const int clampedYear = std::clamp(tmLocal.tm_year + 1900, 1980, 2107) - 1980;
            const int clampedMonth = std::clamp(tmLocal.tm_mon + 1, 1, 12);
            const int clampedDay = std::clamp(tmLocal.tm_mday, 1, 31);
            const int clampedHour = std::clamp(tmLocal.tm_hour, 0, 23);
            const int clampedMinute = std::clamp(tmLocal.tm_min, 0, 59);
            const int clampedSecond = std::clamp(tmLocal.tm_sec, 0, 59) / 2;

            ZipDosDateTime out{};
            out.dosTime = static_cast<std::uint16_t>(
                ((clampedHour & 0x1F) << 11) |
                ((clampedMinute & 0x3F) << 5) |
                (clampedSecond & 0x1F));
            out.dosDate = static_cast<std::uint16_t>(
                ((clampedYear & 0x7F) << 9) |
                ((clampedMonth & 0x0F) << 5) |
                (clampedDay & 0x1F));
            return out;
        }

        [[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
            std::string out(sv);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return out;
        }

        [[nodiscard]] std::string FormatPluginVersion(std::uint32_t v) {
            char buf[48]{};
            if (v <= 0xFFFFu) {
                std::snprintf(buf, sizeof(buf), "%u (0x%X)", v, v);
            } else {
                std::snprintf(
                    buf,
                    sizeof(buf),
                    "%u.%u.%u.%u",
                    (v >> 24) & 0xFFu,
                    (v >> 16) & 0xFFu,
                    (v >> 8) & 0xFFu,
                    v & 0xFFu);
            }
            return buf;
        }

        [[nodiscard]] std::tm GetLocalTimeNow() {
            const std::time_t now = std::time(nullptr);
            std::tm tmLocal{};
            localtime_s(&tmLocal, &now);
            return tmLocal;
        }

        [[nodiscard]] std::string FormatTimestampFilename(const std::tm& tmLocal) {
            char buf[32]{};
            std::snprintf(
                buf,
                sizeof(buf),
                "%04d-%02d-%02d_%02d-%02d-%02d",
                tmLocal.tm_year + 1900,
                tmLocal.tm_mon + 1,
                tmLocal.tm_mday,
                tmLocal.tm_hour,
                tmLocal.tm_min,
                tmLocal.tm_sec);
            return buf;
        }

        [[nodiscard]] std::string FormatTimestampHuman(const std::tm& tmLocal) {
            char buf[32]{};
            std::snprintf(
                buf,
                sizeof(buf),
                "%04d-%02d-%02d %02d:%02d:%02d",
                tmLocal.tm_year + 1900,
                tmLocal.tm_mon + 1,
                tmLocal.tm_mday,
                tmLocal.tm_hour,
                tmLocal.tm_min,
                tmLocal.tm_sec);
            return buf;
        }

        bool CopyTextToClipboard(const std::wstring& text) {
            if (text.empty()) {
                return false;
            }
            if (!::OpenClipboard(nullptr)) {
                return false;
            }
            struct ClipboardGuard {
                ~ClipboardGuard() {
                    ::CloseClipboard();
                }
            } guard;

            if (!::EmptyClipboard()) {
                return false;
            }
            const std::size_t bytes = (text.size() + 1u) * sizeof(wchar_t);
            HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (!hMem) {
                return false;
            }
            void* dst = ::GlobalLock(hMem);
            if (!dst) {
                ::GlobalFree(hMem);
                return false;
            }
            std::memcpy(dst, text.c_str(), bytes);
            ::GlobalUnlock(hMem);

            if (!::SetClipboardData(CF_UNICODETEXT, hMem)) {
                ::GlobalFree(hMem);
                return false;
            }
            // Ownership of hMem transfers to Windows on SetClipboardData success.
            return true;
        }

        bool DeflateRawZlib(std::span<const std::uint8_t> src, std::vector<std::uint8_t>& out) {
            if (src.size() > static_cast<std::size_t>((std::numeric_limits<uInt>::max)())) {
                return false;
            }
            z_stream zs{};
            if (::deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
                return false;
            }
            struct StreamGuard {
                z_stream* s;
                ~StreamGuard() {
                    ::deflateEnd(s);
                }
            } guard{&zs};

            zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(src.data()));
            zs.avail_in = static_cast<uInt>(src.size());

            constexpr std::size_t kOutChunk = 64u * 1024u;
            std::uint8_t tmp[kOutChunk];
            out.clear();
            out.reserve((std::min)(src.size() / 4u + 256u, static_cast<std::size_t>(1024u * 1024u)));

            int ret = Z_OK;
            while (ret == Z_OK) {
                zs.next_out = tmp;
                zs.avail_out = static_cast<uInt>(kOutChunk);
                ret = ::deflate(&zs, Z_FINISH);
                const std::size_t produced = kOutChunk - zs.avail_out;
                if (produced > 0u) {
                    out.insert(out.end(), tmp, tmp + produced);
                }
            }
            return ret == Z_STREAM_END;
        }

        [[nodiscard]] std::vector<std::uint8_t> AlignTruncatedLogTail(
            std::span<const std::uint8_t> tailBytes,
            std::uint64_t originalFileSize) {
            std::size_t cutPos = 0u;
            const std::size_t scanLimit = (std::min)(tailBytes.size(), static_cast<std::size_t>(4096u));
            for (std::size_t i = 0u; i < scanLimit; ++i) {
                if (tailBytes[i] == static_cast<std::uint8_t>('\n')) {
                    cutPos = i + 1u;
                    break;
                }
            }

            const std::size_t keptBytes = tailBytes.size() - cutPos;
            std::string banner;
            banner.reserve(160u);
            banner.append("[FashionPolice Debug] Log truncated to keep archive compact: showing last ");
            banner.append(FormatByteSize(keptBytes));
            banner.append(" of ");
            banner.append(FormatByteSize(originalFileSize));
            banner.append(" total.\r\n\r\n");

            std::vector<std::uint8_t> out;
            out.reserve(banner.size() + keptBytes);
            out.insert(
                out.end(),
                reinterpret_cast<const std::uint8_t*>(banner.data()),
                reinterpret_cast<const std::uint8_t*>(banner.data()) + banner.size());
            if (keptBytes > 0u) {
                out.insert(out.end(), tailBytes.begin() + static_cast<std::ptrdiff_t>(cutPos), tailBytes.end());
            }
            return out;
        }

        struct ZipAddedEntryInfo {
            std::string normalizedPath;
            std::uint32_t uncompressedSize = 0;
            std::uint32_t compressedSize = 0;
            std::uint16_t method = 0;
            std::uint32_t crc32 = 0;
        };

        class DiagnosticZipArchive {
        public:
            void SetTimestamp(ZipDosDateTime ts) noexcept {
                m_timestamp = ts;
            }

            [[nodiscard]] std::size_t FileCount() const noexcept {
                return m_entries.size();
            }

            bool AddFileBytes(
                std::string_view archivePath,
                std::span<const std::uint8_t> content,
                ZipAddedEntryInfo* outInfo = nullptr) {
                std::string normPath = NormalizeZipPath(archivePath);
                if (normPath.empty() || normPath.size() > 0xFFFFu) {
                    return false;
                }
                if (content.size() > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
                    return false;
                }

                const std::uint32_t crc = ComputeCrc32(content);
                const std::uint32_t rawSize = static_cast<std::uint32_t>(content.size());

                std::uint16_t method = kZipMethodStore;
                std::vector<std::uint8_t> payload;
                if (!content.empty()) {
                    std::vector<std::uint8_t> compressed;
                    if (DeflateRawZlib(content, compressed) && compressed.size() < content.size()) {
                        payload = std::move(compressed);
                        method = kZipMethodDeflate;
                    }
                }
                if (method == kZipMethodStore && !content.empty()) {
                    payload.assign(content.begin(), content.end());
                }

                const std::uint32_t compSize = static_cast<std::uint32_t>(payload.size());
                if (outInfo) {
                    outInfo->normalizedPath = normPath;
                    outInfo->uncompressedSize = rawSize;
                    outInfo->compressedSize = compSize;
                    outInfo->method = method;
                    outInfo->crc32 = crc;
                }

                m_entries.push_back(Entry{
                    .path = std::move(normPath),
                    .payload = std::move(payload),
                    .uncompressedSize = rawSize,
                    .crc32 = crc,
                    .method = method,
                });
                return true;
            }

            bool AddTextFile(
                std::string_view archivePath,
                std::string_view text,
                ZipAddedEntryInfo* outInfo = nullptr) {
                const auto* rawPtr = reinterpret_cast<const std::uint8_t*>(text.data());
                return AddFileBytes(archivePath, std::span<const std::uint8_t>{rawPtr, text.size()}, outInfo);
            }

            [[nodiscard]] bool BuildZipBytes(
                std::vector<std::uint8_t>& outZipBytes,
                std::string* outError = nullptr) const {
                outZipBytes.clear();
                if (m_entries.size() > 0xFFFFu) {
                    if (outError) {
                        *outError = "Archive exceeds 65535-file PKZIP v2.0 limit";
                    }
                    return false;
                }

                std::size_t estimatedSize = 22u;
                for (const auto& e : m_entries) {
                    estimatedSize += 30u + e.path.size() + e.payload.size() + 46u + e.path.size();
                }
                if (estimatedSize > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
                    if (outError) {
                        *outError = "Archive exceeds 4 GB PKZIP v2.0 limit";
                    }
                    return false;
                }
                outZipBytes.reserve(estimatedSize);

                std::vector<std::uint32_t> localHeaderOffsets;
                localHeaderOffsets.reserve(m_entries.size());

                for (const auto& e : m_entries) {
                    if (outZipBytes.size() > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
                        if (outError) {
                            *outError = "Archive offset overflowed 32-bit PKZIP v2.0 limit";
                        }
                        return false;
                    }
                    localHeaderOffsets.push_back(static_cast<std::uint32_t>(outZipBytes.size()));

                    const std::uint32_t compSize = static_cast<std::uint32_t>(e.payload.size());
                    AppendU32Le(outZipBytes, 0x04034B50u);  // Local file header signature
                    AppendU16Le(outZipBytes, kZipVersionNeeded);
                    AppendU16Le(outZipBytes, kZipUtf8Flag);
                    AppendU16Le(outZipBytes, e.method);
                    AppendU16Le(outZipBytes, m_timestamp.dosTime);
                    AppendU16Le(outZipBytes, m_timestamp.dosDate);
                    AppendU32Le(outZipBytes, e.crc32);
                    AppendU32Le(outZipBytes, compSize);
                    AppendU32Le(outZipBytes, e.uncompressedSize);
                    AppendU16Le(outZipBytes, static_cast<std::uint16_t>(e.path.size()));
                    AppendU16Le(outZipBytes, 0u);  // extra field length
                    outZipBytes.insert(
                        outZipBytes.end(),
                        reinterpret_cast<const std::uint8_t*>(e.path.data()),
                        reinterpret_cast<const std::uint8_t*>(e.path.data()) + e.path.size());
                    if (!e.payload.empty()) {
                        outZipBytes.insert(outZipBytes.end(), e.payload.begin(), e.payload.end());
                    }
                }

                if (outZipBytes.size() > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
                    if (outError) {
                        *outError = "Central directory offset overflowed 32-bit PKZIP v2.0 limit";
                    }
                    return false;
                }
                const std::uint32_t centralDirOffset = static_cast<std::uint32_t>(outZipBytes.size());

                for (std::size_t i = 0u; i < m_entries.size(); ++i) {
                    const auto& e = m_entries[i];
                    const std::uint32_t compSize = static_cast<std::uint32_t>(e.payload.size());

                    AppendU32Le(outZipBytes, 0x02014B50u);  // Central file header signature
                    AppendU16Le(outZipBytes, kZipVersionNeeded);
                    AppendU16Le(outZipBytes, kZipVersionNeeded);
                    AppendU16Le(outZipBytes, kZipUtf8Flag);
                    AppendU16Le(outZipBytes, e.method);
                    AppendU16Le(outZipBytes, m_timestamp.dosTime);
                    AppendU16Le(outZipBytes, m_timestamp.dosDate);
                    AppendU32Le(outZipBytes, e.crc32);
                    AppendU32Le(outZipBytes, compSize);
                    AppendU32Le(outZipBytes, e.uncompressedSize);
                    AppendU16Le(outZipBytes, static_cast<std::uint16_t>(e.path.size()));
                    AppendU16Le(outZipBytes, 0u);  // extra length
                    AppendU16Le(outZipBytes, 0u);  // comment length
                    AppendU16Le(outZipBytes, 0u);  // disk number start
                    AppendU16Le(outZipBytes, 0u);  // internal attributes
                    AppendU32Le(outZipBytes, 0u);  // external attributes
                    AppendU32Le(outZipBytes, localHeaderOffsets[i]);
                    outZipBytes.insert(
                        outZipBytes.end(),
                        reinterpret_cast<const std::uint8_t*>(e.path.data()),
                        reinterpret_cast<const std::uint8_t*>(e.path.data()) + e.path.size());
                }

                const std::uint32_t centralDirSize =
                    static_cast<std::uint32_t>(outZipBytes.size() - centralDirOffset);

                AppendU32Le(outZipBytes, 0x06054B50u);  // End of central directory signature
                AppendU16Le(outZipBytes, 0u);           // disk number
                AppendU16Le(outZipBytes, 0u);           // disk with central directory
                AppendU16Le(outZipBytes, static_cast<std::uint16_t>(m_entries.size()));
                AppendU16Le(outZipBytes, static_cast<std::uint16_t>(m_entries.size()));
                AppendU32Le(outZipBytes, centralDirSize);
                AppendU32Le(outZipBytes, centralDirOffset);
                AppendU16Le(outZipBytes, 0u);  // comment length

                return true;
            }

            [[nodiscard]] bool WriteZipFileAtomic(
                const std::filesystem::path& outputPath,
                std::size_t* outTotalZipBytes = nullptr,
                std::string* outError = nullptr) const {
                std::vector<std::uint8_t> zipBytes;
                if (!BuildZipBytes(zipBytes, outError)) {
                    return false;
                }

                std::error_code ec;
                if (outputPath.has_parent_path()) {
                    std::filesystem::create_directories(outputPath.parent_path(), ec);
                    if (ec) {
                        if (outError) {
                            *outError = "Failed to create output directory: " + ec.message();
                        }
                        return false;
                    }
                }

                std::filesystem::path tmpPath = outputPath;
                tmpPath += L".tmp";

                {
                    std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
                    if (!out.is_open()) {
                        if (outError) {
                            *outError = "Could not open temporary diagnostic archive file for writing";
                        }
                        return false;
                    }
                    if (!zipBytes.empty()) {
                        out.write(
                            reinterpret_cast<const char*>(zipBytes.data()),
                            static_cast<std::streamsize>(zipBytes.size()));
                    }
                    out.flush();
                    if (!out.good()) {
                        out.close();
                        std::filesystem::remove(tmpPath, ec);
                        if (outError) {
                            *outError = "Failed flushing diagnostic archive bytes to disk";
                        }
                        return false;
                    }
                }

                std::filesystem::rename(tmpPath, outputPath, ec);
                if (ec) {
                    std::error_code rmEc;
                    std::filesystem::remove(outputPath, rmEc);
                    ec.clear();
                    std::filesystem::rename(tmpPath, outputPath, ec);
                    if (ec) {
                        std::filesystem::remove(tmpPath, rmEc);
                        if (outError) {
                            *outError = "Failed committing temporary diagnostic archive: " + ec.message();
                        }
                        return false;
                    }
                }

                if (outTotalZipBytes) {
                    *outTotalZipBytes = zipBytes.size();
                }
                return true;
            }

        private:
            struct Entry {
                std::string path;
                std::vector<std::uint8_t> payload;
                std::uint32_t uncompressedSize = 0;
                std::uint32_t crc32 = 0;
                std::uint16_t method = 0;
            };

            ZipDosDateTime m_timestamp{};
            std::vector<Entry> m_entries;
        };

        struct SharedReadResult {
            bool found = false;
            bool ok = false;
            bool truncated = false;
            std::uint64_t originalSize = 0;
            std::string error;
            std::vector<std::uint8_t> data;
        };

        SharedReadResult ReadFileShared(const std::filesystem::path& path, std::uint64_t maxTailBytes) {
            SharedReadResult res{};

            HANDLE hFile = ::CreateFileW(
                path.c_str(),
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                nullptr);

            if (hFile == INVALID_HANDLE_VALUE) {
                const DWORD err = ::GetLastError();
                if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
                    res.found = false;
                    res.error = "not found";
                } else {
                    res.found = true;
                    res.error = "CreateFileW failed (Win32 error " + std::to_string(err) + ")";
                }
                return res;
            }

            struct HandleGuard {
                HANDLE h;
                ~HandleGuard() {
                    ::CloseHandle(h);
                }
            } guard{hFile};

            res.found = true;

            LARGE_INTEGER liSize{};
            if (!::GetFileSizeEx(hFile, &liSize) || liSize.QuadPart < 0) {
                res.error = "GetFileSizeEx failed";
                return res;
            }

            res.originalSize = static_cast<std::uint64_t>(liSize.QuadPart);
            std::uint64_t bytesToRead = res.originalSize;

            if (maxTailBytes > 0u && res.originalSize > maxTailBytes) {
                res.truncated = true;
                bytesToRead = maxTailBytes;

                LARGE_INTEGER offset{};
                offset.QuadPart = static_cast<LONGLONG>(res.originalSize - maxTailBytes);
                if (!::SetFilePointerEx(hFile, offset, nullptr, FILE_BEGIN)) {
                    res.error = "SetFilePointerEx failed";
                    return res;
                }
            }

            std::vector<std::uint8_t> raw;
            raw.reserve(static_cast<std::size_t>(bytesToRead));

            constexpr DWORD kChunkSize = 64u * 1024u;
            std::uint8_t chunk[kChunkSize];
            std::uint64_t remaining = bytesToRead;

            while (remaining > 0u) {
                const DWORD toRead = static_cast<DWORD>((std::min)(remaining, static_cast<std::uint64_t>(kChunkSize)));
                DWORD bytesRead = 0;
                if (!::ReadFile(hFile, chunk, toRead, &bytesRead, nullptr)) {
                    const DWORD err = ::GetLastError();
                    res.error = "ReadFile failed (Win32 error " + std::to_string(err) + ")";
                    return res;
                }
                if (bytesRead == 0u) {
                    break;
                }
                raw.insert(raw.end(), chunk, chunk + bytesRead);
                remaining -= bytesRead;
            }

            if (res.truncated && !raw.empty()) {
                res.data = AlignTruncatedLogTail(raw, res.originalSize);
            } else {
                res.data = std::move(raw);
            }

            res.ok = true;
            return res;
        }

    }  // namespace

    std::string WideToUtf8(std::wstring_view ws) {
        if (ws.empty()) {
            return {};
        }
        const int needed = ::WideCharToMultiByte(
            CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
        if (needed <= 0) {
            return {};
        }
        std::string out(static_cast<std::size_t>(needed), '\0');
        ::WideCharToMultiByte(
            CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
        return out;
    }

    std::string FormatByteSize(std::uint64_t bytes) {
        char buf[64]{};
        if (bytes >= 1024ULL * 1024ULL) {
            std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        } else if (bytes >= 1024ULL) {
            std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
        } else {
            std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
        }
        return buf;
    }

    void CaptureSkseLoadInfo(const SKSE::LoadInterface* skse) {
        if (!skse) {
            return;
        }
        std::scoped_lock lock(g_loadInfoMutex);
        g_loadInfo.skseVersion = skse->SKSEVersion();
        g_loadInfo.runtimeVersion = skse->RuntimeVersion().string();
        g_loadInfo.sksePluginVersions.clear();

        static constexpr const char* kPluginsToQuery[] = {
            "FashionPolice",
            "FashionPoliceSurvivalBridge",
            "OpenAnimationReplacer",
            "OpenAnimationReplacer-FashionPoliceConditions",
            "SkyrimNet",
            "BodyLanguage",
            "po3_Tweaks",
            "po3_PapyrusExtender",
            "skee",
            "OBody",
            "MoreInformativeConsole",
            "OStim",
            "SexLabUtil",
            "SurvivalControlPanel",
            "hdtSMP64",
        };
        for (const char* pluginName : kPluginsToQuery) {
            if (const auto* info = skse->GetPluginInfo(pluginName)) {
                g_loadInfo.sksePluginVersions.emplace_back(pluginName, FormatPluginVersion(info->version));
            }
        }
    }

    CapturedSkseLoadInfo GetCapturedSkseLoadInfo() {
        std::scoped_lock lock(g_loadInfoMutex);
        return g_loadInfo;
    }

    std::string FormatPackedSkseVersion(std::uint32_t packedVersion) {
        char buf[48]{};
        std::snprintf(
            buf,
            sizeof(buf),
            "%u.%u.%u.%u",
            (packedVersion >> 24) & 0xFFu,
            (packedVersion >> 16) & 0xFFu,
            (packedVersion >> 4) & 0xFFFu,
            packedVersion & 0xFu);
        return buf;
    }

    std::filesystem::path GetSkseLogDirectory() {
        auto logDir = SKSE::log::log_directory();
        if (!logDir) {
            return {};
        }
        std::filesystem::path p = *logDir;
        std::error_code ec;
        if (!std::filesystem::is_directory(p, ec)) {
            p = p.parent_path();
        }
        return p;
    }

    LoadedModuleProbe QueryLoadedModule(const wchar_t* moduleName) {
        LoadedModuleProbe probe{};
        if (!moduleName || *moduleName == L'\0') {
            return probe;
        }
        HMODULE hMod = ::GetModuleHandleW(moduleName);
        if (!hMod) {
            return probe;
        }
        probe.loaded = true;

        wchar_t pathBuf[MAX_PATH * 2]{};
        const DWORD pathLen = ::GetModuleFileNameW(hMod, pathBuf, static_cast<DWORD>(std::size(pathBuf)));
        if (pathLen > 0u && pathLen < std::size(pathBuf)) {
            probe.path = WideToUtf8(std::wstring_view(pathBuf, pathLen));

            DWORD dummy = 0;
            const DWORD verSize = ::GetFileVersionInfoSizeW(pathBuf, &dummy);
            if (verSize > 0u) {
                std::vector<std::uint8_t> verData(verSize);
                if (::GetFileVersionInfoW(pathBuf, 0, verSize, verData.data())) {
                    VS_FIXEDFILEINFO* fixed = nullptr;
                    UINT fixedLen = 0;
                    if (::VerQueryValueW(verData.data(), L"\\", reinterpret_cast<LPVOID*>(&fixed), &fixedLen) &&
                        fixed && fixedLen >= sizeof(VS_FIXEDFILEINFO)) {
                        char vbuf[64]{};
                        std::snprintf(
                            vbuf,
                            sizeof(vbuf),
                            "%u.%u.%u.%u",
                            HIWORD(fixed->dwFileVersionMS),
                            LOWORD(fixed->dwFileVersionMS),
                            HIWORD(fixed->dwFileVersionLS),
                            LOWORD(fixed->dwFileVersionLS));
                        probe.version = vbuf;
                    }
                }
            }
        }
        return probe;
    }

    std::string BuildActiveLoadOrderText() {
        std::ostringstream os;
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) {
            os << "TESDataHandler unavailable.\n";
            return os.str();
        }

        const std::uint8_t regularCount = dh->GetLoadedModCount();
        const std::uint16_t lightCount = dh->GetLoadedLightModCount();
        const auto* regularMods = dh->GetLoadedMods();
        const auto* lightMods = dh->GetLoadedLightMods();

        os << "# Active Plugins Load Order\n";
        os << "# Regular (ESM/ESP): " << static_cast<unsigned>(regularCount)
           << " | Light (ESL): " << lightCount << "\n\n";

        os << "[Regular Plugins]\n";
        if (regularMods) {
            for (std::uint8_t i = 0u; i < regularCount; ++i) {
                if (const auto* f = regularMods[i]) {
                    char idx[16]{};
                    std::snprintf(idx, sizeof(idx), "[%02X] ", f->GetCompileIndex());
                    os << idx << f->GetFilename() << "\n";
                }
            }
        }

        os << "\n[Light (ESL) Plugins]\n";
        if (lightMods) {
            for (std::uint16_t i = 0u; i < lightCount; ++i) {
                if (const auto* f = lightMods[i]) {
                    char idx[16]{};
                    std::snprintf(idx, sizeof(idx), "[FE:%03X] ", f->GetSmallFileCompileIndex());
                    os << idx << f->GetFilename() << "\n";
                }
            }
        }

        return os.str();
    }

    std::vector<std::string> ListRecentCrashLogs(const std::filesystem::path& skseLogDir) {
        std::vector<std::string> recentCrashes;
        if (skseLogDir.empty()) {
            return recentCrashes;
        }
        std::error_code ec;
        const auto nowSys = std::filesystem::file_time_type::clock::now();
        for (const auto& entry : std::filesystem::directory_iterator(skseLogDir, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const std::string fname = WideToUtf8(entry.path().filename().wstring());
            const std::string lower = ToLowerAscii(fname);
            if (lower.rfind("crash-", 0) == 0 && lower.ends_with(".log")) {
                const auto ftime = entry.last_write_time(ec);
                if (!ec && (nowSys - ftime) <= std::chrono::hours(24)) {
                    const auto sz = entry.file_size(ec);
                    recentCrashes.push_back(fname + " (" + FormatByteSize(sz) + ")");
                }
            }
        }
        std::sort(recentCrashes.begin(), recentCrashes.end());
        return recentCrashes;
    }

    DebugBundleOutcome WriteDebugBundleZip(const DebugBundleRequest& request) {
        DebugBundleOutcome outcome{};

        bool expected = false;
        if (!g_bundleInProgress.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            outcome.error = "Debug bundle export is already in progress.";
            return outcome;
        }
        struct ProgressGuard {
            ~ProgressGuard() {
                g_bundleInProgress.store(false, std::memory_order_release);
            }
        } progressGuard;

        const auto tStart = std::chrono::steady_clock::now();

        spdlog::info("[DebugBundleWriter] Starting debug bundle export (note='{}')", request.userNote);
        if (auto logger = spdlog::default_logger()) {
            logger->flush();
        }

        const std::filesystem::path skseLogDir = GetSkseLogDirectory();
        if (skseLogDir.empty()) {
            outcome.error = "SKSE log directory is unavailable.";
            spdlog::error("[DebugBundleWriter] SKSE log directory unavailable.");
            return outcome;
        }

        const std::filesystem::path myGamesDir = skseLogDir.parent_path();
        const std::filesystem::path outDir = skseLogDir / L"FashionPolice_Debug";
        const std::filesystem::path dataRoot =
            request.dataRoot.empty() ? std::filesystem::path(L"Data") : request.dataRoot;

        std::error_code ec;
        std::filesystem::create_directories(outDir, ec);
        if (ec) {
            outcome.error =
                "Failed to create output folder '" + WideToUtf8(outDir.wstring()) + "': " + ec.message();
            spdlog::error("[DebugBundleWriter] {}", outcome.error);
            return outcome;
        }

        const std::tm nowTm = GetLocalTimeNow();
        const std::string zipFilename = "FashionPolice_Debug_" + FormatTimestampFilename(nowTm) + ".zip";
        const std::filesystem::path zipPath = outDir / zipFilename;

        DiagnosticZipArchive archive;
        archive.SetTimestamp(EncodeDosDateTime(nowTm));

        std::ostringstream manifest;
        manifest << "Fashion Police Debug Bundle Manifest\n";
        manifest << "Created: " << FormatTimestampHuman(nowTm) << "\n";
        manifest << "Archive: " << WideToUtf8(zipPath.wstring()) << "\n";
        if (!request.userNote.empty()) {
            manifest << "Note:    " << request.userNote << "\n";
        }
        manifest << "\n";

        std::uint64_t totalRawBytes = 0;

        auto addGenerated = [&](std::string_view archivePath, std::string_view content) {
            ZipAddedEntryInfo info{};
            if (archive.AddTextFile(archivePath, content, &info)) {
                totalRawBytes += info.uncompressedSize;
                manifest << "[GENERATED] " << info.normalizedPath
                         << " (" << FormatByteSize(info.uncompressedSize)
                         << " -> " << FormatByteSize(info.compressedSize) << ")\n";
            } else {
                manifest << "[ERROR]     " << archivePath << " (failed to stage into archive)\n";
            }
        };

        // 1. Caller-generated live diagnostics & snapshots
        for (const auto& gen : request.generatedEntries) {
            addGenerated(gen.archivePath, gen.content);
        }
        addGenerated("diagnostics/load_order.txt", BuildActiveLoadOrderText());

        // 2. Curated logs & safe non-secret configs (NEVER includes API keys / SkyrimNet auth configs)
        constexpr std::uint64_t kMB = 1024ULL * 1024ULL;
        const wchar_t* skseCoreLogName = REL::Module::IsVR() ? L"sksevr.log" : L"skse64.log";
        const std::string skseCoreArchiveName = REL::Module::IsVR() ? "logs/sksevr.log" : "logs/skse64.log";
        const wchar_t* skeeLogName = REL::Module::IsVR() ? L"skeevr.log" : L"skee64.log";
        const std::string skeeArchiveName = REL::Module::IsVR() ? "logs/skeevr.log" : "logs/skee64.log";

        const std::filesystem::path pluginsDir = dataRoot / L"SKSE" / L"Plugins";

        std::vector<DiskBundleEntrySpec> specs = {
            // Core Fashion Police & SKSE logs
            {"logs/FashionPolice.log", skseLogDir / L"FashionPolice.log", 16u * kMB, true},
            {skseCoreArchiveName, skseLogDir / skseCoreLogName, 4u * kMB, false},
            {"logs/Papyrus.0.log", myGamesDir / L"Logs" / L"Script" / L"Papyrus.0.log", 8u * kMB, false},

            // Fashion Police addon & ecosystem integration logs (if installed)
            {"logs/FashionPoliceSurvivalBridge.log", skseLogDir / L"FashionPoliceSurvivalBridge.log", 8u * kMB, false},
            {"logs/OpenAnimationReplacer-FashionPoliceConditions.log",
             skseLogDir / L"OpenAnimationReplacer-FashionPoliceConditions.log",
             4u * kMB,
             false},
            {"logs/OpenAnimationReplacer.log", skseLogDir / L"OpenAnimationReplacer.log", 4u * kMB, false},
            {"logs/SkyrimNet.log", skseLogDir / L"SkyrimNet.log", 8u * kMB, false},
            {"logs/BodyLanguage.log", skseLogDir / L"BodyLanguage.log", 4u * kMB, false},
            {skeeArchiveName, skseLogDir / skeeLogName, 2u * kMB, false},
            {"logs/OBody.log", skseLogDir / L"OBody.log", 2u * kMB, false},
            {"logs/po3_Tweaks.log", skseLogDir / L"po3_Tweaks.log", 2u * kMB, false},

            // Safe non-secret configs
            {"config/FashionPolice.ini", pluginsDir / L"FashionPolice.ini", 1u * kMB, false},
            {"config/FashionPoliceSurvivalBridge.ini",
             pluginsDir / L"FashionPoliceSurvivalBridge.ini",
             1u * kMB,
             false},
            {"config/po3_Tweaks.ini", pluginsDir / L"po3_Tweaks.ini", 1u * kMB, false},
            {"config/skyrimnet_fp_manifest.json",
             pluginsDir / L"SkyrimNet" / L"external" / L"tetherball88.fashionpolice" / L"manifest.json",
             256u * 1024u,
             false},
        };

        for (const auto& extra : request.extraDiskEntries) {
            specs.push_back(extra);
        }

        for (const auto& spec : specs) {
            const auto readRes = ReadFileShared(spec.sourcePath, spec.maxTailBytes);
            if (!readRes.found) {
                manifest << "[MISSING]   " << spec.archivePath
                         << " (source: " << WideToUtf8(spec.sourcePath.wstring()) << ")\n";
                if (spec.coreLog) {
                    outcome.missingCoreLogs.push_back(spec.archivePath);
                }
                continue;
            }
            if (!readRes.ok) {
                manifest << "[ERROR]     " << spec.archivePath
                         << " (" << readRes.error << "; source: " << WideToUtf8(spec.sourcePath.wstring()) << ")\n";
                if (spec.coreLog) {
                    outcome.missingCoreLogs.push_back(spec.archivePath + " [" + readRes.error + "]");
                }
                continue;
            }

            ZipAddedEntryInfo info{};
            if (archive.AddFileBytes(spec.archivePath, readRes.data, &info)) {
                totalRawBytes += info.uncompressedSize;
                manifest << (readRes.truncated ? "[TRUNCATED] " : "[INCLUDED]  ")
                         << info.normalizedPath
                         << " (" << FormatByteSize(info.uncompressedSize);
                if (readRes.truncated) {
                    manifest << " tail of " << FormatByteSize(readRes.originalSize);
                }
                manifest << " -> " << FormatByteSize(info.compressedSize) << ")\n";
            } else {
                manifest << "[ERROR]     " << spec.archivePath << " (failed to stage into archive)\n";
            }
        }

        // 3. Bundle manifest
        (void)archive.AddTextFile("bundle_manifest.txt", manifest.str());

        std::size_t writtenZipBytes = 0;
        std::string writeErr;
        if (!archive.WriteZipFileAtomic(zipPath, &writtenZipBytes, &writeErr)) {
            outcome.error = writeErr.empty() ? "Failed to write diagnostic zip archive." : writeErr;
            spdlog::error("[DebugBundleWriter] {}", outcome.error);
            return outcome;
        }

        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - tStart).count();

        const std::filesystem::path absPath = std::filesystem::weakly_canonical(zipPath, ec);
        const std::filesystem::path& finalPath = ec ? zipPath : absPath;

        outcome.ok = true;
        outcome.zipPathUtf8 = WideToUtf8(finalPath.wstring());
        outcome.entryCount = archive.FileCount();
        outcome.totalRawBytes = totalRawBytes;
        outcome.totalZipBytes = static_cast<std::uint64_t>(writtenZipBytes);
        outcome.elapsedMs = elapsedMs;
        outcome.copiedToClipboard = CopyTextToClipboard(finalPath.wstring());

        spdlog::info(
            "[DebugBundleWriter] Created '{}' ({} entries, {} -> {}, {} ms, clipboard={})",
            outcome.zipPathUtf8,
            outcome.entryCount,
            FormatByteSize(outcome.totalRawBytes),
            FormatByteSize(outcome.totalZipBytes),
            outcome.elapsedMs,
            outcome.copiedToClipboard);

        return outcome;
    }

}  // namespace FashionPolice
