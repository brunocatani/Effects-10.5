#pragma once

#include <cstdint>

namespace effects_10_5::renderer
{
    enum class EffectKind : std::uint8_t
    {
        kOther,
        kHdrRaster,
        kHdrHybrid
    };

    [[nodiscard]] constexpr EffectKind classifyEffect(
        const std::uintptr_t effect,
        const std::uintptr_t hdrRaster,
        const std::uintptr_t hdrHybrid) noexcept
    {
        if (effect != 0 && effect == hdrRaster) {
            return EffectKind::kHdrRaster;
        }
        if (effect != 0 && effect == hdrHybrid) {
            return EffectKind::kHdrHybrid;
        }
        return EffectKind::kOther;
    }
}
