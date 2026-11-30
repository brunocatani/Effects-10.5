#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace effects_10_5::renderer
{
    enum class WaterShaderTransformFailure : std::uint8_t
    {
        kNone,
        kInvalidOriginalIdentity,
        kInvalidContainer,
        kInvalidTemplate,
        kOriginalContractChanged,
        kBuildFailed,
        kOutOfMemory
    };

    [[nodiscard]] bool transformWaterReflectionShader(
        std::span<const std::byte> original,
        std::span<const std::byte> sampleTemplate,
        std::span<const std::byte> blendTemplate,
        std::vector<std::byte>& transformed,
        WaterShaderTransformFailure& failure) noexcept;

    [[nodiscard]] bool transformFarWaterReflectionShader(
        std::span<const std::byte> original,
        std::span<const std::byte> sampleTemplate,
        std::span<const std::byte> blendTemplate,
        std::vector<std::byte>& transformed,
        WaterShaderTransformFailure& failure) noexcept;
}
