#pragma once

#include <array>
#include <cstdint>

namespace effects_10_5::renderer
{
    enum class StereoCameraCaptureStage : std::uint8_t
    {
        kUnavailable,
        kRootPointer,
        kRootFields,
        kRecords,
        kMatrices,
        kReady
    };

    struct StereoCameraSnapshot final
    {
        std::array<std::array<float, 16>, 2> composite{};
        std::array<std::array<float, 16>, 2> inverseComposite{};
        std::array<float, 2> determinant{};
        std::uint64_t epoch{};
        StereoCameraCaptureStage stage{
            StereoCameraCaptureStage::kUnavailable
        };

        [[nodiscard]] bool accepted() const noexcept
        {
            return stage == StereoCameraCaptureStage::kReady && epoch != 0;
        }
    };

    [[nodiscard]] bool initializeStereoCameraReader() noexcept;
    [[nodiscard]] StereoCameraSnapshot captureStereoCameraSnapshot(
        std::uint64_t epoch) noexcept;
}
