#pragma once

#include <cstddef>
#include <cstdint>

namespace effects_10_5::native_visuals
{
    enum class NativeShaderFix : std::uint8_t
    {
        kNone,
        kSaoRawAo,
        kSaoHorizontalBlur
    };

    struct NativeShaderSelection final
    {
        const void* data{};
        std::size_t size{};
        NativeShaderFix fix{ NativeShaderFix::kNone };
        bool replacementReady{};

        [[nodiscard]] bool targeted() const noexcept
        {
            return fix != NativeShaderFix::kNone;
        }
    };

    [[nodiscard]] NativeShaderSelection selectNativeComputeShader(
        const void* bytecode,
        std::size_t bytecodeLength) noexcept;
    [[nodiscard]] bool isStockFocusShadowPixelShader(
        const void* bytecode,
        std::size_t bytecodeLength) noexcept;
}
