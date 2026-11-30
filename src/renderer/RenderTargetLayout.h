#pragma once

#include <cstdint>
#include <limits>

namespace effects_10_5::renderer
{
    inline constexpr std::uintptr_t kRenderTargetRegistryRva = 0x038AC010;
    inline constexpr std::uintptr_t kRendererResourcePoolRva = 0x06239340;

    inline constexpr std::uintptr_t kTargetResourceIndexOffset = 0x13BC;
    inline constexpr std::uintptr_t kResourceRecordStride = 0x30;
    inline constexpr std::uintptr_t kPrimaryTextureOffset = 0x0A68;
    inline constexpr std::uintptr_t kAlternateTextureOffset = 0x0A70;
    inline constexpr std::uintptr_t kRenderTargetViewOffset = 0x0A78;
    inline constexpr std::uintptr_t kShaderResourceViewOffset = 0x0A80;
    inline constexpr std::uintptr_t kAlternateShaderResourceViewOffset =
        0x0A88;
    inline constexpr std::uintptr_t kUnorderedAccessViewOffset = 0x0A90;

    [[nodiscard]] constexpr bool calculateTargetMapAddress(
        const std::uintptr_t registry,
        const std::uint32_t target,
        std::uintptr_t& address) noexcept
    {
        constexpr auto max = std::numeric_limits<std::uintptr_t>::max();
        const auto targetOffset =
            static_cast<std::uintptr_t>(target) * sizeof(std::int32_t);
        if (registry > max - kTargetResourceIndexOffset ||
            registry + kTargetResourceIndexOffset > max - targetOffset) {
            return false;
        }

        address = registry + kTargetResourceIndexOffset + targetOffset;
        return true;
    }

    [[nodiscard]] constexpr bool calculateResourceFieldAddress(
        const std::uintptr_t resourcePool,
        const std::int32_t resourceIndex,
        const std::uintptr_t fieldOffset,
        std::uintptr_t& address) noexcept
    {
        if (resourceIndex < 0) {
            return false;
        }

        constexpr auto max = std::numeric_limits<std::uintptr_t>::max();
        const auto index = static_cast<std::uintptr_t>(resourceIndex);
        if (index > (max - fieldOffset) / kResourceRecordStride) {
            return false;
        }

        const auto recordOffset =
            (index * kResourceRecordStride) + fieldOffset;
        if (resourcePool > max - recordOffset) {
            return false;
        }

        address = resourcePool + recordOffset;
        return true;
    }
}
