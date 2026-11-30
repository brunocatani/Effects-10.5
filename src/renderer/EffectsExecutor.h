#pragma once

#include "profile/Effects11Preset.h"
#include "renderer/Effects11EffectGraph.h"
#include "renderer/EffectsExecutionPlan.h"
#include "renderer/DirectionalLight.h"
#include "renderer/DFLightCapture.h"
#include "renderer/GpuProfiler.h"
#include "renderer/StereoCamera.h"

#include <Effects11/d3dx11effect.h>
#include <d3d11_1.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace effects_10_5::renderer
{
    constexpr std::size_t kOutputTransferProbeGridSize = 3;
    constexpr std::size_t kOutputTransferProbeSampleCount =
        kOutputTransferProbeGridSize * kOutputTransferProbeGridSize;
    constexpr std::uint32_t kOutputTransferProbeMaxPolls = 240;
    constexpr std::uint32_t kOutputTransferProbeMaxBlackRejections = 4096;
    constexpr std::size_t kSsaoSignalProbeGridSize = 8;
    constexpr std::size_t kSsaoSignalProbeSampleCount =
        kSsaoSignalProbeGridSize * kSsaoSignalProbeGridSize;
    constexpr std::uint32_t kSsaoSignalProbeMaxPolls = 240;

    struct OutputTransferProbeCapture final
    {
        std::array<std::uint32_t, kOutputTransferProbeSampleCount> source{};
        std::array<std::uint32_t, kOutputTransferProbeSampleCount> stock{};
        std::array<std::uint32_t, kOutputTransferProbeSampleCount> custom{};
        std::array<std::uint32_t, kOutputTransferProbeSampleCount>
            originalGenerated{};
        std::array<std::uint32_t, kOutputTransferProbeSampleCount>
            originalPreStockDestination{};
        std::array<std::uint32_t, kOutputTransferProbeSampleCount>
            originalScratch4A{};
        std::uint32_t adaptation{};
        std::uint32_t rejectedBlackCaptures{};
        HRESULT result{ E_PENDING };
        bool available{};

        [[nodiscard]] bool succeeded() const noexcept
        {
            return available && SUCCEEDED(result);
        }
    };

    struct SsaoSignalStatistics final
    {
        float minimum{};
        float mean{};
        float maximum{};
    };

    struct SsaoSignalProbeCapture final
    {
        SsaoSignalStatistics surfaceDistance{};
        SsaoSignalStatistics rawVisibility{};
        SsaoSignalStatistics filteredVisibility{};
        SsaoSignalStatistics rawIndirectLuminance{};
        SsaoSignalStatistics filteredIndirectLuminance{};
        std::uint32_t surfaceSamples{};
        std::uint32_t totalSamples{};
        HRESULT result{ E_PENDING };
        bool available{};

        [[nodiscard]] bool succeeded() const noexcept
        {
            return available && SUCCEEDED(result);
        }
    };

    struct Effects11TextureResource final
    {
        std::string_view resourceName;
        ID3D11ShaderResourceView* view{};
    };

    struct MissingEffects11TextureBinding final
    {
        profile::EffectSlot slot{ profile::EffectSlot::kEffect };
        std::string variableName;
        std::string resourceName;
    };

    struct EffectsExecutorProgram final
    {
        std::array<ID3DX11Effect*,
            static_cast<std::size_t>(profile::EffectSlot::kCount)>
            effects{};
        const profile::Effects11Preset* preset{};
        std::span<const Effects11TextureResource> customTextures;
        ID3D11ShaderResourceView* paletteTexture{};
        ID3DBlob* quadVertexShader{};
        ID3DBlob* downsamplePixelShader{};
        ID3DBlob* depthExtractPixelShader{};
        ID3DBlob* adaptationAveragePixelShader{};
        ID3DBlob* gameTargetTransferPixelShader{};
        ID3DBlob* rGameLutPixelShader{};
        ID3DBlob* ssaoNormalDepthPixelShader{};
        ID3DBlob* ssaoEvaluatePixelShader{};
        ID3DBlob* ssaoFilterPixelShader{};
        ID3DBlob* contactShadowEvaluatePixelShader{};
        ID3DBlob* skylightingEvaluatePixelShader{};
        ID3DBlob* skylightingBlurPixelShader{};
        ID3DBlob* lightingCompositePixelShader{};
        ID3DBlob* reflectionTracePixelShader{};
        ID3DBlob* reflectionCompositePixelShader{};
    };

    struct EffectsDepthResource final
    {
        ID3D11Texture2D* texture{};
        D3D11_TEXTURE2D_DESC description{};
        DXGI_FORMAT shaderResourceFormat{ DXGI_FORMAT_UNKNOWN };
        std::uint64_t epoch{};

        [[nodiscard]] bool accepted() const noexcept
        {
            return texture &&
                shaderResourceFormat != DXGI_FORMAT_UNKNOWN;
        }
    };

    struct EffectsNativeResources final
    {
        ID3D11Texture2D* adaptation{};
        ID3D11Texture2D* bloomAtlas{};
        ID3D11RenderTargetView* destinationView{};
    };

    struct SkylightingFrameParameters final
    {
        float ambientMinimum{ 1.0F };
        float ambientIntensity{ 1.0F };
        float skyAmbientTop{};
        float skyAmbientBottom{};
    };

    struct EffectsExecutionOptions final
    {
        const EffectsDepthResource* depth{};
        const StereoCameraSnapshot* camera{};
        const DirectionalLightSnapshot* directionalLight{};
        const DFLightCaptureSnapshot* dflight{};
        SkylightingFrameParameters skylighting{};
        bool enableSsao{};
        bool enableDetailedShadows{};
        bool enableSkylighting{};
        bool enableReflections{};
        bool enablePuddleReflections{};
        bool enableStereoSsaoReuse{ true };
        bool enableStereoContactShadowReuse{ true };
        bool enableStereoSkylightingReuse{ true };
        bool enableFoveatedReflections{};
    };

    struct EffectsExecutionResult
    {
        EffectsExecutionPlanVerdict planVerdict{
            EffectsExecutionPlanVerdict::kUnsupportedSource
        };
        std::uint32_t failedStage{};
        HRESULT result{ E_PENDING };
        std::uint32_t drawSubmissions{};
        std::uint32_t expectedDrawSubmissions{};
        std::uint32_t copySubmissions{};
        std::uint32_t expectedCopySubmissions{};
        bool resourcesCreated{};
        bool ssaoConfigured{};
        bool ssaoEnabled{};
        bool ssaoExecuted{};
        bool detailedShadowsConfigured{};
        bool detailedShadowsEnabled{};
        bool detailedShadowsExecuted{};
        bool skylightingConfigured{};
        bool skylightingEnabled{};
        bool skylightingExecuted{};
        bool reflectionsConfigured{};
        bool reflectionsEnabled{};
        bool reflectionsExecuted{};
        bool directAtlasCommit{};
        OutputTransferProbeCapture outputTransferProbe{};
        SsaoSignalProbeCapture ssaoSignalProbe{};

        [[nodiscard]] bool accepted() const noexcept
        {
            return planVerdict == EffectsExecutionPlanVerdict::kReady &&
                failedStage == 0 && SUCCEEDED(result) &&
                drawSubmissions == expectedDrawSubmissions &&
                drawSubmissions > 0 &&
                copySubmissions == expectedCopySubmissions &&
                expectedCopySubmissions >=
                    kEffectsBaseCopiesPerCommittedFrame;
        }
    };

    struct ColorFilterExecutionResult final
    {
        EffectsExecutionPlanVerdict planVerdict{
            EffectsExecutionPlanVerdict::kUnsupportedSource
        };
        std::uint32_t failedStage{};
        HRESULT result{ E_PENDING };
        std::uint32_t drawSubmissions{};
        std::uint32_t copySubmissions{};
        bool resourcesCreated{};

        [[nodiscard]] bool accepted() const noexcept
        {
            return planVerdict == EffectsExecutionPlanVerdict::kReady &&
                failedStage == 0 && SUCCEEDED(result) &&
                drawSubmissions == kEffectsEyeCount &&
                copySubmissions == 1;
        }
    };

    class EffectsExecutor final
    {
    public:
        EffectsExecutor() = default;
        EffectsExecutor(EffectsExecutor&&) noexcept = default;
        EffectsExecutor& operator=(EffectsExecutor&&) noexcept = default;
        EffectsExecutor(const EffectsExecutor&) = delete;
        EffectsExecutor& operator=(const EffectsExecutor&) = delete;

        [[nodiscard]] bool initialize(
            ID3D11Device* device,
            const EffectsExecutorProgram& program,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] EffectsExecutionResult execute(
            ID3D11Texture2D* sourceAtlas,
            ID3D11Texture2D* destinationAtlas,
            const EffectsNativeResources& nativeResources,
            const EffectsExecutionOptions& options = {}) noexcept;
        [[nodiscard]] ColorFilterExecutionResult executeColorFilter(
            ID3D11Texture2D* sourceAtlas,
            ID3D11Texture2D* destinationAtlas) noexcept;
        [[nodiscard]] bool requiresDepth(
            const bool enableSsao = false,
            const bool enableDetailedShadows = false,
            const bool enableSkylighting = false,
            const bool enableReflections = false,
            const bool enablePuddleReflections = false) const noexcept
        {
            return initialized_ &&
                (requiresDepth_ || (enableSsao && ssaoPreset_.enabled) ||
                 (enableDetailedShadows && detailedShadowPreset_.enabled) ||
                 (enableSkylighting && skylightingPreset_.enabled) ||
                 ((enableReflections && reflectionPreset_.enabled) ||
                     (enablePuddleReflections &&
                         reflectionPreset_.puddlesEnabled)));
        }
        [[nodiscard]] bool requiresNativeBloom() const noexcept
        {
            return initialized_ && originalBloom_;
        }
        [[nodiscard]] bool needsNativeControlCapture() const noexcept;
        [[nodiscard]] bool applyWeather(
            std::uint32_t currentWeatherId,
            std::uint32_t outgoingWeatherId,
            float blend,
            bool interior,
            const std::array<float, 4>& timeOfDay1,
            const std::array<float, 4>& timeOfDay2,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        void captureNativeDestinationBeforeStock(
            ID3D11Texture2D* destinationAtlas) noexcept;
        void captureNativeScratchAfterStock(
            ID3D11Texture2D* scratchAtlas) noexcept;

        [[nodiscard]] ID3D11DeviceContext* context() const noexcept
        {
            return context_.Get();
        }

        [[nodiscard]] ID3DDeviceContextState* isolatedContextState()
            const noexcept
        {
            return isolatedContextState_.Get();
        }

        [[nodiscard]] D3D_FEATURE_LEVEL selectedFeatureLevel()
            const noexcept
        {
            return selectedFeatureLevel_;
        }

        [[nodiscard]] std::span<const MissingEffects11TextureBinding>
            missingTextureBindings() const noexcept
        {
            return missingTextureBindings_;
        }

        [[nodiscard]] GpuProfileSnapshot gpuProfileSnapshot() const noexcept
        {
            return gpuProfiler_ ? gpuProfiler_->snapshot() :
                                  GpuProfileSnapshot{};
        }

    private:
        struct Texture final
        {
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
            Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
            std::uint32_t width{};
            std::uint32_t height{};
        };

        struct RenderTargetBinding final
        {
            ID3D11RenderTargetView* view{};
            std::uint32_t width{};
            std::uint32_t height{};
        };

        struct DownsampleTexture final
        {
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> baseSrv;
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> blurrySrv;
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> chainSrv;
            Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
        };

        struct ResourceGraph final
        {
            Texture hdrInput;
            std::array<Texture, kEffectsEyeCount> depthInputs;
            Texture prePassOutput;
            Texture prePassTemp;
            DownsampleTexture downsample;
            std::array<Texture, kEffectsFixedTargetSizes.size()>
                fixedTargets;
            std::array<Texture, 6> fullSizeTargets;
            Texture bloomOutput;
            Texture bloomTemp;
            std::array<Texture, kEffectsEyeCount> originalBloomInputs;
            Texture lensOutput;
            Texture lensTemp;
            std::array<Texture, kEffectsEyeCount> adaptationEyeCurrent;
            Texture adaptationCurrent;
            std::array<Texture, 2> adaptationHistory;
            std::array<std::array<Texture, 2>, kEffectsEyeCount> sdr;
            std::array<Texture, kEffectsEyeCount> finalOutputs;
            Texture stockOutputProbe;
            Texture nativeDestinationBloom;
            Texture nativeScratch4ABloom;
            Texture originalGeneratedControl;
            Texture originalDestinationControl;
            Texture originalScratch4AControl;
            struct SsaoResources final
            {
                Texture sourceColor;
                Texture normalDepth;
                std::array<Texture, 2> occlusion;
                std::array<Texture, 2> fullFilter;
                std::uint32_t sourceWidth{};
                std::uint32_t sourceHeight{};
                std::uint32_t aoWidth{};
                std::uint32_t aoHeight{};
                bool allocated{};
            } ssao;
            struct ContactShadowResources final
            {
                std::array<Texture, kEffectsEyeCount> visibility;
                std::uint32_t width{};
                std::uint32_t height{};
                bool allocated{};
            } contactShadows;
            struct SkylightingResources final
            {
                // The third target preserves the left-eye raw visibility
                // while the first two remain eye-local blur ping-pong.
                std::array<Texture, 3> visibility;
                std::uint32_t width{};
                std::uint32_t height{};
                bool allocated{};
            } skylighting;
            struct ReflectionResources final
            {
                Texture trace;
                Texture composite;
                std::uint32_t traceWidth{};
                std::uint32_t traceHeight{};
                bool allocated{};
            } reflections;
            Texture lightingComposite;
            std::uint32_t eyeWidth{};
            std::uint32_t eyeHeight{};
            std::uint32_t originalBloomEyeWidth{};
            std::uint32_t originalBloomEyeHeight{};
            DXGI_FORMAT depthResourceFormat{ DXGI_FORMAT_UNKNOWN };
            DXGI_FORMAT depthShaderResourceFormat{ DXGI_FORMAT_UNKNOWN };
            bool depthAllocated{};
            bool directAtlasCommit{};
        };

        struct alignas(16) SsaoConstants final
        {
            std::array<float, 16> inverseComposite{};
            std::array<float, 16> leftComposite{};
            std::array<float, 16> leftInverseComposite{};
            std::array<float, 4> fullSize{};
            std::array<float, 4> aoSize{};
            std::array<float, 4> sourceSize{};
            std::array<float, 4> parameters{};
            std::array<std::uint32_t, 4> flags{};
            std::array<float, 4> filterParameters{};
            std::array<float, 4> stereoParameters{};
            std::array<std::uint32_t, 4> stereoFlags{};
        };

        static_assert(sizeof(SsaoConstants) % 16 == 0);

        struct alignas(16) ContactShadowConstants final
        {
            std::array<float, 16> composite{};
            std::array<float, 16> inverseComposite{};
            std::array<float, 16> leftComposite{};
            std::array<float, 16> leftInverseComposite{};
            std::array<float, 4> fullSize{};
            std::array<float, 4> shadowSize{};
            std::array<float, 4> lightDirection{};
            std::array<float, 4> parameters{};
            std::array<std::uint32_t, 4> flags{};
            std::array<float, 4> stereoParameters{};
            std::array<std::uint32_t, 4> stereoFlags{};
        };

        static_assert(sizeof(ContactShadowConstants) % 16 == 0);

        struct alignas(16) SkylightingConstants final
        {
            std::array<float, 16> composite{};
            std::array<float, 16> inverseComposite{};
            std::array<float, 16> leftComposite{};
            std::array<float, 16> leftInverseComposite{};
            std::array<float, 4> fullSize{};
            std::array<float, 4> skylightSize{};
            std::array<float, 4> parameters{};
            std::array<std::uint32_t, 4> flags{};
            std::array<float, 4> blurParameters{};
            std::array<float, 4> stereoParameters{};
            std::array<std::uint32_t, 4> stereoFlags{};
        };

        static_assert(sizeof(SkylightingConstants) % 16 == 0);

        struct alignas(16) ReflectionConstants final
        {
            std::array<float, 16> composite{};
            std::array<float, 16> inverseComposite{};
            std::array<float, 4> fullSize{};
            std::array<float, 4> traceSize{};
            std::array<float, 4> parameters{};
            std::array<std::uint32_t, 4> flags{};
        };

        static_assert(sizeof(ReflectionConstants) % 16 == 0);

        struct alignas(16) LightingCompositeConstants final
        {
            std::array<std::uint32_t, 4> enabled{};
        };

        static_assert(sizeof(LightingCompositeConstants) == 16);

        enum class SkylightingPassBindings : std::uint8_t
        {
            kNone,
            kShadowProjection,
        };

        struct alignas(16) DepthExtractConstants final
        {
            std::array<float, 4> uvScaleBias{};
        };

        static_assert(sizeof(DepthExtractConstants) == 16);

        struct ColorFilterResources final
        {
            Microsoft::WRL::ComPtr<ID3D11Texture2D> sourceTexture;
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sourceView;
            Texture output;
            std::uint32_t atlasWidth{};
            std::uint32_t atlasHeight{};
            DXGI_FORMAT format{ DXGI_FORMAT_UNKNOWN };
        };

        struct alignas(16) ColorFilterAtlasConstants final
        {
            std::array<float, 4> uvScaleBias{};
        };

        static_assert(sizeof(ColorFilterAtlasConstants) == 16);

        struct EffectVariables final
        {
            Effects11EffectBinding graph;
            ID3DX11EffectVariable* screenSize{};
            ID3DX11EffectShaderResourceVariable* textureOriginal{};
            ID3DX11EffectShaderResourceVariable* textureColor{};
            ID3DX11EffectShaderResourceVariable* textureDownsampled{};
            ID3DX11EffectShaderResourceVariable* textureDepth{};
            ID3DX11EffectShaderResourceVariable* textureBloom{};
            ID3DX11EffectShaderResourceVariable* textureLens{};
            ID3DX11EffectShaderResourceVariable* textureAdaptation{};
            ID3DX11EffectShaderResourceVariable* textureCurrent{};
            ID3DX11EffectShaderResourceVariable* texturePrevious{};
            std::array<ID3DX11EffectShaderResourceVariable*,
                kEffectsFixedTargetSizes.size()>
                fixedTargets{};
            std::array<ID3DX11EffectShaderResourceVariable*, 6>
                fullSizeTargets{};
        };

        struct ProgramBindings final
        {
            std::array<EffectVariables,
                static_cast<std::size_t>(profile::EffectSlot::kCount)>
                effects{};
            ID3DX11EffectPass* probeOriginalPass{};
            ID3DX11EffectVariable* probeScreenSize{};
            ID3DX11EffectShaderResourceVariable* probeBloom{};
        };

        enum class OutputTransferProbeState : std::uint8_t
        {
            kUninitialized,
            kReady,
            kPending,
            kComplete,
            kFailed
        };

        struct OutputTransferProbeResources final
        {
            std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, 6>
                stagingTextures{};
            Microsoft::WRL::ComPtr<ID3D11Texture2D> adaptationStaging;
            Microsoft::WRL::ComPtr<ID3D11Query> completion;
            HRESULT failure{ S_OK };
            OutputTransferProbeState state{
                OutputTransferProbeState::kUninitialized
            };
            std::uint32_t polls{};
            std::uint32_t rejectedBlackCaptures{};
            bool published{};
            bool nativeDestinationReady{};
            bool nativeScratch4AReady{};
        };

        enum class SsaoSignalProbeState : std::uint8_t
        {
            kUninitialized,
            kReady,
            kPending,
            kComplete,
            kFailed
        };

        struct SsaoSignalProbeResources final
        {
            std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, 3>
                stagingTextures{};
            Microsoft::WRL::ComPtr<ID3D11Query> completion;
            HRESULT failure{ S_OK };
            SsaoSignalProbeState state{
                SsaoSignalProbeState::kUninitialized
            };
            std::uint32_t polls{};
            bool published{};
        };

        [[nodiscard]] bool createStaticObjects(
            const EffectsExecutorProgram& program,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool createTexture(
            std::uint32_t width,
            std::uint32_t height,
            DXGI_FORMAT format,
            std::uint32_t bindFlags,
            Texture& texture,
            HRESULT& result) noexcept;
        [[nodiscard]] bool ensureDepthSourceView(
            const EffectsDepthResource& depthResource,
            HRESULT& result) noexcept;
        [[nodiscard]] bool createDownsampleTexture(
            DownsampleTexture& texture,
            HRESULT& result) noexcept;
        [[nodiscard]] bool createNeutralPalette(
            Texture& texture,
            HRESULT& result) noexcept;
        [[nodiscard]] bool resolveProgramBindings(
            const EffectsExecutorProgram& program,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool ensureResourceGraph(
            std::uint32_t eyeWidth,
            std::uint32_t eyeHeight,
            const EffectsDepthResource* depthResource,
            bool ssaoActive,
            bool contactShadowActive,
            bool skylightingActive,
            bool reflectionsActive,
            bool directAtlasCommit,
            const StereoLayoutInspection* originalBloomLayout,
            bool& resourcesCreated,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool createResourceGraph(
            std::uint32_t eyeWidth,
            std::uint32_t eyeHeight,
            const EffectsDepthResource* depthResource,
            bool ssaoActive,
            bool contactShadowActive,
            bool skylightingActive,
            bool reflectionsActive,
            bool directAtlasCommit,
            const StereoLayoutInspection* originalBloomLayout,
            ResourceGraph& graph,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool ensureColorFilterResources(
            ID3D11Texture2D* sourceAtlas,
            std::uint32_t atlasWidth,
            std::uint32_t atlasHeight,
            DXGI_FORMAT format,
            bool& resourcesCreated,
            HRESULT& result) noexcept;
        [[nodiscard]] bool bindResourceGraph(
            ResourceGraph& graph,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        void initializeOutputTransferProbe() noexcept;
        void pollOutputTransferProbe(
            OutputTransferProbeCapture& capture) noexcept;
        void scheduleOutputTransferProbe(
            ID3D11Texture2D* sourceAtlas,
            ID3D11Texture2D* stockOutput,
            std::uint32_t stockWidth,
            std::uint32_t stockHeight,
            ID3D11Texture2D* customOutput,
            std::uint32_t customWidth,
            std::uint32_t customHeight,
            ID3D11Texture2D* adaptationTexture) noexcept;
        [[nodiscard]] bool copyLeftEyeProbeGrid(
            ID3D11Texture2D* source,
            std::uint32_t sourceEyeWidth,
            std::uint32_t sourceHeight,
            ID3D11Texture2D* destination) noexcept;
        void renderOutputTransferControls() noexcept;
        [[nodiscard]] bool readOutputTransferProbe(
            OutputTransferProbeCapture& capture) noexcept;
        void initializeSsaoSignalProbe() noexcept;
        void pollSsaoSignalProbe(
            SsaoSignalProbeCapture& capture) noexcept;
        void scheduleSsaoSignalProbe(
            std::size_t eyeIndex,
            std::size_t filterOutputIndex) noexcept;
        [[nodiscard]] bool copySsaoSignalProbeGrid(
            ID3D11Texture2D* source,
            std::uint32_t sourceWidth,
            std::uint32_t sourceHeight,
            ID3D11Texture2D* destination) noexcept;
        [[nodiscard]] bool readSsaoSignalProbe(
            SsaoSignalProbeCapture& capture) noexcept;
        void clearProgramResources() noexcept;
        [[nodiscard]] bool executeTechniqueSequence(
            EffectVariables& effect,
            const TechniqueSequence& sequence,
            ID3D11ShaderResourceView* input,
            Texture& output,
            Texture& temporary,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage,
            bool& resultInOutput) noexcept;
        [[nodiscard]] bool executeNamedTechnique(
            EffectVariables& effect,
            const char* name,
            Texture& output,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] RenderTargetBinding resolveRenderTarget(
            std::string_view name,
            const Texture& fallback) noexcept;
        [[nodiscard]] bool validateDirectAtlasCommit(
            ID3D11Texture2D* destinationAtlas,
            ID3D11RenderTargetView* destinationView) const noexcept;
        [[nodiscard]] bool renderEye(
            std::size_t eyeIndex,
            const StereoCameraSnapshot* camera,
            bool ssaoActive,
            const DirectionalLightSnapshot* directionalLight,
            bool contactShadowActive,
            const DFLightCaptureSnapshot* dflight,
            const SkylightingFrameParameters& skylighting,
            bool skylightingActive,
            bool reflectionsActive,
            bool enableReflections,
            bool enablePuddleReflections,
            bool enableStereoSsaoReuse,
            bool enableStereoContactShadowReuse,
            bool enableStereoSkylightingReuse,
            bool enableFoveatedReflections,
            ID3D11ShaderResourceView*& finalSdrOutput,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool finalizeCustomAdaptation(
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool drawTechnique(
            std::span<ID3DX11EffectPass* const> passes,
            ID3DX11EffectVariable* screenSize,
            ID3D11RenderTargetView* output,
            std::uint32_t width,
            std::uint32_t height,
            std::uint32_t& drawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] bool executeSsaoSsillEye(
            std::size_t eyeIndex,
            const StereoCameraSnapshot& camera,
            bool enableStereoReuse,
            ID3D11ShaderResourceView*& hdrSource,
            ID3D11ShaderResourceView*& aoSignal,
            bool& finalFilterInComposite,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool executeContactShadowEye(
            std::size_t eyeIndex,
            const StereoCameraSnapshot& camera,
            const DirectionalLightSnapshot& directionalLight,
            bool enableStereoReuse,
            ID3D11ShaderResourceView*& contactSignal,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool executeSkylightingEye(
            std::size_t eyeIndex,
            const StereoCameraSnapshot& camera,
            const DFLightCaptureSnapshot& dflight,
            const SkylightingFrameParameters& parameters,
            bool enableStereoReuse,
            ID3D11ShaderResourceView*& skylightingSignal,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool executeLightingCompositeEye(
            std::size_t eyeIndex,
            const DFLightCaptureSnapshot* dflight,
            bool ssaoActive,
            bool ssaoFinalFilterInComposite,
            bool contactShadowActive,
            bool skylightingActive,
            ID3D11ShaderResourceView* aoSignal,
            ID3D11ShaderResourceView* contactSignal,
            ID3D11ShaderResourceView* skylightingSignal,
            ID3D11ShaderResourceView*& hdrSource,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool executeReflectionEye(
            std::size_t eyeIndex,
            const StereoCameraSnapshot& camera,
            const DFLightCaptureSnapshot& dflight,
            bool enableReflections,
            bool enablePuddleReflections,
            bool enableFoveatedReflections,
            ID3D11ShaderResourceView*& hdrSource,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool drawDepthExtract(
            std::size_t eyeIndex,
            std::uint32_t& drawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool updateSsaoConstants(
            const SsaoConstants& constants,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] bool updateContactShadowConstants(
            const ContactShadowConstants& constants,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] bool updateSkylightingConstants(
            const SkylightingConstants& constants,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] bool updateReflectionConstants(
            const ReflectionConstants& constants,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] bool updateLightingCompositeConstants(
            const LightingCompositeConstants& constants,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] bool drawSkylightingPass(
            ID3D11PixelShader* shader,
            std::span<ID3D11ShaderResourceView* const> inputs,
            ID3D11RenderTargetView* output,
            std::uint32_t width,
            std::uint32_t height,
            const DFLightCaptureSnapshot& dflight,
            SkylightingPassBindings bindings,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] bool drawSsaoPass(
            ID3D11PixelShader* shader,
            std::span<ID3D11ShaderResourceView* const> inputs,
            ID3D11RenderTargetView* output,
            std::uint32_t width,
            std::uint32_t height,
            std::uint32_t& drawSubmissions,
            std::uint32_t& expectedDrawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage,
            std::uint32_t stage) noexcept;
        [[nodiscard]] bool drawGameTargetTransfer(
            ID3D11ShaderResourceView* input,
            ID3D11RenderTargetView* output,
            std::uint32_t width,
            std::uint32_t height,
            std::uint32_t outputOffsetX,
            std::uint32_t& drawSubmissions,
            HRESULT& result,
            std::uint32_t& failedStage) noexcept;
        [[nodiscard]] bool drawColorFilter(
            ID3D11ShaderResourceView* input,
            ID3D11RenderTargetView* output,
            std::size_t eyeIndex,
            std::uint32_t width,
            std::uint32_t height,
            HRESULT& result) noexcept;
        void clearPixelShaderResources() noexcept;
        void clearOutput() noexcept;

        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        std::unique_ptr<GpuFrameProfiler<32>> gpuProfiler_;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
        Microsoft::WRL::ComPtr<ID3D11Device1> device1_;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1_;
        Microsoft::WRL::ComPtr<ID3DDeviceContextState>
            isolatedContextState_;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> downsampleVertexShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> downsamplePixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> depthExtractPixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            adaptationAveragePixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            gameTargetTransferPixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            rGameLutPixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            ssaoNormalDepthPixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            ssaoEvaluatePixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            ssaoFilterPixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            contactShadowEvaluatePixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            skylightingEvaluatePixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            skylightingBlurPixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            lightingCompositePixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            reflectionTracePixelShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            reflectionCompositePixelShader_;
        Microsoft::WRL::ComPtr<ID3D11InputLayout> inputLayout_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> quadVertexBuffer_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> depthExtractConstantsBuffer_;
        Microsoft::WRL::ComPtr<ID3D11Buffer>
            colorFilterAtlasConstantsBuffer_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> ssaoConstantsBuffer_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> contactShadowConstantsBuffer_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> skylightingConstantsBuffer_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> reflectionConstantsBuffer_;
        Microsoft::WRL::ComPtr<ID3D11Buffer>
            lightingCompositeConstantsBuffer_;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> linearSampler_;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> pointSampler_;
        Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizerState_;
        Microsoft::WRL::ComPtr<ID3D11BlendState> blendState_;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> depthSourceTexture_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> depthSourceView_;
        DXGI_FORMAT depthSourceViewFormat_{ DXGI_FORMAT_UNKNOWN };
        Texture neutralPalette_;
        ResourceGraph graph_;
        ColorFilterResources colorFilter_;
        OutputTransferProbeResources outputTransferProbe_;
        SsaoSignalProbeResources ssaoSignalProbe_;
        ProgramBindings bindings_;
        std::vector<MissingEffects11TextureBinding>
            missingTextureBindings_;
        D3D_FEATURE_LEVEL selectedFeatureLevel_{};
        std::uint32_t adaptationWriteIndex_{};
        profile::SsaoSsillPreset ssaoPreset_{};
        profile::DetailedShadowPreset detailedShadowPreset_{};
        profile::SkylightingPreset skylightingPreset_{};
        profile::ReflectionPreset reflectionPreset_{};
        bool requiresDepth_{};
        bool interior_{};
        bool customAdaptation_{};
        bool originalPostProcessing_{};
        bool originalBloom_{};
        bool originalAdaptation_{};
        bool initialized_{};
    };
}
