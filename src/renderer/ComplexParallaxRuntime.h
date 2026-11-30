#pragma once

#include "renderer/ComplexParallaxModel.h"
#include "renderer/GpuProfiler.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>

namespace effects_10_5::renderer
{
    using CreatePixelShaderFunction = HRESULT(STDMETHODCALLTYPE*)(
        ID3D11Device*,
        const void*,
        SIZE_T,
        ID3D11ClassLinkage*,
        ID3D11PixelShader**);
    using SetPixelShaderFunction = void(STDMETHODCALLTYPE*)(
        ID3D11DeviceContext*,
        ID3D11PixelShader*,
        ID3D11ClassInstance* const*,
        UINT);

    inline constexpr std::size_t kComplexParallaxQualityCount = 3;
    inline constexpr std::size_t kComplexParallaxContractCount =
        static_cast<std::size_t>(ComplexParallaxContract::kCount);
    inline constexpr std::int32_t kUnclassifiedParallaxContract = -2;
    using ComplexParallaxGpuProfiler = GpuFrameProfiler<64>;

    class ScopedComplexParallaxDraw final
    {
    public:
        ScopedComplexParallaxDraw() noexcept = default;
        explicit ScopedComplexParallaxDraw(
            ComplexParallaxGpuProfiler::ScopedSpan span) noexcept;
        ~ScopedComplexParallaxDraw() noexcept = default;

        ScopedComplexParallaxDraw(
            const ScopedComplexParallaxDraw&) = delete;
        ScopedComplexParallaxDraw& operator=(
            const ScopedComplexParallaxDraw&) = delete;
        ScopedComplexParallaxDraw(
            ScopedComplexParallaxDraw&& other) noexcept;
        ScopedComplexParallaxDraw& operator=(
            ScopedComplexParallaxDraw&&) = delete;

    private:
        ComplexParallaxGpuProfiler::ScopedSpan gpuSpan_;
    };

    struct ComplexParallaxRuntimeSnapshot final
    {
        std::uint64_t exactShaderMatches{};
        std::uint64_t replacementCreations{};
        std::uint64_t replacementFailures{};
        std::uint64_t replacementBinds{};
        std::uint64_t vanillaBinds{};
        std::uint64_t parallaxDraws{};
        std::uint32_t readyContracts{};
        std::uint32_t readyVariants{};
        GpuProfileSnapshot gpuProfile{};
        bool presetEnabled{};
        bool runtimeEnabled{};
    };

    class ComplexParallaxRuntime final
    {
    public:
        [[nodiscard]] static ComplexParallaxRuntime& get() noexcept;

        [[nodiscard]] std::int32_t observeShaderCreated(
            ID3D11Device* device,
            const void* bytecode,
            std::size_t bytecodeLength,
            ID3D11PixelShader* originalShader,
            CreatePixelShaderFunction createPixelShader) noexcept;
        [[nodiscard]] ID3D11PixelShader* selectShader(
            ID3D11DeviceContext* context,
            ID3D11PixelShader* requestedShader,
            UINT classInstanceCount,
            std::int32_t classifiedContract =
                kUnclassifiedParallaxContract) noexcept;
        [[nodiscard]] ScopedComplexParallaxDraw beginDraw(
            ID3D11DeviceContext* context,
            SetPixelShaderFunction setPixelShader) noexcept;
        void finishFrame() noexcept;
        void suspend(
            ID3D11DeviceContext* context,
            SetPixelShaderFunction setPixelShader) noexcept;
        [[nodiscard]] ComplexParallaxRuntimeSnapshot snapshot() const noexcept;
        void reportStatus() noexcept;

        ComplexParallaxRuntime(const ComplexParallaxRuntime&) = delete;
        ComplexParallaxRuntime& operator=(const ComplexParallaxRuntime&) =
            delete;

    private:
        ComplexParallaxRuntime() = default;

        [[nodiscard]] bool replacementsRequested() const noexcept;
        void prepareDeviceResources(
            ID3D11Device* device,
            CreatePixelShaderFunction createPixelShader) noexcept;
        void resetDeviceResources(ID3D11Device* device) noexcept;
        void flushDrawTelemetry() noexcept;

        mutable std::mutex resourceMutex_;
        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        std::array<
            std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>,
                kComplexParallaxContractCount>,
            kComplexParallaxQualityCount> replacementShaders_{};
        std::array<
            std::array<std::atomic<ID3D11PixelShader*>,
                kComplexParallaxContractCount>,
            kComplexParallaxQualityCount> replacementShaderViews_{};
        bool resourcesPrepared_{};

        Microsoft::WRL::ComPtr<ID3D11PixelShader> requestedShader_;
        ID3D11PixelShader* actualShader_{};
        std::atomic<std::int32_t> requestedContract_{ -1 };
        std::atomic_bool replacementActuallyBound_{};
        std::int32_t activeQuality_{ -1 };

        ComplexParallaxGpuProfiler gpuProfiler_;
        std::optional<ComplexParallaxGpuProfiler::ScopedFrame> gpuFrame_;
        std::uint64_t pendingParallaxDraws_{};

        std::atomic<std::uint64_t> exactShaderMatches_{};
        std::atomic<std::uint64_t> replacementCreations_{};
        std::atomic<std::uint64_t> replacementFailures_{};
        std::atomic<std::uint64_t> replacementBinds_{};
        std::atomic<std::uint64_t> vanillaBinds_{};
        std::atomic<std::uint64_t> parallaxDraws_{};
        std::atomic<std::uint64_t> statusSerial_{};
        std::uint64_t reportedSerial_{};
    };
}
