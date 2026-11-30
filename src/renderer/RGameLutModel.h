#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace effects_10_5::renderer
{
    inline constexpr std::uint32_t kRGameLutShaderKey = 0x7F7FD19FU;
    inline constexpr std::uint32_t kLegacyRGameLutShaderKey = 0x137DC1C8U;

    [[nodiscard]] constexpr std::uint32_t calculateEnbShaderKey(
        const std::span<const std::byte> bytecode) noexcept
    {
        constexpr std::uint32_t polynomial = 0xEDB88320U;
        std::uint32_t key = 0xFFFFFFFFU;
        for (const auto value : bytecode) {
            key ^= std::to_integer<std::uint8_t>(value);
            for (std::uint32_t bit = 0; bit < 8; ++bit) {
                const auto mask = 0U - (key & 1U);
                key = (key >> 1U) ^ (polynomial & mask);
            }
        }
        return key;
    }

    [[nodiscard]] constexpr bool isRGameLutShaderKey(
        const std::uint32_t key) noexcept
    {
        return key == kRGameLutShaderKey ||
            key == kLegacyRGameLutShaderKey;
    }
}
