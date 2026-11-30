#pragma once

#include <cstdint>

struct ID3D11DepthStencilView;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace effects_10_5::native_visuals
{
    struct FocusShadowResourceFixSnapshot
    {
        std::uint64_t exactTargetsObserved{};
        std::uint64_t viewsCreated{};
        std::uint64_t createFailures{};
        std::uint64_t lockDrops{};
        std::uint64_t bindingAttempts{};
        std::uint64_t bindingsApplied{};
        std::uint64_t bindingsAlreadyCorrect{};
        std::uint64_t bindingsUnavailable{};
        std::uint64_t bindingsRestored{};
        std::uint32_t lastCreateResult{};
        std::uintptr_t resourceIdentity{};
    };

    // Called only from the exact focus-frustum map-task scope. The function
    // validates the native map shape and retains one full-array R16_UNORM SRV
    // for the typeless focus depth resource. A stable resource is a no-op.
    void observeExactFocusShadowMapTarget(
        ID3D11DepthStencilView* depthTarget) noexcept;

    // Temporarily replaces PS t5 for one exact stock focus-shadow draw and
    // restores the prior binding in the destructor. Bethesda's state cache is
    // therefore identical before and after the draw.
    class ScopedFocusShadowMapBinding final
    {
    public:
        ScopedFocusShadowMapBinding(
            ID3D11DeviceContext* context,
            bool enabled) noexcept;
        ~ScopedFocusShadowMapBinding() noexcept;

        ScopedFocusShadowMapBinding(
            const ScopedFocusShadowMapBinding&) = delete;
        ScopedFocusShadowMapBinding& operator=(
            const ScopedFocusShadowMapBinding&) = delete;
        ScopedFocusShadowMapBinding(
            ScopedFocusShadowMapBinding&&) = delete;
        ScopedFocusShadowMapBinding& operator=(
            ScopedFocusShadowMapBinding&&) = delete;

    private:
        ID3D11DeviceContext* context_{};
        ID3D11ShaderResourceView* original_{};
        bool applied_{};
    };

    [[nodiscard]] FocusShadowResourceFixSnapshot
        focusShadowResourceFixSnapshot() noexcept;
}
