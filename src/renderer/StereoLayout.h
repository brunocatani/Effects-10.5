#pragma once

#include <d3d11.h>

#include <cstdint>

namespace effects_10_5::renderer
{
    enum class StereoLayoutVerdict : std::uint8_t
    {
        kReady,
        kInvalidDimensions,
        kUnsupportedResourceShape,
        kUnsupportedFormat,
        kUnsupportedSampling,
        kUnsupportedUsage,
        kMissingBindings
    };

    struct TextureCopyRegion
    {
        std::uint32_t left{};
        std::uint32_t top{};
        std::uint32_t front{};
        std::uint32_t right{};
        std::uint32_t bottom{};
        std::uint32_t back{};
    };

    struct StereoLayoutInspection
    {
        StereoLayoutVerdict verdict{ StereoLayoutVerdict::kInvalidDimensions };
        std::uint32_t eyeWidth{};
        std::uint32_t eyeHeight{};
        TextureCopyRegion leftEye{};
        TextureCopyRegion rightEye{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == StereoLayoutVerdict::kReady;
        }
    };

    [[nodiscard]] constexpr StereoLayoutInspection inspectStereoLayout(
        const D3D11_TEXTURE2D_DESC& description) noexcept
    {
        if (description.Width < 2 || (description.Width & 1U) != 0 ||
            description.Height == 0) {
            return { StereoLayoutVerdict::kInvalidDimensions };
        }
        if (description.MipLevels != 1 || description.ArraySize != 1) {
            return { StereoLayoutVerdict::kUnsupportedResourceShape };
        }
        if (description.Format != DXGI_FORMAT_R11G11B10_FLOAT) {
            return { StereoLayoutVerdict::kUnsupportedFormat };
        }
        if (description.SampleDesc.Count != 1 ||
            description.SampleDesc.Quality != 0) {
            return { StereoLayoutVerdict::kUnsupportedSampling };
        }
        if (description.Usage != D3D11_USAGE_DEFAULT ||
            description.CPUAccessFlags != 0 || description.MiscFlags != 0) {
            return { StereoLayoutVerdict::kUnsupportedUsage };
        }

        constexpr auto requiredBindings =
            D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET |
            D3D11_BIND_UNORDERED_ACCESS;
        if ((description.BindFlags & requiredBindings) != requiredBindings) {
            return { StereoLayoutVerdict::kMissingBindings };
        }

        const auto eyeWidth = description.Width / 2;
        const auto eyeHeight = description.Height;
        return {
            .verdict = StereoLayoutVerdict::kReady,
            .eyeWidth = eyeWidth,
            .eyeHeight = eyeHeight,
            .leftEye = { 0, 0, 0, eyeWidth, eyeHeight, 1 },
            .rightEye = {
                eyeWidth,
                0,
                0,
                description.Width,
                eyeHeight,
                1,
            },
        };
    }

    [[nodiscard]] constexpr const char* stereoLayoutVerdictName(
        const StereoLayoutVerdict verdict) noexcept
    {
        switch (verdict) {
        case StereoLayoutVerdict::kReady:
            return "ready";
        case StereoLayoutVerdict::kInvalidDimensions:
            return "invalid_dimensions";
        case StereoLayoutVerdict::kUnsupportedResourceShape:
            return "unsupported_resource_shape";
        case StereoLayoutVerdict::kUnsupportedFormat:
            return "unsupported_format";
        case StereoLayoutVerdict::kUnsupportedSampling:
            return "unsupported_sampling";
        case StereoLayoutVerdict::kUnsupportedUsage:
            return "unsupported_usage";
        case StereoLayoutVerdict::kMissingBindings:
            return "missing_bindings";
        default:
            return "unknown";
        }
    }
}
