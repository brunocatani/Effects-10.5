#include "renderer/RGameLutModel.h"

#include <array>
#include <cstdlib>
#include <iostream>

namespace
{
    void require(const bool condition, const char* message)
    {
        if (!condition) {
            std::cerr << message << '\n';
            std::exit(EXIT_FAILURE);
        }
    }
}

int main()
{
    constexpr std::array message{
        std::byte{ '1' },
        std::byte{ '2' },
        std::byte{ '3' },
        std::byte{ '4' },
        std::byte{ '5' },
        std::byte{ '6' },
        std::byte{ '7' },
        std::byte{ '8' },
        std::byte{ '9' },
    };
    static_assert(
        effects_10_5::renderer::calculateEnbShaderKey(message) ==
        0x340BC6D9U);
    require(
        effects_10_5::renderer::isRGameLutShaderKey(0x7F7FD19FU),
        "Active FO4VR RGameLUT shader key was rejected");
    require(
        effects_10_5::renderer::isRGameLutShaderKey(0x137DC1C8U),
        "Legacy ENB RGameLUT shader key was rejected");
    require(
        !effects_10_5::renderer::isRGameLutShaderKey(0x340BC6D9U),
        "Unrelated shader key was accepted as RGameLUT");
    return EXIT_SUCCESS;
}
