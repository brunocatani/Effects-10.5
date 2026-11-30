#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>

namespace effects_10_5::renderer
{
    enum class SceneDepthInstallVerdict : std::uint8_t
    {
        kReady,
        kWrongRuntime,
        kUnexpectedSignature,
        kPatchFailed
    };

    struct SceneDepthInstallResult final
    {
        SceneDepthInstallVerdict verdict{
            SceneDepthInstallVerdict::kUnexpectedSignature
        };
        std::uintptr_t callsite{};
        std::uintptr_t target{};

        [[nodiscard]] bool accepted() const noexcept
        {
            return verdict == SceneDepthInstallVerdict::kReady;
        }
    };

    struct SceneDepthFrame final
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        D3D11_TEXTURE2D_DESC description{};
        DXGI_FORMAT shaderResourceFormat{ DXGI_FORMAT_UNKNOWN };
        std::uint64_t epoch{};

        [[nodiscard]] bool accepted() const noexcept
        {
            return texture &&
                shaderResourceFormat != DXGI_FORMAT_UNKNOWN && epoch != 0;
        }
    };

    class SceneDepthProvider final
    {
    public:
        [[nodiscard]] static SceneDepthProvider& get() noexcept;

        [[nodiscard]] SceneDepthInstallResult install() noexcept;
        void setContext(ID3D11DeviceContext* context) noexcept;
        void setCaptureRequired(bool required) noexcept;
        void noteSubmittedTarget(ID3D11Texture2D* texture) noexcept;
        [[nodiscard]] SceneDepthFrame acquire(
            ID3D11Texture2D* colorAtlas,
            const D3D11_TEXTURE2D_DESC& colorDescription) noexcept;
        void advanceFrame() noexcept;

        SceneDepthProvider(const SceneDepthProvider&) = delete;
        SceneDepthProvider& operator=(const SceneDepthProvider&) = delete;

    private:
        SceneDepthProvider() = default;
    };

    [[nodiscard]] const char* sceneDepthInstallVerdictName(
        SceneDepthInstallVerdict verdict) noexcept;
}
