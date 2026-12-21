#include "PCH.h"

#include "plugin/VfsStreamReader.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <string>

namespace FashionPolice {

    namespace {

        std::uint64_t ResolveStreamTotalSize(RE::BSResourceNiBinaryStream& stream) noexcept {
            if (stream.stream) {
                if (stream.stream->totalSize > 0) {
                    return static_cast<std::uint64_t>(stream.stream->totalSize);
                }
                std::uint64_t endPos = 0;
                if (stream.stream->DoSeek(0, RE::BSResource::SeekMode::kEnd, endPos) ==
                    RE::BSResource::ErrorCode::kNone) {
                    std::uint64_t resetPos = 0;
                    stream.stream->DoSeek(0, RE::BSResource::SeekMode::kSet, resetPos);
                    return endPos;
                }
            }
            return 0;
        }

        bool ReadExactViaResourceStream(
            RE::BSResource::Stream* resStream,
            std::byte* dst,
            std::size_t bytesToRead) noexcept {
            if (!resStream) {
                return false;
            }
            std::size_t totalRead = 0;
            while (totalRead < bytesToRead) {
                std::uint64_t chunkRead = 0;
                const std::uint64_t remaining = static_cast<std::uint64_t>(bytesToRead - totalRead);
                const auto err = resStream->DoRead(dst + totalRead, remaining, chunkRead);
                totalRead += static_cast<std::size_t>(chunkRead);
                if (chunkRead == 0 || (err != RE::BSResource::ErrorCode::kNone && totalRead < bytesToRead)) {
                    return false;
                }
            }
            return totalRead == bytesToRead;
        }

    }  // namespace

    bool SkseVfsStreamReader::ReadAllBytes(std::string_view vfsPath, std::vector<std::byte>& outBytes) const {
        outBytes.clear();
        if (IsShuttingDown()) {
            return false;
        }
        const std::string normPath = Core::NormalizeAssetPath(vfsPath);
        if (normPath.empty()) {
            return false;
        }

        RE::BSResourceNiBinaryStream stream(normPath);
        if (!stream.good()) {
            return false;
        }

        const std::uint64_t totalSize = ResolveStreamTotalSize(stream);
        if (totalSize > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        if (totalSize > 0) {
            outBytes.resize(static_cast<std::size_t>(totalSize));
            if (stream.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::uint32_t>(totalSize))) {
                return true;
            }
            if (stream.stream) {
                std::uint64_t resetPos = 0;
                if (stream.stream->DoSeek(0, RE::BSResource::SeekMode::kSet, resetPos) ==
                        RE::BSResource::ErrorCode::kNone &&
                    ReadExactViaResourceStream(stream.stream.get(), outBytes.data(), outBytes.size())) {
                    return true;
                }
            }
            outBytes.clear();
            return false;
        }

        if (!stream.stream) {
            return false;
        }

        std::uint64_t resetPos = 0;
        stream.stream->DoSeek(0, RE::BSResource::SeekMode::kSet, resetPos);

        constexpr std::size_t kChunkSize = 65536;
        std::array<std::byte, kChunkSize> chunk{};
        while (true) {
            std::uint64_t bytesRead = 0;
            const auto err = stream.stream->DoRead(chunk.data(), kChunkSize, bytesRead);
            if (err != RE::BSResource::ErrorCode::kNone) {
                outBytes.clear();
                return false;
            }
            if (bytesRead > 0) {
                outBytes.insert(
                    outBytes.end(),
                    chunk.begin(),
                    chunk.begin() + static_cast<std::ptrdiff_t>(bytesRead));
            }
            if (bytesRead < kChunkSize) {
                break;
            }
        }

        return !outBytes.empty();
    }

    bool SkseVfsStreamReader::ReadHeaderAndSlice(
        std::string_view vfsPath,
        std::size_t headerSize,
        std::vector<std::byte>& outHeader,
        std::uint64_t& outTotalSize) const {
        outHeader.clear();
        outTotalSize = 0;
        if (IsShuttingDown()) {
            return false;
        }

        const std::string normPath = Core::NormalizeAssetPath(vfsPath);
        if (normPath.empty()) {
            return false;
        }

        RE::BSResourceNiBinaryStream stream(normPath);
        if (!stream.good()) {
            return false;
        }

        const std::uint64_t totalSize = ResolveStreamTotalSize(stream);
        if (totalSize == 0) {
            return false;
        }
        outTotalSize = totalSize;

        const std::size_t toRead = static_cast<std::size_t>(std::min<std::uint64_t>(headerSize, totalSize));
        if (toRead == 0) {
            return true;
        }

        outHeader.resize(toRead);
        if (toRead <= std::numeric_limits<std::uint32_t>::max() &&
            stream.read(reinterpret_cast<char*>(outHeader.data()), static_cast<std::uint32_t>(toRead))) {
            return true;
        }

        if (stream.stream) {
            std::uint64_t resetPos = 0;
            stream.stream->DoSeek(0, RE::BSResource::SeekMode::kSet, resetPos);
            if (ReadExactViaResourceStream(stream.stream.get(), outHeader.data(), outHeader.size())) {
                return true;
            }
        }

        outHeader.clear();
        return false;
    }

    bool SkseVfsStreamReader::ReadByteRange(
        std::string_view vfsPath,
        std::uint64_t offset,
        std::uint64_t size,
        std::vector<std::byte>& outBytes) const {
        outBytes.clear();
        if (IsShuttingDown()) {
            return false;
        }
        if (size == 0) {
            return true;
        }
        if (size > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }

        const std::string normPath = Core::NormalizeAssetPath(vfsPath);
        if (normPath.empty()) {
            return false;
        }

        RE::BSResourceNiBinaryStream stream(normPath);
        if (!stream.good()) {
            return false;
        }

        const std::uint64_t totalSize = ResolveStreamTotalSize(stream);
        if (totalSize == 0 || offset > totalSize || size > totalSize - offset) {
            return false;
        }

        outBytes.resize(static_cast<std::size_t>(size));

        if (offset <= static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max())) {
            stream.seek(static_cast<std::int32_t>(offset));
            if (stream.tell() == static_cast<std::uint32_t>(offset) &&
                stream.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::uint32_t>(size))) {
                return true;
            }
        }

        if (stream.stream) {
            std::uint64_t sought = 0;
            if (stream.stream->DoSeek(offset, RE::BSResource::SeekMode::kSet, sought) ==
                    RE::BSResource::ErrorCode::kNone &&
                sought == offset &&
                ReadExactViaResourceStream(stream.stream.get(), outBytes.data(), outBytes.size())) {
                return true;
            }
        }

        outBytes.clear();
        return false;
    }

    bool SkseVfsStreamReader::ReadDdsSingleStream(
        std::string_view vfsPath,
        const Core::DdsSliceSelector& selector,
        std::vector<std::byte>& outHeader,
        std::uint64_t& outTotalSize,
        Core::DdsSliceRequest& outRequest,
        std::vector<std::byte>& outSliceBytes) const {
        outHeader.clear();
        outTotalSize = 0;
        outRequest = Core::DdsSliceRequest{};
        outSliceBytes.clear();

        if (!selector || IsShuttingDown()) {
            return false;
        }

        const std::string normPath = Core::NormalizeAssetPath(vfsPath);
        if (normPath.empty()) {
            return false;
        }

        RE::BSResourceNiBinaryStream stream(normPath);
        if (!stream.good()) {
            return false;
        }

        const std::uint64_t totalSize = ResolveStreamTotalSize(stream);
        if (totalSize == 0) {
            return false;
        }
        outTotalSize = totalSize;

        const std::size_t headerToRead = static_cast<std::size_t>((std::min<std::uint64_t>)(148u, totalSize));
        outHeader.resize(headerToRead);
        bool usedRawResourceStream = false;
        if (headerToRead > 0u) {
            if (!stream.read(reinterpret_cast<char*>(outHeader.data()), static_cast<std::uint32_t>(headerToRead))) {
                if (stream.stream) {
                    std::uint64_t resetPos = 0;
                    stream.stream->DoSeek(0, RE::BSResource::SeekMode::kSet, resetPos);
                    if (!ReadExactViaResourceStream(stream.stream.get(), outHeader.data(), outHeader.size())) {
                        outHeader.clear();
                        return false;
                    }
                    usedRawResourceStream = true;
                } else {
                    outHeader.clear();
                    return false;
                }
            }
        }

        std::uint64_t streamPos = static_cast<std::uint64_t>(outHeader.size());
        auto forwardSeekAndRead = [&](std::uint64_t forwardSkipBytes, std::span<std::byte> dst) -> bool {
            if (IsShuttingDown()) {
                return false;
            }
            if (dst.empty()) {
                return true;
            }
            const std::uint64_t targetOffset = streamPos + forwardSkipBytes;
            if (!usedRawResourceStream &&
                forwardSkipBytes <= static_cast<std::uint64_t>((std::numeric_limits<std::int32_t>::max)()) &&
                dst.size() <= static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
                bool seekOk = (forwardSkipBytes == 0u);
                if (!seekOk) {
                    stream.seek(static_cast<std::int32_t>(forwardSkipBytes));
                    seekOk = (static_cast<std::uint64_t>(stream.tell()) == targetOffset);
                }
                if (seekOk &&
                    stream.read(
                        reinterpret_cast<char*>(dst.data()),
                        static_cast<std::uint32_t>(dst.size()))) {
                    streamPos = targetOffset + static_cast<std::uint64_t>(dst.size());
                    return true;
                }
            }

            if (stream.stream) {
                std::uint64_t sought = 0;
                if (stream.stream->DoSeek(targetOffset, RE::BSResource::SeekMode::kSet, sought) ==
                        RE::BSResource::ErrorCode::kNone &&
                    sought == targetOffset &&
                    ReadExactViaResourceStream(stream.stream.get(), dst.data(), dst.size())) {
                    usedRawResourceStream = true;
                    streamPos = targetOffset + static_cast<std::uint64_t>(dst.size());
                    return true;
                }
            }
            return false;
        };

        return Core::ReadDdsSliceFromPrefetchedStream(
            outHeader,
            totalSize,
            selector,
            forwardSeekAndRead,
            outRequest,
            outSliceBytes);
    }

}  // namespace FashionPolice
