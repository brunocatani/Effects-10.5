#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <span>

namespace effects_10_5::renderer
{
    enum class NativeHdrParameterField : std::size_t
    {
        k00,
        k04,
        k10,
        k14,
        k20,
        k24,
        k28,
        k2C,
        k30,
        k34,
        k38,
        k3C,
        k58,
        k5C,
        k60,
        k64,
        kCount,
    };

    constexpr std::size_t kNativeHdrParameterByteCount = 0x68;
    constexpr std::array<
        std::size_t,
        static_cast<std::size_t>(NativeHdrParameterField::kCount)>
        kNativeHdrParameterOffsets{
        0x00,
        0x04,
        0x10,
        0x14,
        0x20,
        0x24,
        0x28,
        0x2C,
        0x30,
        0x34,
        0x38,
        0x3C,
        0x58,
        0x5C,
        0x60,
        0x64,
    };

    struct NativeHdrParameterValues
    {
        std::array<float, kNativeHdrParameterOffsets.size()> values{};

        [[nodiscard]] constexpr float get(
            const NativeHdrParameterField field) const noexcept
        {
            return values[static_cast<std::size_t>(field)];
        }
    };

    enum class HdrParameterLayoutVerdict
    {
        kAccepted,
        kBufferTooSmall,
        kNonFiniteValue,
    };

    struct HdrParameterLayoutInspection
    {
        HdrParameterLayoutVerdict verdict{
            HdrParameterLayoutVerdict::kBufferTooSmall
        };
        NativeHdrParameterValues parameters{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == HdrParameterLayoutVerdict::kAccepted;
        }
    };

    [[nodiscard]] inline HdrParameterLayoutInspection
        inspectNativeHdrParameterBytes(
            const std::span<const std::byte> bytes) noexcept
    {
        HdrParameterLayoutInspection result{};
        if (bytes.size() < kNativeHdrParameterByteCount) {
            return result;
        }

        for (std::size_t index = 0;
             index < kNativeHdrParameterOffsets.size();
             ++index) {
            float value = 0.0F;
            std::memcpy(
                &value,
                bytes.data() + kNativeHdrParameterOffsets[index],
                sizeof(value));
            if (!std::isfinite(value)) {
                result.verdict =
                    HdrParameterLayoutVerdict::kNonFiniteValue;
                return result;
            }
            result.parameters.values[index] = value;
        }

        result.verdict = HdrParameterLayoutVerdict::kAccepted;
        return result;
    }
}
