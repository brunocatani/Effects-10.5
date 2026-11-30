#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

namespace effects_10_5::renderer
{
    struct LinearRgb final
    {
        float red{};
        float green{};
        float blue{};
    };

    [[nodiscard]] inline float decodeUnsignedFloat(
        const std::uint32_t bits,
        const std::uint32_t mantissaBits) noexcept
    {
        constexpr std::uint32_t exponentBits = 5;
        constexpr std::uint32_t exponentMask =
            (1U << exponentBits) - 1U;
        constexpr int exponentBias = 15;
        const auto mantissaMask = (1U << mantissaBits) - 1U;
        const auto mantissa = bits & mantissaMask;
        const auto exponent = (bits >> mantissaBits) & exponentMask;
        if (exponent == 0) {
            return std::ldexp(
                static_cast<float>(mantissa),
                1 - exponentBias - static_cast<int>(mantissaBits));
        }
        if (exponent == exponentMask) {
            return mantissa == 0 ?
                std::numeric_limits<float>::infinity() :
                std::numeric_limits<float>::quiet_NaN();
        }
        return std::ldexp(
            1.0F + static_cast<float>(mantissa) /
                static_cast<float>(1U << mantissaBits),
            static_cast<int>(exponent) - exponentBias);
    }

    [[nodiscard]] inline LinearRgb decodeR11G11B10(
        const std::uint32_t packed) noexcept
    {
        constexpr std::uint32_t elevenBitMask = 0x7FFU;
        constexpr std::uint32_t tenBitMask = 0x3FFU;
        return {
            decodeUnsignedFloat(packed & elevenBitMask, 6),
            decodeUnsignedFloat((packed >> 11U) & elevenBitMask, 6),
            decodeUnsignedFloat((packed >> 22U) & tenBitMask, 5),
        };
    }

    [[nodiscard]] inline float linearLuminance(
        const LinearRgb& value) noexcept
    {
        return value.red * 0.2126F + value.green * 0.7152F +
            value.blue * 0.0722F;
    }
}
