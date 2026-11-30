#pragma once

#include "renderer/HdrParameterLayout.h"

#include <array>
#include <cstdint>

namespace effects_10_5::profile
{
    struct EffectFloat4
    {
        float x{};
        float y{};
        float z{};
        float w{};
    };

    struct FalloutEffectFrame
    {
        std::array<EffectFloat4, 7> params01{};
        EffectFloat4 screenSize{};
    };

    enum class FalloutParameterBridgeVerdict : std::uint8_t
    {
        kAccepted,
        kInvalidEyeDimensions,
    };

    struct FalloutParameterBridgeInspection
    {
        FalloutParameterBridgeVerdict verdict{
            FalloutParameterBridgeVerdict::kInvalidEyeDimensions
        };
        FalloutEffectFrame frame{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == FalloutParameterBridgeVerdict::kAccepted;
        }
    };

    [[nodiscard]] inline FalloutParameterBridgeInspection
        buildFalloutEffectFrame(
            const renderer::NativeHdrParameterValues& native,
            const std::uint32_t eyeWidth,
            const std::uint32_t eyeHeight) noexcept
    {
        FalloutParameterBridgeInspection result{};
        if (eyeWidth == 0 || eyeHeight == 0) {
            return result;
        }

        using Field = renderer::NativeHdrParameterField;
        auto p04 = native.get(Field::k04);
        if (p04 > 1.0F) {
            p04 = 0.02F;
        }

        result.frame.params01[1] = {
            native.get(Field::k10),
            native.get(Field::k14),
            native.get(Field::k20),
            p04,
        };
        result.frame.params01[2] = {
            native.get(Field::k24),
            0.0F,
            native.get(Field::k2C),
            native.get(Field::k28),
        };
        result.frame.params01[3] = {
            native.get(Field::k34),
            native.get(Field::k38),
            native.get(Field::k30),
            native.get(Field::k3C),
        };
        result.frame.params01[4] = {
            1.0F,
            1.0F,
            1.0F,
            1.0F,
        };
        if (native.get(Field::k58) > 0.0F) {
            result.frame.params01[5] = {
                native.get(Field::k5C),
                native.get(Field::k60),
                native.get(Field::k64),
                native.get(Field::k58),
            };
        }

        const auto width = static_cast<float>(eyeWidth);
        const auto height = static_cast<float>(eyeHeight);
        const auto aspect = width / height;
        result.frame.screenSize = {
            width,
            1.0F / width,
            aspect,
            1.0F / aspect,
        };
        result.verdict = FalloutParameterBridgeVerdict::kAccepted;
        return result;
    }
}
