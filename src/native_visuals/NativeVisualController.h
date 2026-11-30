#pragma once

#include <cstdint>

namespace effects_10_5::native_visuals
{
    struct NativeVisualControllerSnapshot final
    {
        bool contractValid{};
        bool monitorStarted{};
        std::uint64_t policyApplications{};
        std::uint64_t screenSpacePolicyApplies{};
        std::uint64_t nativePropertyRefreshes{};
        bool screenSpaceEffectSyncPending{};
        bool nativePropertyRefreshPending{};
    };

    [[nodiscard]] bool startNativeVisualController() noexcept;
    [[nodiscard]] bool extendedWorldFarPlaneEnabled() noexcept;
    [[nodiscard]] NativeVisualControllerSnapshot
        nativeVisualControllerSnapshot() noexcept;
}
