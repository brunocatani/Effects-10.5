#include "renderer/HdrParameterLayout.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <limits>

namespace
{
    [[nodiscard]] bool expect(
        const bool condition,
        const char* message) noexcept
    {
        if (!condition) {
            std::cerr << "FAIL: " << message << '\n';
        }
        return condition;
    }

    void writeFloat(
        std::array<
            std::byte,
            effects_10_5::renderer::kNativeHdrParameterByteCount>& bytes,
        const std::size_t offset,
        const float value) noexcept
    {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }
}

int main()
{
    using namespace effects_10_5::renderer;

    bool passed = true;
    std::array<std::byte, kNativeHdrParameterByteCount> bytes{};
    for (std::size_t index = 0;
         index < kNativeHdrParameterOffsets.size();
         ++index) {
        writeFloat(
            bytes,
            kNativeHdrParameterOffsets[index],
            static_cast<float>(index) + 0.25F);
    }

    const auto accepted = inspectNativeHdrParameterBytes(bytes);
    passed &= expect(accepted.accepted(), "valid block must be accepted");
    for (std::size_t index = 0;
         index < kNativeHdrParameterOffsets.size();
         ++index) {
        passed &= expect(
            accepted.parameters.values[index] ==
                static_cast<float>(index) + 0.25F,
            "verified offset must preserve its float value");
    }

    const std::span<const std::byte> shortBytes{
        bytes.data(),
        bytes.size() - 1,
    };
    passed &= expect(
        inspectNativeHdrParameterBytes(shortBytes).verdict ==
            HdrParameterLayoutVerdict::kBufferTooSmall,
        "short block must be rejected");

    writeFloat(
        bytes,
        kNativeHdrParameterOffsets[7],
        std::numeric_limits<float>::quiet_NaN());
    passed &= expect(
        inspectNativeHdrParameterBytes(bytes).verdict ==
            HdrParameterLayoutVerdict::kNonFiniteValue,
        "non-finite verified field must be rejected");

    if (!passed) {
        return 1;
    }
    std::cout << "HDR parameter layout tests passed\n";
    return 0;
}
