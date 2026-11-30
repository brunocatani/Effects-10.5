#include "renderer/ComplexParallaxModel.h"

#include <array>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace
{
    void require(const bool condition, const char* message)
    {
        if (!condition) {
            std::cerr << message << '\n';
            std::exit(1);
        }
    }
}

int main()
{
    using namespace effects_10_5::renderer;

    for (std::size_t index = 0;
         index < kOriginalParallaxShaderIdentities.size();
         ++index) {
        const auto& identity = kOriginalParallaxShaderIdentities[index];
        std::vector<std::byte> bytecode(identity.bytecodeLength);
        bytecode[0] = std::byte{ 'D' };
        bytecode[1] = std::byte{ 'X' };
        bytecode[2] = std::byte{ 'B' };
        bytecode[3] = std::byte{ 'C' };
        std::copy(
            identity.dxbcChecksum.begin(),
            identity.dxbcChecksum.end(),
            bytecode.begin() + 4);
        ComplexParallaxContract contract{};
        require(matchesOriginalParallaxShader(bytecode, contract),
            "exact parallax shader identity was not recognized");
        require(static_cast<std::size_t>(contract) == index,
            "parallax shader identity selected the wrong contract");

        bytecode[4] ^= std::byte{ 0x01 };
        require(!matchesOriginalParallaxShader(bytecode, contract),
            "altered DXBC checksum was accepted");
    }

    std::array<std::byte, 20> malformed{};
    ComplexParallaxContract contract{};
    require(!matchesOriginalParallaxShader(malformed, contract),
        "non-DXBC input was accepted");

    const auto low = complexParallaxConstantsForQuality(-10);
    const auto medium = complexParallaxConstantsForQuality(1);
    const auto high = complexParallaxConstantsForQuality(99);
    require(low.minimumSteps == 8.0F && low.maximumSteps == 12.0F,
        "low complex-parallax quality mapping changed");
    require(medium.minimumSteps == 12.0F && medium.maximumSteps == 20.0F,
        "medium complex-parallax quality mapping changed");
    require(high.minimumSteps == 16.0F && high.maximumSteps == 28.0F,
        "high complex-parallax quality mapping changed");
    require(low.parallaxDepth > 0.0F && low.fadeEnd > low.fadeStart,
        "complex-parallax constants are not physically bounded");

    constexpr std::array identityRows{
        std::array{ 1.0F, 0.0F, 0.0F },
        std::array{ 0.0F, 1.0F, 0.0F },
        std::array{ 0.0F, 0.0F, 1.0F },
    };
    constexpr std::array viewX{ 1.0F, 0.0F, 0.0F };
    const auto identityResult = transformViewDirectionToTangentSpace(
        identityRows,
        viewX);
    require(identityResult == viewX,
        "identity TBN rows changed the view direction");

    constexpr std::array quarterTurnRows{
        std::array{ 0.0F, -1.0F, 0.0F },
        std::array{ 1.0F, 0.0F, 0.0F },
        std::array{ 0.0F, 0.0F, 1.0F },
    };
    const auto rotatedResult = transformViewDirectionToTangentSpace(
        quarterTurnRows,
        viewX);
    require(rotatedResult == std::array{ 0.0F, -1.0F, 0.0F },
        "FO4VR TBN rows were used without the required transpose");
    require(complexParallaxDepthFromHeight(1.0F) == 0.0F &&
            complexParallaxDepthFromHeight(0.0F) == 1.0F &&
            complexParallaxDepthFromHeight(0.25F) == 0.75F,
        "landscape elevation alpha was not inverted into ray depth");
    return 0;
}
