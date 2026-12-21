#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "fashion_police/core/FashionPoliceCore.h"

namespace FashionPolice {

    class SkseVfsStreamReader final : public Core::IVfsAssetReader {
    public:
        void SetShuttingDown() noexcept {
            m_shuttingDown.store(true, std::memory_order_release);
        }

        [[nodiscard]] bool IsShuttingDown() const noexcept {
            return m_shuttingDown.load(std::memory_order_acquire);
        }

        bool ReadAllBytes(std::string_view vfsPath, std::vector<std::byte>& outBytes) const override;

        bool ReadHeaderAndSlice(
            std::string_view vfsPath,
            std::size_t headerSize,
            std::vector<std::byte>& outHeader,
            std::uint64_t& outTotalSize) const override;

        bool ReadByteRange(
            std::string_view vfsPath,
            std::uint64_t offset,
            std::uint64_t size,
            std::vector<std::byte>& outBytes) const override;

        bool ReadDdsSingleStream(
            std::string_view vfsPath,
            const Core::DdsSliceSelector& selector,
            std::vector<std::byte>& outHeader,
            std::uint64_t& outTotalSize,
            Core::DdsSliceRequest& outRequest,
            std::vector<std::byte>& outSliceBytes) const override;

    private:
        std::atomic<bool> m_shuttingDown{false};
    };

}  // namespace FashionPolice
