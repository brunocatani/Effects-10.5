#pragma once

#include "renderer/StereoLayout.h"

#include <d3d11.h>

#include <array>
#include <cstdint>

namespace effects_10_5::renderer
{
    inline constexpr std::uint32_t kEffectsEyeCount = 2;
    inline constexpr std::uint32_t kEffectsDownsampleSize = 1024;
    inline constexpr std::array<std::uint32_t, 7> kEffectsFixedTargetSizes{
        1024,
        512,
        256,
        128,
        64,
        32,
        16,
    };
    inline constexpr std::uint32_t kEffectsBaseCopiesPerCommittedFrame = 2;
    inline constexpr std::uint32_t
        kEffectsFallbackCommitCopiesPerCommittedFrame = 2;
    inline constexpr std::uint32_t kEffectsDepthDrawsPerCommittedFrame = 2;
    inline constexpr std::uint32_t
        kEffectsOriginalBloomCopiesPerCommittedFrame = 2;

    enum class EffectsExecutionPlanVerdict : std::uint8_t
    {
        kReady,
        kUnsupportedSource,
        kUnsupportedDestination,
        kMismatchedAtlases
    };

    struct EffectsExecutionPlan
    {
        EffectsExecutionPlanVerdict verdict{
            EffectsExecutionPlanVerdict::kUnsupportedSource
        };
        StereoLayoutVerdict sourceLayoutVerdict{
            StereoLayoutVerdict::kInvalidDimensions
        };
        StereoLayoutVerdict destinationLayoutVerdict{
            StereoLayoutVerdict::kInvalidDimensions
        };
        std::uint32_t atlasWidth{};
        std::uint32_t atlasHeight{};
        std::uint32_t eyeWidth{};
        std::uint32_t eyeHeight{};
        std::array<TextureCopyRegion, kEffectsEyeCount> extractionRegions{};
        std::array<std::uint32_t, kEffectsEyeCount> commitOffsetsX{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == EffectsExecutionPlanVerdict::kReady;
        }
    };

    [[nodiscard]] constexpr bool sameExecutionAtlasDescription(
        const D3D11_TEXTURE2D_DESC& left,
        const D3D11_TEXTURE2D_DESC& right) noexcept
    {
        return left.Width == right.Width &&
            left.Height == right.Height &&
            left.MipLevels == right.MipLevels &&
            left.ArraySize == right.ArraySize &&
            left.Format == right.Format &&
            left.SampleDesc.Count == right.SampleDesc.Count &&
            left.SampleDesc.Quality == right.SampleDesc.Quality &&
            left.Usage == right.Usage &&
            left.CPUAccessFlags == right.CPUAccessFlags &&
            left.MiscFlags == right.MiscFlags;
    }

    [[nodiscard]] constexpr EffectsExecutionPlan inspectEffectsExecutionPlan(
        const D3D11_TEXTURE2D_DESC& source,
        const D3D11_TEXTURE2D_DESC& destination) noexcept
    {
        const auto sourceLayout = inspectStereoLayout(source);
        if (!sourceLayout.accepted()) {
            return {
                .verdict = EffectsExecutionPlanVerdict::kUnsupportedSource,
                .sourceLayoutVerdict = sourceLayout.verdict,
            };
        }

        const auto destinationLayout = inspectStereoLayout(destination);
        if (!destinationLayout.accepted()) {
            return {
                .verdict =
                    EffectsExecutionPlanVerdict::kUnsupportedDestination,
                .sourceLayoutVerdict = sourceLayout.verdict,
                .destinationLayoutVerdict = destinationLayout.verdict,
            };
        }

        if (!sameExecutionAtlasDescription(source, destination) ||
            sourceLayout.eyeWidth != destinationLayout.eyeWidth ||
            sourceLayout.eyeHeight != destinationLayout.eyeHeight) {
            return {
                .verdict =
                    EffectsExecutionPlanVerdict::kMismatchedAtlases,
                .sourceLayoutVerdict = sourceLayout.verdict,
                .destinationLayoutVerdict = destinationLayout.verdict,
            };
        }

        return {
            .verdict = EffectsExecutionPlanVerdict::kReady,
            .sourceLayoutVerdict = sourceLayout.verdict,
            .destinationLayoutVerdict = destinationLayout.verdict,
            .atlasWidth = source.Width,
            .atlasHeight = source.Height,
            .eyeWidth = sourceLayout.eyeWidth,
            .eyeHeight = sourceLayout.eyeHeight,
            .extractionRegions = {
                sourceLayout.leftEye,
                sourceLayout.rightEye,
            },
            .commitOffsetsX = { 0, sourceLayout.eyeWidth },
        };
    }

    [[nodiscard]] constexpr const char* effectsExecutionPlanVerdictName(
        const EffectsExecutionPlanVerdict verdict) noexcept
    {
        switch (verdict) {
        case EffectsExecutionPlanVerdict::kReady:
            return "ready";
        case EffectsExecutionPlanVerdict::kUnsupportedSource:
            return "unsupported_source";
        case EffectsExecutionPlanVerdict::kUnsupportedDestination:
            return "unsupported_destination";
        case EffectsExecutionPlanVerdict::kMismatchedAtlases:
            return "mismatched_atlases";
        default:
            return "unknown";
        }
    }
}
