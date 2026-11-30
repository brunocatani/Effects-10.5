#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace effects_10_5::renderer
{
    enum class WaterSurfaceContract : std::uint8_t
    {
        kClose,
        kFar,
        kCount,
        kNone = 0xFF
    };

    inline constexpr std::size_t kWaterSurfaceContractCount =
        static_cast<std::size_t>(WaterSurfaceContract::kCount);

    struct WaterReflectionRuntimeSnapshot final
    {
        std::array<std::uint64_t, kWaterSurfaceContractCount>
            exactShaderMatches{};
        std::array<std::uint64_t, kWaterSurfaceContractCount>
            replacementCreations{};
        std::array<std::uint64_t, kWaterSurfaceContractCount>
            replacementBinds{};
        std::array<std::uint64_t, kWaterSurfaceContractCount>
            reflectionDraws{};
        std::uint64_t transformFailures{};
        std::uint64_t vanillaBinds{};
        std::uint64_t farWorldFallbacks{};
        std::uint64_t worldResourceFallbacks{};
        std::uint32_t lastTransformFailure{};
        std::array<bool, kWaterSurfaceContractCount> replacementReady{};
        bool presetConfigured{};
        bool runtimeEnabled{};
        bool worldFallbackEnabled{};
    };

    class ScopedWaterReflectionDraw final
    {
    public:
        ScopedWaterReflectionDraw() noexcept = default;
        ScopedWaterReflectionDraw(
            ID3D11DeviceContext* context,
            Microsoft::WRL::ComPtr<ID3D11Buffer> previousBuffer,
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>
                previousWorldRadiance,
            Microsoft::WRL::ComPtr<ID3D11SamplerState>
                previousWorldSampler) noexcept;
        ~ScopedWaterReflectionDraw() noexcept;

        ScopedWaterReflectionDraw(const ScopedWaterReflectionDraw&) = delete;
        ScopedWaterReflectionDraw& operator=(
            const ScopedWaterReflectionDraw&) = delete;
        ScopedWaterReflectionDraw(
            ScopedWaterReflectionDraw&& other) noexcept;
        ScopedWaterReflectionDraw& operator=(
            ScopedWaterReflectionDraw&&) = delete;

    private:
        ID3D11DeviceContext* context_{};
        Microsoft::WRL::ComPtr<ID3D11Buffer> previousBuffer_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>
            previousWorldRadiance_;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> previousWorldSampler_;
    };

    class WaterReflectionRuntime final
    {
    public:
        [[nodiscard]] static WaterReflectionRuntime& get() noexcept;

        void observeShaderCreated(
            ID3D11Device* device,
            const void* bytecode,
            std::size_t bytecodeLength,
            ID3D11PixelShader* originalShader,
            HRESULT(STDMETHODCALLTYPE* createPixelShader)(
                ID3D11Device*,
                const void*,
                SIZE_T,
                ID3D11ClassLinkage*,
                ID3D11PixelShader**)) noexcept;
        [[nodiscard]] ID3D11PixelShader* selectShader(
            ID3D11DeviceContext* context,
            ID3D11PixelShader* requestedShader,
            UINT classInstanceCount,
            std::uint32_t descriptor) noexcept;
        [[nodiscard]] ScopedWaterReflectionDraw beginDraw(
            ID3D11DeviceContext* context,
            void(STDMETHODCALLTYPE* setPixelShader)(
                ID3D11DeviceContext*,
                ID3D11PixelShader*,
                ID3D11ClassInstance* const*,
                UINT)) noexcept;
        void suspend(
            ID3D11DeviceContext* context,
            void(STDMETHODCALLTYPE* setPixelShader)(
                ID3D11DeviceContext*,
                ID3D11PixelShader*,
                ID3D11ClassInstance* const*,
                UINT)) noexcept;
        [[nodiscard]] bool selectionActive() const noexcept;
        [[nodiscard]] WaterReflectionRuntimeSnapshot snapshot() const noexcept;
        void reportStatus() noexcept;

        WaterReflectionRuntime(const WaterReflectionRuntime&) = delete;
        WaterReflectionRuntime& operator=(const WaterReflectionRuntime&) =
            delete;

    private:
        WaterReflectionRuntime() = default;

        [[nodiscard]] bool replacementRequested() const noexcept;
        [[nodiscard]] bool worldFallbackRequested() const noexcept;
        void resetDeviceResources(ID3D11Device* device) noexcept;
        [[nodiscard]] bool createDrawResources(ID3D11Device* device) noexcept;

        mutable std::mutex resourceMutex_;
        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>,
            kWaterSurfaceContractCount> replacementShaders_;
        std::array<std::atomic<ID3D11PixelShader*>,
            kWaterSurfaceContractCount> replacementShaderViews_{};
        Microsoft::WRL::ComPtr<ID3D11Buffer> settingsBuffer_;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> clampSampler_;

        Microsoft::WRL::ComPtr<ID3D11PixelShader> requestedShader_;
        ID3D11PixelShader* actualShader_{};
        WaterSurfaceContract requestedContract_{ WaterSurfaceContract::kNone };
        std::atomic_bool selectionActive_{};
        std::atomic_bool replacementBound_{};

        std::array<std::atomic<std::uint64_t>,
            kWaterSurfaceContractCount> exactShaderMatches_{};
        std::array<std::atomic<std::uint64_t>,
            kWaterSurfaceContractCount> replacementCreations_{};
        std::array<std::atomic<std::uint64_t>,
            kWaterSurfaceContractCount> replacementBinds_{};
        std::array<std::atomic<std::uint64_t>,
            kWaterSurfaceContractCount> reflectionDraws_{};
        std::atomic<std::uint64_t> transformFailures_{};
        std::atomic<std::uint64_t> vanillaBinds_{};
        std::atomic<std::uint64_t> farWorldFallbacks_{};
        std::atomic<std::uint64_t> worldResourceFallbacks_{};
        std::atomic<std::uint32_t> lastTransformFailure_{};
        std::atomic<std::uint64_t> statusSerial_{};
        std::uint64_t reportedSerial_{};
    };
}
