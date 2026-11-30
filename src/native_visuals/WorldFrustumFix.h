#pragma once

#include <cstdint>

namespace effects_10_5::native_visuals
{
    struct WorldFrustumFixSnapshot final
    {
        bool hookInstalled{};
        bool enabled{};
        std::uint64_t mainCameraCalls{};
        std::uint64_t extendedCalls{};
        std::uint64_t rejectedInputs{};
    };

    // Installs only while Effects 10.5 owns the initialized MinHook session.
    // The exact Fallout4VR 1.2.72 entry and its main-camera call contract are
    // validated before any hook is created.
    [[nodiscard]] bool installWorldFrustumFix() noexcept;
    [[nodiscard]] WorldFrustumFixSnapshot worldFrustumFixSnapshot() noexcept;
}
