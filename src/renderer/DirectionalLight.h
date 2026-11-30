#pragma once

#include <array>
#include <cstdint>

namespace effects_10_5::renderer
{
    enum class DirectionalLightCaptureStage : std::uint8_t
    {
        kUnavailable,
        kManager,
        kShadowRenderer,
        kShadowLight,
        kDirectionalLight,
        kDirection,
        kReady
    };

    struct DirectionalLightSnapshot final
    {
        std::array<float, 3> surfaceToLight{};
        float cascadeAgreement{};
        std::uint64_t epoch{};
        DirectionalLightCaptureStage stage{
            DirectionalLightCaptureStage::kUnavailable
        };

        [[nodiscard]] bool accepted() const noexcept
        {
            return stage == DirectionalLightCaptureStage::kReady &&
                epoch != 0;
        }
    };

    [[nodiscard]] bool initializeDirectionalLightReader() noexcept;
    [[nodiscard]] DirectionalLightSnapshot captureDirectionalLightSnapshot(
        std::uint64_t epoch) noexcept;
}
