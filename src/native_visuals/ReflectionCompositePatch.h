#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace effects_10_5::native_visuals
{
    // Correct the cubemap direction in each exact FO4VR DFComposite shader.
    [[nodiscard]] bool patchStockReflectionCompositeSurfaceAnchoredCubemap(
        std::span<const std::byte> stockBytecode,
        std::vector<std::byte>& patchedBytecode) noexcept;

}
