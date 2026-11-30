#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace effects_10_5::renderer
{
    enum class DFLightCaptureStage : std::uint8_t
    {
        kUnavailable,
        kShaderIdentified,
        kShaderBound,
        kResourcesRejected,
        kReady
    };

    struct DFLightCaptureSnapshot final
    {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> albedo;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> packedNormal;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> material;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> nativeDepth;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> shadowArray;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> shadowSampler;
        Microsoft::WRL::ComPtr<ID3D11Buffer> dflightConstants;
        Microsoft::WRL::ComPtr<ID3D11Buffer> stereoConstants;
        Microsoft::WRL::ComPtr<ID3D11Buffer> cameraConstants;
        std::uint64_t captureId{};
        DFLightCaptureStage stage{ DFLightCaptureStage::kUnavailable };

        [[nodiscard]] bool accepted() const noexcept
        {
            return stage == DFLightCaptureStage::kReady && captureId != 0 &&
                albedo && packedNormal && material && nativeDepth &&
                shadowArray && shadowSampler && dflightConstants &&
                stereoConstants && cameraConstants;
        }
    };

    class DFLightCapture final
    {
    public:
        [[nodiscard]] static DFLightCapture& get() noexcept;

        [[nodiscard]] bool observeShaderCreated(
            const void* bytecode,
            std::size_t bytecodeLength,
            ID3D11PixelShader* shader) noexcept;
        [[nodiscard]] bool observeShaderBound(
            ID3D11PixelShader* shader) noexcept;
        void observeShaderClassification(bool target) noexcept;
        void captureBoundState(ID3D11DeviceContext* context) noexcept;
        [[nodiscard]] DFLightCaptureSnapshot snapshot() const noexcept;

        DFLightCapture(const DFLightCapture&) = delete;
        DFLightCapture& operator=(const DFLightCapture&) = delete;

    private:
        DFLightCapture() = default;

        mutable std::mutex mutex_;
        DFLightCaptureSnapshot snapshot_;
        std::atomic_bool targetBound_{};
        std::atomic_uint64_t captures_{};
        std::atomic_bool firstRejectionLogged_{};
        std::atomic_bool firstReadyLogged_{};
    };
}
