#pragma once

#include "profile/FalloutParameterBridge.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace effects_10_5::profile
{
    inline constexpr std::uint64_t kEffects11TimerPhaseMilliseconds =
        0x01000000ULL;
    inline constexpr std::uint32_t kEffects11TimerFramePeriod = 10000U;
    inline constexpr double kEffects11FrameAverageHistory =
        static_cast<double>(0.95F);
    inline constexpr double kEffects11FrameAverageSample =
        static_cast<double>(0.05F);
    inline constexpr float kEffects11MinimumFrameSeconds = 0.0001F;
    inline constexpr float kEffects11MaximumFrameSeconds = 10.0F;

    enum class Effects11FrameBridgeVerdict : std::uint8_t
    {
        kAccepted,
        kInvalidEyeDimensions,
        kInvalidScreenSize,
        kInvalidFrameTime,
        kInvalidAverageFrameTime,
    };

    struct Effects11CommonFrame final
    {
        EffectFloat4 sourceSize{};
        EffectFloat4 dynamicScaling{};
        EffectFloat4 timer{};
        float adaptiveQuality{};
    };

    struct Effects11FrameBridgeInspection final
    {
        Effects11FrameBridgeVerdict verdict{
            Effects11FrameBridgeVerdict::kInvalidEyeDimensions
        };
        Effects11CommonFrame frame{};
        double nextAverageFrameSeconds{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == Effects11FrameBridgeVerdict::kAccepted;
        }
    };

    [[nodiscard]] inline Effects11FrameBridgeInspection
        buildEffects11CommonFrame(
            const EffectFloat4& screenSize,
            const std::uint32_t eyeWidth,
            const std::uint32_t eyeHeight,
            const std::uint64_t absoluteMilliseconds,
            const std::uint64_t deltaMilliseconds,
            const std::uint32_t frameSequence,
            const double frameDeltaSeconds,
            const double previousAverageFrameSeconds) noexcept
    {
        Effects11FrameBridgeInspection result{};
        if (eyeWidth == 0 || eyeHeight == 0) {
            return result;
        }
        if (!std::isfinite(screenSize.x) ||
            !std::isfinite(screenSize.y) ||
            !std::isfinite(screenSize.z) ||
            !std::isfinite(screenSize.w)) {
            result.verdict =
                Effects11FrameBridgeVerdict::kInvalidScreenSize;
            return result;
        }
        if (!std::isfinite(previousAverageFrameSeconds) ||
            previousAverageFrameSeconds < 0.0) {
            result.verdict =
                Effects11FrameBridgeVerdict::kInvalidAverageFrameTime;
            return result;
        }
        if (!std::isfinite(frameDeltaSeconds) ||
            frameDeltaSeconds < 0.0) {
            result.verdict =
                Effects11FrameBridgeVerdict::kInvalidFrameTime;
            return result;
        }

        const auto timerPhase = absoluteMilliseconds &
            (kEffects11TimerPhaseMilliseconds - 1ULL);
        const auto deltaSeconds =
            static_cast<float>(deltaMilliseconds) * 0.001F;
        result.nextAverageFrameSeconds =
            previousAverageFrameSeconds * kEffects11FrameAverageHistory +
            frameDeltaSeconds * kEffects11FrameAverageSample;
        const auto clampedAverageFrameSeconds = std::clamp(
            static_cast<float>(result.nextAverageFrameSeconds),
            kEffects11MinimumFrameSeconds,
            kEffects11MaximumFrameSeconds);
        result.frame.sourceSize = screenSize;
        result.frame.dynamicScaling = {
            1.0F,
            1.0F,
            static_cast<float>(eyeWidth),
            static_cast<float>(eyeHeight),
        };
        result.frame.timer = {
            static_cast<float>(timerPhase) /
                static_cast<float>(kEffects11TimerPhaseMilliseconds),
            1.0F / clampedAverageFrameSeconds,
            static_cast<float>(
                frameSequence % kEffects11TimerFramePeriod),
            deltaSeconds,
        };
        // Zero is ENB's full-quality endpoint. Effects 10.5 currently has no
        // dynamic quality reducer, so a stable full-quality value is the only
        // truthful host value.
        result.frame.adaptiveQuality = 0.0F;
        result.verdict = Effects11FrameBridgeVerdict::kAccepted;
        return result;
    }
}
