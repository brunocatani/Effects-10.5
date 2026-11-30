#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace effects_10_5::renderer
{
    enum class ComplexParallaxContract : std::uint8_t
    {
        kLandscapeFourLayer,
        kLandscapeFourLayerLodBlend,
        kInstancedLandscapeFourLayerLodBlend,
        kMeshParallax,
        kMeshParallaxVertexColor,
        kCount
    };

    struct OriginalParallaxShaderIdentity final
    {
        std::size_t bytecodeLength{};
        std::array<std::byte, 16> dxbcChecksum{};
    };

    inline constexpr std::array<OriginalParallaxShaderIdentity,
        static_cast<std::size_t>(ComplexParallaxContract::kCount)>
        kOriginalParallaxShaderIdentities{
            OriginalParallaxShaderIdentity{
                .bytecodeLength = 5632,
                .dxbcChecksum = {
                    std::byte{ 0x60 }, std::byte{ 0x48 },
                    std::byte{ 0x32 }, std::byte{ 0x66 },
                    std::byte{ 0x00 }, std::byte{ 0xE5 },
                    std::byte{ 0xA2 }, std::byte{ 0x6D },
                    std::byte{ 0xDB }, std::byte{ 0xFA },
                    std::byte{ 0x65 }, std::byte{ 0x16 },
                    std::byte{ 0x6D }, std::byte{ 0x0C },
                    std::byte{ 0x08 }, std::byte{ 0x54 },
                },
            },
            OriginalParallaxShaderIdentity{
                .bytecodeLength = 7020,
                .dxbcChecksum = {
                    std::byte{ 0x95 }, std::byte{ 0xB7 },
                    std::byte{ 0x4A }, std::byte{ 0xBA },
                    std::byte{ 0x9C }, std::byte{ 0x1B },
                    std::byte{ 0xEC }, std::byte{ 0xD8 },
                    std::byte{ 0xF7 }, std::byte{ 0x2E },
                    std::byte{ 0xA6 }, std::byte{ 0xAD },
                    std::byte{ 0xEF }, std::byte{ 0x4C },
                    std::byte{ 0xD4 }, std::byte{ 0x33 },
                },
            },
            OriginalParallaxShaderIdentity{
                .bytecodeLength = 7204,
                .dxbcChecksum = {
                    std::byte{ 0x61 }, std::byte{ 0xCC },
                    std::byte{ 0x59 }, std::byte{ 0xEB },
                    std::byte{ 0x16 }, std::byte{ 0x52 },
                    std::byte{ 0x8E }, std::byte{ 0xA2 },
                    std::byte{ 0x9E }, std::byte{ 0xE6 },
                    std::byte{ 0x14 }, std::byte{ 0x9F },
                    std::byte{ 0xC7 }, std::byte{ 0x8D },
                    std::byte{ 0xD0 }, std::byte{ 0x46 },
                },
            },
            OriginalParallaxShaderIdentity{
                .bytecodeLength = 4448,
                .dxbcChecksum = {
                    std::byte{ 0x5B }, std::byte{ 0x74 },
                    std::byte{ 0x29 }, std::byte{ 0xBF },
                    std::byte{ 0x58 }, std::byte{ 0x93 },
                    std::byte{ 0x46 }, std::byte{ 0xC9 },
                    std::byte{ 0x77 }, std::byte{ 0x7E },
                    std::byte{ 0x2B }, std::byte{ 0xBC },
                    std::byte{ 0xD0 }, std::byte{ 0x55 },
                    std::byte{ 0x36 }, std::byte{ 0xB9 },
                },
            },
            OriginalParallaxShaderIdentity{
                .bytecodeLength = 4524,
                .dxbcChecksum = {
                    std::byte{ 0xC8 }, std::byte{ 0x58 },
                    std::byte{ 0x4F }, std::byte{ 0x92 },
                    std::byte{ 0x9F }, std::byte{ 0x5F },
                    std::byte{ 0x19 }, std::byte{ 0x50 },
                    std::byte{ 0xDD }, std::byte{ 0x5E },
                    std::byte{ 0xC3 }, std::byte{ 0x11 },
                    std::byte{ 0x7F }, std::byte{ 0x3F },
                    std::byte{ 0x94 }, std::byte{ 0x23 },
                },
            },
        };

    [[nodiscard]] inline bool hasDxbcHeader(
        const std::span<const std::byte> bytecode) noexcept
    {
        return bytecode.size() >= 20 &&
            bytecode[0] == std::byte{ 'D' } &&
            bytecode[1] == std::byte{ 'X' } &&
            bytecode[2] == std::byte{ 'B' } &&
            bytecode[3] == std::byte{ 'C' };
    }

    [[nodiscard]] inline bool matchesOriginalParallaxShader(
        const std::span<const std::byte> bytecode,
        ComplexParallaxContract& contract) noexcept
    {
        if (!hasDxbcHeader(bytecode)) {
            return false;
        }
        for (std::size_t index = 0;
             index < kOriginalParallaxShaderIdentities.size();
             ++index) {
            const auto& identity = kOriginalParallaxShaderIdentities[index];
            if (bytecode.size() != identity.bytecodeLength) {
                continue;
            }
            const auto checksum = bytecode.subspan(4, 16);
            if (std::equal(
                    checksum.begin(),
                    checksum.end(),
                    identity.dxbcChecksum.begin())) {
                contract = static_cast<ComplexParallaxContract>(index);
                return true;
            }
        }
        return false;
    }

    struct alignas(16) ComplexParallaxConstants final
    {
        float parallaxDepth{};
        float minimumSteps{};
        float maximumSteps{};
        float grazingClamp{};
        float fadeStart{};
        float fadeEnd{};
        std::array<float, 2> padding{};
    };
    static_assert(sizeof(ComplexParallaxConstants) == 32);

    [[nodiscard]] inline ComplexParallaxConstants
        complexParallaxConstantsForQuality(const std::int32_t quality) noexcept
    {
        const auto selected = std::clamp(quality, 0, 2);
        constexpr std::array<float, 3> minimumSteps{ 8.0F, 12.0F, 16.0F };
        constexpr std::array<float, 3> maximumSteps{ 12.0F, 20.0F, 28.0F };
        return {
            .parallaxDepth = 0.035F,
            .minimumSteps = minimumSteps[static_cast<std::size_t>(selected)],
            .maximumSteps = maximumSteps[static_cast<std::size_t>(selected)],
            .grazingClamp = 0.18F,
            .fadeStart = 2048.0F,
            .fadeEnd = 8192.0F,
        };
    }

    // The FO4VR landscape VS exports the tangent-to-view transform as three
    // TEXCOORD rows. Converting a view-space ray to tangent space therefore
    // requires the transpose, not three dot products against those rows.
    [[nodiscard]] inline std::array<float, 3>
        transformViewDirectionToTangentSpace(
            const std::array<std::array<float, 3>, 3>& tangentToViewRows,
            const std::array<float, 3>& viewDirection) noexcept
    {
        return {
            viewDirection[0] * tangentToViewRows[0][0] +
                viewDirection[1] * tangentToViewRows[1][0] +
                viewDirection[2] * tangentToViewRows[2][0],
            viewDirection[0] * tangentToViewRows[0][1] +
                viewDirection[1] * tangentToViewRows[1][1] +
                viewDirection[2] * tangentToViewRows[2][1],
            viewDirection[0] * tangentToViewRows[0][2] +
                viewDirection[1] * tangentToViewRows[1][2] +
                viewDirection[2] * tangentToViewRows[2][2],
        };
    }

    [[nodiscard]] inline float complexParallaxDepthFromHeight(
        const float height) noexcept
    {
        return 1.0F - std::clamp(height, 0.0F, 1.0F);
    }
}
