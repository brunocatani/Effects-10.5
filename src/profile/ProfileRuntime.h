#pragma once

#include "profile/Effects11Preset.h"
#include "renderer/EffectsExecutor.h"

#include <DirectXTex.h>
#include <Effects11/d3dx11effect.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace effects_10_5::profile
{
    enum class ProfileRuntimeState : std::uint8_t
    {
        kPending,
        kCompiling,
        kCpuReady,
        kCpuFailed,
        kGpuPreparing,
        kGpuReady,
        kGpuFailed
    };

    enum class ColorFilterReplacementResult : std::uint8_t
    {
        kBypassed,
        kReplaced,
        kFallback
    };

    struct ProfileRuntimeSnapshot
    {
        ProfileRuntimeState state{ ProfileRuntimeState::kPending };
        std::uint32_t failedStage{};
        std::int32_t lastResult{};
        std::uint64_t gpuAttempts{};
        std::uint64_t deviceGenerations{};
        std::uint64_t frameUpdates{};
        std::uint64_t frameFailures{};
        std::uint64_t adaptationRebinds{};
        std::uint64_t worldStateUpdates{};
        std::uint64_t interiorTransitions{};
        std::uint64_t renderedFrames{};
        std::uint64_t renderFailures{};
        std::uint64_t directAtlasFrames{};
        std::uint64_t fallbackCommitFrames{};
        std::uint64_t colorFilterRequests{};
        std::uint64_t colorFilterReplacements{};
        std::uint64_t colorFilterFallbacks{};
        std::uint64_t drawSubmissions{};
        std::uint64_t copySubmissions{};
        std::uint64_t rendererResourceGenerations{};
        std::uint64_t ssaoFrames{};
        std::uint64_t ssaoEyeExecutions{};
        std::uint64_t ssaoBypasses{};
        std::uint64_t ssaoFailures{};
        std::uint64_t contactShadowFrames{};
        std::uint64_t contactShadowBypasses{};
        std::uint64_t contactShadowFailures{};
        std::uint64_t skylightingFrames{};
        std::uint64_t skylightingBypasses{};
        std::uint64_t skylightingFailures{};
        std::uint64_t reflectionFrames{};
        std::uint64_t reflectionBypasses{};
        std::uint64_t reflectionFailures{};
        std::uintptr_t device{};
        std::uintptr_t context{};
        std::uintptr_t isolatedContextState{};
        std::uintptr_t adaptationTexture{};
        std::uintptr_t adaptationView{};
        std::uint32_t effectCount{};
        std::uint32_t textureCount{};
        std::uint32_t renderThreadId{};
        std::uint32_t eyeWidth{};
        std::uint32_t eyeHeight{};
        std::uint32_t adaptationTarget{};
        std::uint32_t selectedFeatureLevel{};
        std::uint32_t ssaoDepthFormat{};
        std::uint32_t ssaoCameraStage{};
        std::uint32_t contactShadowLightStage{};
        std::uint32_t skylightingCaptureStage{};
        std::uint64_t skylightingCaptureId{};
        std::uint32_t reflectionCaptureStage{};
        std::uint64_t reflectionCaptureId{};
        std::uint32_t lastFrameFailureStage{};
        std::int32_t lastFrameFailureResult{};
        std::uint32_t lastRenderFailureStage{};
        std::int32_t lastRenderFailureResult{};
        std::uint32_t lastColorFilterFailureStage{};
        std::int32_t lastColorFilterFailureResult{};
        std::int32_t adaptationResourceIndex{ -1 };
        float gameHour{};
        float nightDayFactor{};
        float interiorFactor{};
        float bloomAmount{};
        float contactShadowCascadeAgreement{};
        bool frameInputsReady{};
        bool worldStateReady{};
        bool renderingReady{};
        bool paletteIdentityFallback{};
        bool ssaoConfigured{};
        bool ssaoRuntimeEnabled{};
        bool contactShadowsConfigured{};
        bool contactShadowsRuntimeEnabled{};
        bool skylightingConfigured{};
        bool skylightingRuntimeEnabled{};
        bool reflectionsConfigured{};
        bool reflectionsRuntimeEnabled{};
        bool puddleReflectionsRuntimeEnabled{};
        renderer::SsaoSignalProbeCapture ssaoSignalProbe{};
        bool outputTransferProbeAvailable{};
        bool outputTransferProbeSucceeded{};
        std::int32_t outputTransferProbeResult{ E_PENDING };
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferSource{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferStock{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferCustom{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferOriginalGenerated{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferOriginalPreStockDestination{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferOriginalScratch4A{};
        std::uint32_t outputTransferAdaptation{};
        std::uint32_t outputTransferRejectedBlackCaptures{};
        std::array<char, 1024> diagnostic{};
    };

    class ProfileRuntime final
    {
    public:
        [[nodiscard]] static ProfileRuntime& get() noexcept;

        [[nodiscard]] bool startCompilation() noexcept;
        void captureNativeInputsBeforeStock(
            std::uint32_t destinationTarget) noexcept;
        void observeFrame(
            std::uint32_t sourceTarget,
            std::uint32_t destinationTarget,
            void* parameterWrapper) noexcept;
        [[nodiscard]] ColorFilterReplacementResult replaceColorFilter(
            ID3D11Texture2D* sourceTexture,
            ID3D11Texture2D* destinationTexture) noexcept;
        [[nodiscard]] ProfileRuntimeSnapshot snapshot() const noexcept;
        [[nodiscard]] bool complexParallaxConfigured() const noexcept;
        [[nodiscard]] std::int32_t complexParallaxQuality() const noexcept;
        [[nodiscard]] bool waterConfigured() const noexcept;
        [[nodiscard]] float waterReflectionAmount() const noexcept;
        [[nodiscard]] float waterReflectionBlurring() const noexcept;
        [[nodiscard]] float waterReflectionFlatness() const noexcept;
        [[nodiscard]] float waterFresnelMultiplier() const noexcept;
        void reportStatus() noexcept;

        ProfileRuntime(const ProfileRuntime&) = delete;
        ProfileRuntime& operator=(const ProfileRuntime&) = delete;

    private:
        enum class HelperShaderSlot : std::size_t
        {
            kQuadVertex,
            kDownsamplePixel,
            kDepthExtractPixel,
            kAdaptationAveragePixel,
            kGameTargetTransferPixel,
            kRGameLutPixel,
            kSsaoNormalDepthPixel,
            kSsaoEvaluatePixel,
            kSsaoFilterPixel,
            kContactShadowEvaluatePixel,
            kSkylightingEvaluatePixel,
            kSkylightingBlurPixel,
            kLightingCompositePixel,
            kReflectionTracePixel,
            kReflectionCompositePixel,
            kCount
        };

        ProfileRuntime() = default;

        struct PresetTextureAsset final
        {
            std::string resourceName;
            DirectX::ScratchImage image;
            bool palette{};
        };

        void compilationMain() noexcept;
        void publishFailure(
            ProfileRuntimeState state,
            std::uint32_t stage,
            HRESULT result,
            const char* detail) noexcept;
        [[nodiscard]] bool createDeviceObjects(
            ID3D11Device* device,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool ensureDeviceObjects(
            ID3D11Device* device) noexcept;
        [[nodiscard]] bool updateFrameInputs(
            void* parameterWrapper,
            ID3D11Device* sourceDevice,
            std::uint32_t eyeWidth,
            std::uint32_t eyeHeight,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        void publishFrameFailure(
            std::uint32_t stage,
            HRESULT result) noexcept;
        void publishRenderFailure(
            std::uint32_t stage,
            HRESULT result) noexcept;
        void publishOutputTransferProbe(
            const renderer::OutputTransferProbeCapture& capture) noexcept;
        void publishSsaoSignalProbe(
            const renderer::SsaoSignalProbeCapture& capture) noexcept;

        std::filesystem::path profileRoot_;
        Effects11Preset preset_;
        std::array<Microsoft::WRL::ComPtr<ID3DBlob>,
            static_cast<std::size_t>(EffectSlot::kCount)>
            bytecode_{};
        std::array<Microsoft::WRL::ComPtr<ID3DBlob>,
            static_cast<std::size_t>(HelperShaderSlot::kCount)>
            helperBytecode_{};
        std::vector<PresetTextureAsset> textureAssets_;
        std::array<Microsoft::WRL::ComPtr<ID3DX11Effect>,
            static_cast<std::size_t>(EffectSlot::kCount)>
            effects_{};
        std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>
            customTextureViews_;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> adaptationTexture_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> adaptationView_;
        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        renderer::EffectsExecutor executor_;
        ID3DX11EffectVariable* params01Variable_{};
        ID3DX11EffectVariable* enbParams01Variable_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            screenSizeVariables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            sourceSizeVariables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            dynamicScalingVariables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            adaptiveQualityVariables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            nightDayFactorVariables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            interiorFactorVariables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            timeOfDay1Variables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            timeOfDay2Variables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            timerVariables_{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            weatherVariables_{};
        std::array<
            ID3DX11EffectShaderResourceVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            adaptationVariables_{};
        ID3DX11EffectVariable* adaptationParametersVariable_{};
        std::jthread compilationThread_;
        std::uint64_t lastFrameMilliseconds_{};
        std::uint32_t frameSequence_{};
        double averageFrameSeconds_{};
        std::chrono::steady_clock::time_point lastFrameSampleTime_{};

        std::atomic<ProfileRuntimeState> state_{
            ProfileRuntimeState::kPending
        };
        std::atomic<std::uint32_t> failedStage_{};
        std::atomic<std::int32_t> lastResult_{};
        std::atomic<std::uint64_t> gpuAttempts_{};
        std::atomic<std::uint64_t> deviceGenerations_{};
        std::atomic<std::uint64_t> frameUpdates_{};
        std::atomic<std::uint64_t> frameFailures_{};
        std::atomic<std::uint64_t> adaptationRebinds_{};
        std::atomic<std::uint64_t> worldStateUpdates_{};
        std::atomic<std::uint64_t> interiorTransitions_{};
        std::atomic<std::uint64_t> renderedFrames_{};
        std::atomic<std::uint64_t> renderFailures_{};
        std::atomic<std::uint64_t> directAtlasFrames_{};
        std::atomic<std::uint64_t> fallbackCommitFrames_{};
        std::atomic<std::uint64_t> colorFilterRequests_{};
        std::atomic<std::uint64_t> colorFilterReplacements_{};
        std::atomic<std::uint64_t> colorFilterFallbacks_{};
        std::atomic<std::uint64_t> drawSubmissions_{};
        std::atomic<std::uint64_t> copySubmissions_{};
        std::atomic<std::uint64_t> rendererResourceGenerations_{};
        std::atomic<std::uint64_t> ssaoFrames_{};
        std::atomic<std::uint64_t> ssaoEyeExecutions_{};
        std::atomic<std::uint64_t> ssaoBypasses_{};
        std::atomic<std::uint64_t> ssaoFailures_{};
        std::atomic<std::uint64_t> contactShadowFrames_{};
        std::atomic<std::uint64_t> contactShadowBypasses_{};
        std::atomic<std::uint64_t> contactShadowFailures_{};
        std::atomic<std::uint64_t> skylightingFrames_{};
        std::atomic<std::uint64_t> skylightingBypasses_{};
        std::atomic<std::uint64_t> skylightingFailures_{};
        std::atomic<std::uint64_t> reflectionFrames_{};
        std::atomic<std::uint64_t> reflectionBypasses_{};
        std::atomic<std::uint64_t> reflectionFailures_{};
        std::atomic<std::uint64_t> statusSerial_{};
        std::atomic_bool paletteIdentityFallback_{};
        std::atomic<std::uintptr_t> deviceAddress_{};
        std::atomic<std::uintptr_t> contextAddress_{};
        std::atomic<std::uintptr_t> contextStateAddress_{};
        std::atomic<std::uintptr_t> adaptationTextureAddress_{};
        std::atomic<std::uintptr_t> adaptationViewAddress_{};
        std::atomic<std::uint32_t> effectCount_{};
        std::atomic<std::uint32_t> textureCount_{};
        std::atomic<std::uint32_t> renderThreadId_{};
        std::atomic<std::uint32_t> eyeWidth_{};
        std::atomic<std::uint32_t> eyeHeight_{};
        std::atomic<std::uint32_t> adaptationTarget_{};
        std::atomic<std::uint32_t> selectedFeatureLevel_{};
        std::atomic<std::uint32_t> ssaoDepthFormat_{};
        std::atomic<std::uint32_t> ssaoCameraStage_{};
        std::atomic<std::uint32_t> contactShadowLightStage_{};
        std::atomic<std::uint32_t> skylightingCaptureStage_{};
        std::atomic<std::uint64_t> skylightingCaptureId_{};
        std::atomic<std::uint32_t> reflectionCaptureStage_{};
        std::atomic<std::uint64_t> reflectionCaptureId_{};
        std::atomic<std::uint32_t> lastFrameFailureStage_{};
        std::atomic<std::int32_t> lastFrameFailureResult_{};
        std::atomic<std::uint32_t> lastRenderFailureStage_{};
        std::atomic<std::int32_t> lastRenderFailureResult_{};
        std::atomic<std::uint32_t> lastColorFilterFailureStage_{};
        std::atomic<std::int32_t> lastColorFilterFailureResult_{};
        std::atomic<std::int32_t> adaptationResourceIndex_{ -1 };
        std::atomic<float> gameHour_{};
        std::atomic<float> nightDayFactor_{};
        std::atomic<float> interiorFactor_{};
        std::atomic<float> bloomAmount_{};
        std::atomic<float> contactShadowCascadeAgreement_{};
        std::atomic_bool frameInputsReady_{};
        std::atomic_bool worldStateReady_{};
        std::atomic_bool renderingReady_{};
        std::atomic_bool complexParallaxConfigured_{};
        std::atomic<std::int32_t> complexParallaxQuality_{ 1 };
        std::atomic_bool waterConfigured_{};
        std::atomic<float> waterReflectionAmount_{ 1.0F };
        std::atomic<float> waterReflectionBlurring_{};
        std::atomic<float> waterReflectionFlatness_{};
        std::atomic<float> waterFresnelMultiplier_{ 1.0F };
        renderer::SkylightingFrameParameters skylightingFrame_{};
        std::atomic<std::uint8_t> ssaoSignalProbeState_{};
        renderer::SsaoSignalProbeCapture ssaoSignalProbe_{};
        std::atomic<std::uint8_t> outputTransferProbeState_{};
        std::atomic<std::int32_t> outputTransferProbeResult_{ E_PENDING };
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferSource_{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferStock_{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferCustom_{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferOriginalGenerated_{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferOriginalPreStockDestination_{};
        std::array<std::uint32_t,
            renderer::kOutputTransferProbeSampleCount>
            outputTransferOriginalScratch4A_{};
        std::uint32_t outputTransferAdaptation_{};
        std::uint32_t outputTransferRejectedBlackCaptures_{};
        std::array<char, 1024> diagnostic_{};
        std::uint64_t reportedSerial_{};
        std::uint64_t reportedGpuResolvedFrames_{};
        bool reportedPaletteIdentityFallback_{};
        bool reportedSsaoSignalProbe_{};
        bool reportedOutputTransferProbe_{};
    };

    [[nodiscard]] const char* profileRuntimeStateName(
        ProfileRuntimeState state) noexcept;
}
