#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
namespace effects_10_5::native_visuals
{
    [[nodiscard]] bool initializeSslrWorldRadiance(
        ID3D11Device* device,
        ID3D11DeviceContext* context) noexcept;
    [[nodiscard]] bool sslrWorldRadianceReady() noexcept;
    [[nodiscard]] ID3D11ShaderResourceView* sslrWorldRadianceView() noexcept;
    [[nodiscard]] ID3D11SamplerState* sslrWorldRadianceSampler() noexcept;

    // Bind Effects 10.5 owned world radiance only around the exact custom SSLR draw.
    // The scope retains all overwritten PS state and captures the current
    // reflection-free color, linear depth, and camera constants for the
    // post-draw radiance, validity, and movement-geometry cube update.
    class ScopedSslrWorldRadianceDraw final
    {
    public:
        ScopedSslrWorldRadianceDraw(
            ID3D11DeviceContext* context,
            bool exactSslrRaytrace,
            bool bindWorldInputs) noexcept;
        ~ScopedSslrWorldRadianceDraw();

        ScopedSslrWorldRadianceDraw(
            const ScopedSslrWorldRadianceDraw&) = delete;
        ScopedSslrWorldRadianceDraw& operator=(
            const ScopedSslrWorldRadianceDraw&) = delete;

        void finish() noexcept;

    private:
        void restorePixelState() noexcept;

        ID3D11DeviceContext* context_{};
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sourceDepth_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sourceRadiance_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> sceneConstants_;
        std::array<ID3D11ShaderResourceView*, 3> previousResources_{};
        std::array<ID3D11SamplerState*, 2> previousSamplers_{};
        ID3D11Buffer* previousConstants_{};
        bool active_{};
        bool restored_{};
    };
}
