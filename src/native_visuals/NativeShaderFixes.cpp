#include "PCH.h"

#include "native_visuals/NativeShaderFixes.h"

#include "NativeSaoBlurHCS.h"
#include "NativeSaoRawAOCS.h"

#include <array>
#include <cstring>

namespace effects_10_5::native_visuals
{
    namespace
    {
        struct ShaderIdentity final
        {
            std::size_t size{};
            std::array<std::uint32_t, 4> checksum{};
        };

        constexpr ShaderIdentity kSaoRawAoIdentity{
            3892,
            { 0xE73D9A26U, 0x0C9AFE98U, 0xF628F975U, 0x0E5F8AEFU },
        };
        constexpr ShaderIdentity kSaoBlurIdentity{
            2324,
            { 0x41398F0AU, 0x77BA0310U, 0xAF299CBCU, 0xE9D4C63CU },
        };
        constexpr ShaderIdentity kFocusShadowIdentity{
            19504,
            { 0x6C19C7D4U, 0xFF8FE5A6U, 0x94E7B9E2U, 0xC02418F2U },
        };

        [[nodiscard]] bool matches(
            const void* bytecode,
            const std::size_t bytecodeLength,
            const ShaderIdentity& identity) noexcept
        {
            if (!bytecode || bytecodeLength != identity.size ||
                bytecodeLength < 20U ||
                std::memcmp(bytecode, "DXBC", 4) != 0) {
                return false;
            }
            std::array<std::uint32_t, 4> checksum{};
            std::memcpy(
                checksum.data(),
                static_cast<const std::byte*>(bytecode) + 4U,
                sizeof(checksum));
            return checksum == identity.checksum;
        }
    }

    NativeShaderSelection selectNativeComputeShader(
        const void* bytecode,
        const std::size_t bytecodeLength) noexcept
    {
        if (matches(bytecode, bytecodeLength, kSaoRawAoIdentity)) {
            return {
                effects_10_5_native_sao_raw_ao_cs,
                sizeof(effects_10_5_native_sao_raw_ao_cs),
                NativeShaderFix::kSaoRawAo,
                true,
            };
        }
        if (matches(bytecode, bytecodeLength, kSaoBlurIdentity)) {
            return {
                effects_10_5_native_sao_blur_h_cs,
                sizeof(effects_10_5_native_sao_blur_h_cs),
                NativeShaderFix::kSaoHorizontalBlur,
                true,
            };
        }
        return { bytecode, bytecodeLength };
    }

    bool isStockFocusShadowPixelShader(
        const void* bytecode,
        const std::size_t bytecodeLength) noexcept
    {
        return matches(bytecode, bytecodeLength, kFocusShadowIdentity);
    }
}
