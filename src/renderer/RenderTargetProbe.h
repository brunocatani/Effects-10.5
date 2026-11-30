#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstdint>

namespace effects_10_5::renderer
{
    enum class RenderTargetRole : std::uint8_t
    {
        kHdrSource,
        kHdrDestination,
        kNativeScratch49,
        kNativeScratch4A,
        kNativeScratch4B,
        kNativeAdaptedLight,
        kCount
    };

    enum class RenderTargetProbeVerdict : std::uint8_t
    {
        kReady,
        kNoExecutableImage,
        kUnexpectedAccessorSignature,
        kUnexpectedCreationSignature,
        kUnexpectedCleanupSignature,
        kUnexpectedAdaptationLightWitness,
        kUnexpectedAdaptationCompositeWitness,
        kAdaptationWitnessDisagreement,
        kAdaptationWrapperUnavailable,
        kRegistryUnavailable,
        kResourcePoolUnavailable
    };

    struct RenderTargetProbeInspection
    {
        RenderTargetProbeVerdict verdict{
            RenderTargetProbeVerdict::kNoExecutableImage
        };
        std::uintptr_t imageBase{};
        std::uintptr_t adaptedLightWrapper{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == RenderTargetProbeVerdict::kReady;
        }
    };

    struct RenderTargetResources
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>
            shaderResourceView;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> renderTargetView;
        std::int32_t resourceIndex{ -1 };
    };

    struct RenderTargetDescriptor
    {
        RenderTargetRole role{};
        std::uint32_t target{};
        std::int32_t resourceIndex{ -1 };
        std::uintptr_t texture{};
        std::uintptr_t alternateTexture{};
        std::uintptr_t shaderResourceView{};
        std::uintptr_t alternateShaderResourceView{};
        std::uintptr_t renderTargetView{};
        std::uintptr_t unorderedAccessView{};
        D3D11_TEXTURE2D_DESC textureDescription{};
        D3D11_SHADER_RESOURCE_VIEW_DESC shaderResourceDescription{};
        D3D11_RENDER_TARGET_VIEW_DESC renderTargetDescription{};
        D3D11_UNORDERED_ACCESS_VIEW_DESC unorderedAccessDescription{};
        bool hasShaderResourceDescription{};
        bool hasRenderTargetDescription{};
        bool hasUnorderedAccessDescription{};
    };

    struct RenderTargetProbeSnapshot
    {
        std::array<RenderTargetDescriptor,
            static_cast<std::size_t>(RenderTargetRole::kCount)>
            targets{};
        std::uint32_t capturedMask{};
        std::uint64_t captureFailures{};
    };

    class RenderTargetProbe final
    {
    public:
        [[nodiscard]] static RenderTargetProbe& get() noexcept;

        [[nodiscard]] RenderTargetProbeInspection initialize() noexcept;
        void captureAfterHdrDispatch(
            std::uint32_t sourceTarget,
            std::uint32_t destinationTarget) noexcept;
        [[nodiscard]] bool acquireTargetResources(
            std::uint32_t target,
            RenderTargetResources& resources,
            bool acquireRenderTargetView = false) const noexcept;
        [[nodiscard]] bool acquireAdaptedLightResources(
            std::uint32_t& target,
            RenderTargetResources& resources) const noexcept;
        [[nodiscard]] RenderTargetProbeSnapshot snapshot() const noexcept;
        void reportNewCaptures() noexcept;

        RenderTargetProbe(const RenderTargetProbe&) = delete;
        RenderTargetProbe& operator=(const RenderTargetProbe&) = delete;

    private:
        struct Slot
        {
            std::atomic<std::uint8_t> state{};
            RenderTargetDescriptor descriptor{};
        };

        RenderTargetProbe() = default;
        [[nodiscard]] bool captureTarget(
            RenderTargetRole role,
            std::uint32_t target) noexcept;

        std::array<Slot,
            static_cast<std::size_t>(RenderTargetRole::kCount)>
            slots_{};
        std::atomic<std::uintptr_t> imageBase_{};
        std::atomic<std::uintptr_t> adaptedLightWrapper_{};
        std::atomic<std::uint64_t> hdrDispatches_{};
        std::atomic<std::uint64_t> captureFailures_{};
        std::uint32_t reportedMask_{};
        std::uint64_t reportedFailures_{};
    };

    [[nodiscard]] const char* renderTargetRoleName(
        RenderTargetRole role) noexcept;
    [[nodiscard]] const char* renderTargetProbeVerdictName(
        RenderTargetProbeVerdict verdict) noexcept;
}
