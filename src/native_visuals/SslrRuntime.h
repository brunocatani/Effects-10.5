#pragma once

#include <d3d11.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace effects_10_5::native_visuals
{
    struct SslrPixelSelection final
    {
        ID3D11PixelShader* shader{};
        bool fixedRaytrace{};
        bool raytrace{};
    };

    struct SslrRuntimeSnapshot final
    {
        std::uint64_t vertexAttempts{};
        std::uint64_t vertexReplacements{};
        std::uint64_t vertexFallbacks{};
        std::uint64_t pixelAttempts{};
        std::uint64_t pixelReplacements{};
        std::uint64_t pixelFallbacks{};
        std::uint64_t fixedVertexBinds{};
        std::uint64_t stockVertexBinds{};
        std::uint64_t fixedPixelBinds{};
        std::uint64_t stockPixelBinds{};
        std::uint64_t compositeAttempts{};
        std::uint64_t compositeReplacements{};
        std::uint64_t compositeFallbacks{};
        std::uint64_t fixedCompositeBinds{};
        std::uint64_t stockCompositeBinds{};
        bool stableScreenSpaceReflectionsEnabled{};
        bool surfaceAnchoredCubemapsEnabled{};
    };

    class SslrRuntime final
    {
    public:
        using CreateVertexShader = HRESULT(STDMETHODCALLTYPE*)(
            ID3D11Device*,
            const void*,
            SIZE_T,
            ID3D11ClassLinkage*,
            ID3D11VertexShader**);
        using CreatePixelShader = HRESULT(STDMETHODCALLTYPE*)(
            ID3D11Device*,
            const void*,
            SIZE_T,
            ID3D11ClassLinkage*,
            ID3D11PixelShader**);

        [[nodiscard]] static SslrRuntime& get() noexcept;

        // Return true only when the exact stock shader was handled.
        [[nodiscard]] bool createVertexVariant(
            ID3D11Device* device,
            const void* bytecode,
            std::size_t bytecodeLength,
            ID3D11ClassLinkage* linkage,
            ID3D11VertexShader** shader,
            CreateVertexShader create,
            HRESULT& result) noexcept;
        [[nodiscard]] bool createPixelVariant(
            ID3D11Device* device,
            const void* bytecode,
            std::size_t bytecodeLength,
            ID3D11ClassLinkage* linkage,
            ID3D11PixelShader** shader,
            CreatePixelShader create,
            HRESULT& result) noexcept;

        [[nodiscard]] ID3D11VertexShader* selectVertexShader(
            ID3D11VertexShader* shader) noexcept;
        [[nodiscard]] SslrPixelSelection selectPixelShader(
            ID3D11PixelShader* shader) noexcept;
        [[nodiscard]] bool initializeWorldRadiance(
            ID3D11Device* device,
            ID3D11DeviceContext* context) noexcept;

        [[nodiscard]] SslrRuntimeSnapshot snapshot() const noexcept;
        void reportStatus() noexcept;

        SslrRuntime(const SslrRuntime&) = delete;
        SslrRuntime& operator=(const SslrRuntime&) = delete;

    private:
        SslrRuntime() = default;

        [[nodiscard]] static bool stableScreenSpaceReflectionsEnabled()
            noexcept;
        [[nodiscard]] static bool surfaceAnchoredCubemapsEnabled() noexcept;

        std::atomic<std::uint64_t> vertexAttempts_{};
        std::atomic<std::uint64_t> vertexReplacements_{};
        std::atomic<std::uint64_t> vertexFallbacks_{};
        std::atomic<std::uint64_t> pixelAttempts_{};
        std::atomic<std::uint64_t> pixelReplacements_{};
        std::atomic<std::uint64_t> pixelFallbacks_{};
        std::atomic<std::uint64_t> fixedVertexBinds_{};
        std::atomic<std::uint64_t> stockVertexBinds_{};
        std::atomic<std::uint64_t> fixedPixelBinds_{};
        std::atomic<std::uint64_t> stockPixelBinds_{};
        std::atomic<std::uint64_t> compositeAttempts_{};
        std::atomic<std::uint64_t> compositeReplacements_{};
        std::atomic<std::uint64_t> compositeFallbacks_{};
        std::atomic<std::uint64_t> fixedCompositeBinds_{};
        std::atomic<std::uint64_t> stockCompositeBinds_{};
        std::atomic<std::uint64_t> statusSerial_{};
        std::uint64_t reportedSerial_{};
    };
}
