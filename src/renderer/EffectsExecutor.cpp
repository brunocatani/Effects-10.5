#include <Windows.h>
#include "renderer/EffectsExecutor.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <d3dcompiler.h>
#include <DirectXPackedVector.h>
#include <limits>
#include <new>
#include <string>

namespace effects_10_5::renderer
{
    namespace
    {
        constexpr std::array<const char*,
            kEffectsFixedTargetSizes.size()>
            kFixedTargetVariables{
            "RenderTarget1024",
            "RenderTarget512",
            "RenderTarget256",
            "RenderTarget128",
            "RenderTarget64",
            "RenderTarget32",
            "RenderTarget16",
        };
        constexpr std::array<const char*, 6> kFullSizeTargetVariables{
            "RenderTargetRGBA32",
            "RenderTargetRGBA64",
            "RenderTargetRGBA64F",
            "RenderTargetR16F",
            "RenderTargetR32F",
            "RenderTargetRGB32F",
        };

        [[nodiscard]] std::string normalizeResourceName(
            const std::string_view name)
        {
            std::string normalized;
            normalized.reserve(name.size());
            for (const auto character : name) {
                const auto slash = character == '\\' ? '/' : character;
                normalized.push_back(static_cast<char>(std::tolower(
                    static_cast<unsigned char>(slash))));
            }
            while (normalized.starts_with("./")) {
                normalized.erase(0, 2);
            }
            return normalized;
        }

        [[nodiscard]] bool equalsIgnoreCase(
            const std::string_view left,
            const std::string_view right) noexcept
        {
            return left.size() == right.size() &&
                std::ranges::equal(
                    left,
                    right,
                    [](const char lhs, const char rhs) {
                        return std::tolower(
                                   static_cast<unsigned char>(lhs)) ==
                            std::tolower(
                                   static_cast<unsigned char>(rhs));
                    });
        }

        struct QuadVertex final
        {
            float position[3];
            float textureCoordinate[2];
        };

        constexpr std::array<QuadVertex, 4> kQuadVertices{
            QuadVertex{ { -1.0F, -1.0F, 0.0F }, { 0.0F, 1.0F } },
            QuadVertex{ { -1.0F, 1.0F, 0.0F }, { 0.0F, 0.0F } },
            QuadVertex{ { 1.0F, -1.0F, 0.0F }, { 1.0F, 1.0F } },
            QuadVertex{ { 1.0F, 1.0F, 0.0F }, { 1.0F, 0.0F } },
        };

        [[nodiscard]] D3D11_BOX toD3DBox(
            const TextureCopyRegion& region) noexcept
        {
            return {
                region.left,
                region.top,
                region.front,
                region.right,
                region.bottom,
                region.back,
            };
        }

        [[nodiscard]] ID3DX11EffectVariable* findVariable(
            ID3DX11Effect* effect,
            const char* name) noexcept
        {
            if (!effect || !name) {
                return nullptr;
            }
            auto* variable = effect->GetVariableByName(name);
            return variable && variable->IsValid() ? variable : nullptr;
        }

        [[nodiscard]] ID3DX11EffectShaderResourceVariable* findResource(
            ID3DX11Effect* effect,
            const char* name) noexcept
        {
            auto* variable = findVariable(effect, name);
            if (!variable) {
                return nullptr;
            }
            auto* resource = variable->AsShaderResource();
            return resource && resource->IsValid() ? resource : nullptr;
        }

        [[nodiscard]] ID3DX11EffectPass* findSinglePass(
            ID3DX11Effect* effect,
            const char* name) noexcept
        {
            if (!effect || !name) {
                return nullptr;
            }
            auto* technique = effect->GetTechniqueByName(name);
            if (!technique || !technique->IsValid()) {
                return nullptr;
            }
            D3DX11_TECHNIQUE_DESC description{};
            if (FAILED(technique->GetDesc(&description)) ||
                description.Passes != 1) {
                return nullptr;
            }
            auto* pass = technique->GetPassByIndex(0);
            return pass && pass->IsValid() ? pass : nullptr;
        }

        [[nodiscard]] bool passUsesResource(
            ID3DX11EffectPass* pass,
            const std::string_view resourceName,
            bool& usesResource,
            HRESULT& result) noexcept
        {
            usesResource = false;
            if (!pass) {
                result = E_POINTER;
                return false;
            }
            D3DX11_PASS_SHADER_DESC passShader{};
            result = pass->GetPixelShaderDesc(&passShader);
            if (FAILED(result)) {
                return false;
            }
            if (!passShader.pShaderVariable ||
                !passShader.pShaderVariable->IsValid()) {
                result = S_OK;
                return true;
            }

            D3DX11_EFFECT_SHADER_DESC shader{};
            result = passShader.pShaderVariable->GetShaderDesc(
                passShader.ShaderIndex,
                &shader);
            if (FAILED(result) || !shader.pBytecode ||
                shader.BytecodeLength == 0) {
                if (SUCCEEDED(result)) {
                    result = E_INVALIDARG;
                }
                return false;
            }

            Microsoft::WRL::ComPtr<ID3D11ShaderReflection> reflection;
            result = D3DReflect(
                shader.pBytecode,
                shader.BytecodeLength,
                IID_PPV_ARGS(reflection.GetAddressOf()));
            if (FAILED(result) || !reflection) {
                return false;
            }
            D3D11_SHADER_DESC description{};
            result = reflection->GetDesc(&description);
            if (FAILED(result)) {
                return false;
            }
            for (UINT index = 0;
                 index < description.BoundResources;
                 ++index) {
                D3D11_SHADER_INPUT_BIND_DESC resource{};
                result = reflection->GetResourceBindingDesc(
                    index,
                    &resource);
                if (FAILED(result)) {
                    return false;
                }
                if (resource.Name && equalsIgnoreCase(
                        resource.Name,
                        resourceName)) {
                    usesResource = true;
                    result = S_OK;
                    return true;
                }
            }
            result = S_OK;
            return true;
        }

        [[nodiscard]] bool sequenceUsesResource(
            const TechniqueSequence& sequence,
            const std::string_view resourceName,
            bool& usesResource,
            HRESULT& result) noexcept
        {
            usesResource = false;
            for (const auto& step : sequence.steps) {
                if (!step.enabled() || step.passes.empty()) {
                    continue;
                }
                for (auto* pass : step.passes) {
                    bool passUses{};
                    if (!passUsesResource(
                            pass,
                            resourceName,
                            passUses,
                            result)) {
                        return false;
                    }
                    if (passUses) {
                        usesResource = true;
                        return true;
                    }
                }
            }
            result = S_OK;
            return true;
        }

        class ScopedContextState final
        {
        public:
            ScopedContextState(
                ID3D11DeviceContext1* context,
                Microsoft::WRL::ComPtr<ID3DDeviceContextState>& isolated)
                noexcept :
                context_(context),
                isolated_(isolated)
            {
                if (context_ && isolated_) {
                    context_->SwapDeviceContextState(
                        isolated_.Get(),
                        previous_.GetAddressOf());
                    active_ = previous_ != nullptr;
                }
            }

            ~ScopedContextState() noexcept
            {
                if (!active_ || !context_ || !previous_) {
                    return;
                }
                Microsoft::WRL::ComPtr<ID3DDeviceContextState> nextIsolated;
                context_->SwapDeviceContextState(
                    previous_.Get(),
                    nextIsolated.GetAddressOf());
                if (nextIsolated) {
                    isolated_ = std::move(nextIsolated);
                }
            }

            ScopedContextState(const ScopedContextState&) = delete;
            ScopedContextState& operator=(const ScopedContextState&) = delete;

            [[nodiscard]] bool active() const noexcept { return active_; }

        private:
            ID3D11DeviceContext1* context_{};
            Microsoft::WRL::ComPtr<ID3DDeviceContextState>& isolated_;
            Microsoft::WRL::ComPtr<ID3DDeviceContextState> previous_;
            bool active_{};
        };
    }

    bool EffectsExecutor::initialize(
        ID3D11Device* device,
        const EffectsExecutorProgram& program,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        initialized_ = false;
        missingTextureBindings_.clear();
        requiresDepth_ = false;
        customAdaptation_ = false;
        originalPostProcessing_ = false;
        originalBloom_ = false;
        originalAdaptation_ = false;
        ssaoPreset_ = {};
        detailedShadowPreset_ = {};
        skylightingPreset_ = {};
        reflectionPreset_ = {};
        depthSourceTexture_.Reset();
        depthSourceView_.Reset();
        depthSourceViewFormat_ = DXGI_FORMAT_UNKNOWN;
        interior_ = false;
        result = E_POINTER;
        failedStage = 200;
        const auto mainIndex = static_cast<std::size_t>(
            profile::EffectSlot::kEffect);
        if (!device || !program.preset ||
            !program.effects[mainIndex] ||
            !program.quadVertexShader ||
            !program.downsamplePixelShader ||
            !program.depthExtractPixelShader ||
            !program.adaptationAveragePixelShader ||
            !program.gameTargetTransferPixelShader ||
            !program.rGameLutPixelShader ||
            !program.ssaoNormalDepthPixelShader ||
            !program.ssaoEvaluatePixelShader ||
            !program.ssaoFilterPixelShader ||
            !program.contactShadowEvaluatePixelShader ||
            !program.skylightingEvaluatePixelShader ||
            !program.skylightingBlurPixelShader ||
            !program.lightingCompositePixelShader ||
            !program.reflectionTracePixelShader ||
            !program.reflectionCompositePixelShader) {
            return false;
        }

        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(context.GetAddressOf());
        if (!context) {
            failedStage = 201;
            return false;
        }

        Microsoft::WRL::ComPtr<ID3D11Device1> device1;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1;
        result = device->QueryInterface(IID_PPV_ARGS(device1.GetAddressOf()));
        if (FAILED(result) || !device1) {
            failedStage = 202;
            return false;
        }
        result = context->QueryInterface(IID_PPV_ARGS(context1.GetAddressOf()));
        if (FAILED(result) || !context1) {
            failedStage = 203;
            return false;
        }

        constexpr std::array featureLevels{
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0,
        };
        Microsoft::WRL::ComPtr<ID3DDeviceContextState> contextState;
        D3D_FEATURE_LEVEL selectedFeatureLevel{};
        result = device1->CreateDeviceContextState(
            0,
            featureLevels.data(),
            static_cast<UINT>(featureLevels.size()),
            D3D11_SDK_VERSION,
            __uuidof(ID3D11Device),
            &selectedFeatureLevel,
            contextState.GetAddressOf());
        if (FAILED(result) || !contextState) {
            failedStage = 204;
            return false;
        }

        device_ = device;
        context_ = std::move(context);
        device1_ = std::move(device1);
        context1_ = std::move(context1);
        isolatedContextState_ = std::move(contextState);
        selectedFeatureLevel_ = selectedFeatureLevel;
        gpuProfiler_ = std::make_unique<GpuFrameProfiler<32>>();
        if (!gpuProfiler_->initialize(device_.Get())) {
            gpuProfiler_.reset();
        }

        if (!resolveProgramBindings(program, result, failedStage) ||
            !createStaticObjects(program, result, failedStage)) {
            return false;
        }

        for (const auto& effect : bindings_.effects) {
            if (!effect.graph.effect) {
                continue;
            }
            if (auto* palette = findResource(
                    effect.graph.effect,
                    "TexturePalette")) {
                result = palette->SetResource(
                    program.paletteTexture ? program.paletteTexture :
                                             neutralPalette_.srv.Get());
                if (FAILED(result)) {
                    failedStage = 218;
                    return false;
                }
            }
        }

        initialized_ = true;
        result = S_OK;
        failedStage = 0;
        return true;
    }

    bool EffectsExecutor::resolveProgramBindings(
        const EffectsExecutorProgram& program,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        bindings_ = {};
        if (!program.preset) {
            result = E_POINTER;
            failedStage = 205;
            return false;
        }
        originalPostProcessing_ =
            program.preset->hostPolicy.useOriginalPostProcessing;
        originalBloom_ = program.preset->hostPolicy.useOriginalBloom;
        originalAdaptation_ =
            program.preset->hostPolicy.useOriginalAdaptation;
        ssaoPreset_ = program.preset->ssaoSsill;
        detailedShadowPreset_ = program.preset->detailedShadow;
        skylightingPreset_ = program.preset->skylighting;
        reflectionPreset_ = program.preset->reflections;
        const auto effectiveSequence =
            [&](const std::size_t index,
                const EffectVariables& effect) noexcept
                -> const TechniqueSequence* {
            if (index == static_cast<std::size_t>(
                    profile::EffectSlot::kEffect) &&
                originalPostProcessing_) {
                return effect.graph.find("ORIGINALPOSTPROCESS");
            }
            return effect.graph.selected();
        };
        for (std::size_t index = 0;
             index < program.effects.size();
             ++index) {
            const auto& preset = program.preset->effects[index];
            auto* effect = program.effects[index];
            if (!preset.present || !preset.enabled) {
                if (effect) {
                    result = E_INVALIDARG;
                    failedStage = static_cast<std::uint32_t>(206 + index);
                    return false;
                }
                continue;
            }
            if (!effect) {
                result = E_POINTER;
                failedStage = static_cast<std::uint32_t>(206 + index);
                return false;
            }

            auto& variables = bindings_.effects[index];
            std::string diagnostic;
            if (!buildEffects11EffectBinding(
                    effect,
                    static_cast<profile::EffectSlot>(index),
                    preset,
                    variables.graph,
                    diagnostic,
                    program.preset)) {
                result = E_INVALIDARG;
                failedStage = static_cast<std::uint32_t>(206 + index);
                return false;
            }
            variables.screenSize = findVariable(effect, "ScreenSize");
            variables.textureOriginal = findResource(
                effect, "TextureOriginal");
            variables.textureColor = findResource(effect, "TextureColor");
            variables.textureDownsampled = findResource(
                effect, "TextureDownsampled");
            variables.textureDepth = findResource(effect, "TextureDepth");
            variables.textureBloom = findResource(effect, "TextureBloom");
            variables.textureLens = findResource(effect, "TextureLens");
            variables.textureAdaptation = findResource(
                effect, "TextureAdaptation");
            variables.textureCurrent = findResource(
                effect, "TextureCurrent");
            variables.texturePrevious = findResource(
                effect, "TexturePrevious");
            for (std::size_t target = 0;
                 target < kFixedTargetVariables.size();
                 ++target) {
                variables.fixedTargets[target] = findResource(
                    effect, kFixedTargetVariables[target]);
            }
            for (std::size_t target = 0;
                 target < kFullSizeTargetVariables.size();
                 ++target) {
                variables.fullSizeTargets[target] = findResource(
                    effect, kFullSizeTargetVariables[target]);
            }

            for (const auto& texture : variables.graph.customTextures) {
                const auto requested = normalizeResourceName(
                    texture.resourceName);
                const auto found = std::ranges::find_if(
                    program.customTextures,
                    [&](const Effects11TextureResource& candidate) {
                        return normalizeResourceName(
                            candidate.resourceName) == requested;
                    });
                const auto bound = found != program.customTextures.end() &&
                    found->view;
                if (bound) {
                    result = texture.variable->SetResource(found->view);
                    if (FAILED(result)) {
                        failedStage = static_cast<std::uint32_t>(212 + index);
                        return false;
                    }
                    continue;
                }

                std::array<const TechniqueSequence*, 2> sequences{};
                if (index == static_cast<std::size_t>(
                        profile::EffectSlot::kAdaptation)) {
                    sequences = {
                        variables.graph.find("Downsample"),
                        variables.graph.find("Draw"),
                    };
                } else {
                    sequences[0] = effectiveSequence(index, variables);
                }
                bool usedBySelectedSequence{};
                for (const auto* sequence : sequences) {
                    if (!sequence) {
                        continue;
                    }
                    bool usesTexture{};
                    if (!sequenceUsesResource(
                            *sequence,
                            texture.variableName,
                            usesTexture,
                            result)) {
                        failedStage = static_cast<std::uint32_t>(
                            212 + index);
                        return false;
                    }
                    if (usesTexture) {
                        usedBySelectedSequence = true;
                        break;
                    }
                }
                if (!usedBySelectedSequence) {
                    continue;
                }

                result = texture.variable->SetResource(nullptr);
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(212 + index);
                    return false;
                }
                try {
                    missingTextureBindings_.push_back({
                        static_cast<profile::EffectSlot>(index),
                        texture.variableName,
                        texture.resourceName,
                    });
                } catch (const std::bad_alloc&) {
                    result = E_OUTOFMEMORY;
                    failedStage = static_cast<std::uint32_t>(212 + index);
                    return false;
                }
            }
        }

        auto& main = bindings_.effects[static_cast<std::size_t>(
            profile::EffectSlot::kEffect)];
        if (!effectiveSequence(
                static_cast<std::size_t>(profile::EffectSlot::kEffect),
                main) ||
            !main.textureColor) {
            result = E_INVALIDARG;
            failedStage = 211;
            return false;
        }
        bindings_.probeOriginalPass = findSinglePass(
            main.graph.effect,
            "ORIGINALPOSTPROCESS");
        bindings_.probeScreenSize = main.screenSize;
        bindings_.probeBloom = main.textureBloom;
        requiresDepth_ = false;
        for (std::size_t index = 0;
             index < bindings_.effects.size();
             ++index) {
            const auto& effect = bindings_.effects[index];
            if (!effect.graph.effect) {
                continue;
            }
            std::array<const TechniqueSequence*, 2> sequences{};
            if (index == static_cast<std::size_t>(
                    profile::EffectSlot::kAdaptation)) {
                sequences = {
                    effect.graph.find("Downsample"),
                    effect.graph.find("Draw"),
                };
            } else {
                sequences[0] = effectiveSequence(index, effect);
            }
            for (const auto* sequence : sequences) {
                if (!sequence) {
                    continue;
                }
                bool sequenceUsesDepth{};
                if (!sequenceUsesResource(
                        *sequence,
                        "TextureDepth",
                        sequenceUsesDepth,
                        result)) {
                    failedStage = static_cast<std::uint32_t>(
                        219 + index);
                    return false;
                }
                if (sequenceUsesDepth) {
                    if (!effect.textureDepth) {
                        result = E_INVALIDARG;
                        failedStage = static_cast<std::uint32_t>(
                            219 + index);
                        return false;
                    }
                    requiresDepth_ = true;
                    break;
                }
            }
            if (requiresDepth_) {
                break;
            }
        }
        customAdaptation_ = bindings_.effects[static_cast<std::size_t>(
            profile::EffectSlot::kAdaptation)].graph.effect != nullptr;
        const auto customBloom = bindings_.effects[static_cast<std::size_t>(
            profile::EffectSlot::kBloom)].graph.effect != nullptr;
        if ((originalBloom_ && customBloom) ||
            (originalAdaptation_ && customAdaptation_)) {
            result = E_UNEXPECTED;
            failedStage = 225;
            return false;
        }
        result = S_OK;
        return true;
    }

    bool EffectsExecutor::applyWeather(
        const std::uint32_t currentWeatherId,
        const std::uint32_t outgoingWeatherId,
        const float blend,
        const bool interior,
        const std::array<float, 4>& timeOfDay1,
        const std::array<float, 4>& timeOfDay2,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (!initialized_ || !std::isfinite(blend) ||
            !std::ranges::all_of(timeOfDay1, [](const float value) {
                return std::isfinite(value);
            }) ||
            !std::ranges::all_of(timeOfDay2, [](const float value) {
                return std::isfinite(value);
            })) {
            result = E_INVALIDARG;
            failedStage = 219;
            return false;
        }
        const auto weight = std::clamp(blend, 0.0F, 1.0F);
        for (std::size_t effectIndex = 0;
             effectIndex < bindings_.effects.size();
             ++effectIndex) {
            for (auto& weather :
                 bindings_.effects[effectIndex].graph.weatherVariables) {
                auto current = weather.baseValue;
                auto outgoing = weather.baseValue;
                if (!(interior && _stricmp(
                        weather.separation.c_str(),
                        "ExteriorWeather") == 0)) {
                    if (const auto found = weather.values.find(
                            currentWeatherId);
                        found != weather.values.end()) {
                        current = found->second;
                    }
                    if (const auto found = weather.values.find(
                            outgoingWeatherId);
                        found != weather.values.end()) {
                        outgoing = found->second;
                    }
                }
                std::array<float, 4> value{};
                for (std::uint8_t component = 0;
                     component < weather.components;
                     ++component) {
                    value[component] = outgoing[component] + weight *
                        (current[component] - outgoing[component]);
                }
                if (weather.scalar) {
                    auto* scalar = weather.variable->AsScalar();
                    result = scalar && scalar->IsValid() ?
                        scalar->SetFloat(value[0]) : E_POINTER;
                } else {
                    auto* vector = weather.variable->AsVector();
                    result = vector && vector->IsValid() ?
                        vector->SetFloatVector(value.data()) : E_POINTER;
                }
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(
                        220 + effectIndex);
                    return false;
                }
            }

            const std::array timeWeights{
                timeOfDay1[0],
                timeOfDay1[1],
                timeOfDay1[2],
                timeOfDay1[3],
                timeOfDay2[0],
                timeOfDay2[1],
                interior ? 1.0F : 0.0F,
            };
            for (auto& time :
                 bindings_.effects[effectIndex].graph.timeVariables) {
                if (interior && _stricmp(
                        time.separation.c_str(),
                        "ExteriorWeather") == 0) {
                    continue;
                }
                std::array<float, 4> value{};
                float totalWeight{};
                for (const auto& source : time.sources) {
                    const auto periodIndex = static_cast<std::size_t>(
                        source.period);
                    if (periodIndex >= timeWeights.size() ||
                        timeWeights[periodIndex] <= 0.0F ||
                        !source.variable || !source.variable->IsValid()) {
                        continue;
                    }
                    std::array<float, 4> sourceValue{};
                    if (time.scalar) {
                        auto* scalar = source.variable->AsScalar();
                        result = scalar && scalar->IsValid() ?
                            scalar->GetFloat(&sourceValue[0]) : E_POINTER;
                    } else {
                        auto* vector = source.variable->AsVector();
                        result = vector && vector->IsValid() ?
                            vector->GetFloatVector(sourceValue.data()) :
                            E_POINTER;
                    }
                    if (FAILED(result)) {
                        failedStage = static_cast<std::uint32_t>(
                            230 + effectIndex);
                        return false;
                    }
                    const auto sourceWeight = timeWeights[periodIndex];
                    totalWeight += sourceWeight;
                    for (std::uint8_t component = 0;
                         component < time.components;
                         ++component) {
                        value[component] +=
                            sourceValue[component] * sourceWeight;
                    }
                }
                if (totalWeight <= 0.0F) {
                    continue;
                }
                for (std::uint8_t component = 0;
                     component < time.components;
                     ++component) {
                    value[component] /= totalWeight;
                }
                if (time.scalar) {
                    auto* scalar = time.target->AsScalar();
                    result = scalar && scalar->IsValid() ?
                        scalar->SetFloat(value[0]) : E_POINTER;
                } else {
                    auto* vector = time.target->AsVector();
                    result = vector && vector->IsValid() ?
                        vector->SetFloatVector(value.data()) : E_POINTER;
                }
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(
                        230 + effectIndex);
                    return false;
                }
            }
        }
        interior_ = interior;
        result = S_OK;
        failedStage = 0;
        return true;
    }

    bool EffectsExecutor::createStaticObjects(
        const EffectsExecutorProgram& program,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        D3D11_BUFFER_DESC bufferDescription{};
        bufferDescription.ByteWidth = sizeof(kQuadVertices);
        bufferDescription.Usage = D3D11_USAGE_IMMUTABLE;
        bufferDescription.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA bufferData{};
        bufferData.pSysMem = kQuadVertices.data();
        result = device_->CreateBuffer(
            &bufferDescription,
            &bufferData,
            quadVertexBuffer_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 212;
            return false;
        }

        result = device_->CreateVertexShader(
            program.quadVertexShader->GetBufferPointer(),
            program.quadVertexShader->GetBufferSize(),
            nullptr,
            downsampleVertexShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 213;
            return false;
        }
        result = device_->CreatePixelShader(
            program.downsamplePixelShader->GetBufferPointer(),
            program.downsamplePixelShader->GetBufferSize(),
            nullptr,
            downsamplePixelShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 214;
            return false;
        }
        result = device_->CreatePixelShader(
            program.depthExtractPixelShader->GetBufferPointer(),
            program.depthExtractPixelShader->GetBufferSize(),
            nullptr,
            depthExtractPixelShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 371;
            return false;
        }
        result = device_->CreatePixelShader(
            program.adaptationAveragePixelShader->GetBufferPointer(),
            program.adaptationAveragePixelShader->GetBufferSize(),
            nullptr,
            adaptationAveragePixelShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 280;
            return false;
        }
        result = device_->CreatePixelShader(
            program.gameTargetTransferPixelShader->GetBufferPointer(),
            program.gameTargetTransferPixelShader->GetBufferSize(),
            nullptr,
            gameTargetTransferPixelShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 279;
            return false;
        }
        result = device_->CreatePixelShader(
            program.rGameLutPixelShader->GetBufferPointer(),
            program.rGameLutPixelShader->GetBufferSize(),
            nullptr,
            rGameLutPixelShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 310;
            return false;
        }
        const std::array ssaoShaders{
            std::pair{
                program.ssaoNormalDepthPixelShader,
                ssaoNormalDepthPixelShader_.GetAddressOf(),
            },
            std::pair{
                program.ssaoEvaluatePixelShader,
                ssaoEvaluatePixelShader_.GetAddressOf(),
            },
            std::pair{
                program.ssaoFilterPixelShader,
                ssaoFilterPixelShader_.GetAddressOf(),
            },
        };
        for (std::size_t index = 0; index < ssaoShaders.size(); ++index) {
            result = device_->CreatePixelShader(
                ssaoShaders[index].first->GetBufferPointer(),
                ssaoShaders[index].first->GetBufferSize(),
                nullptr,
                ssaoShaders[index].second);
            if (FAILED(result)) {
                failedStage = static_cast<std::uint32_t>(311 + index);
                return false;
            }
        }
        const std::array contactShadowShaders{ std::pair{
            program.contactShadowEvaluatePixelShader,
            contactShadowEvaluatePixelShader_.GetAddressOf(),
        } };
        for (std::size_t index = 0;
             index < contactShadowShaders.size();
             ++index) {
            result = device_->CreatePixelShader(
                contactShadowShaders[index].first->GetBufferPointer(),
                contactShadowShaders[index].first->GetBufferSize(),
                nullptr,
                contactShadowShaders[index].second);
            if (FAILED(result)) {
                failedStage = static_cast<std::uint32_t>(377 + index);
                return false;
            }
        }
        const std::array skylightingShaders{
            std::pair{
                program.skylightingEvaluatePixelShader,
                skylightingEvaluatePixelShader_.GetAddressOf(),
            },
            std::pair{
                program.skylightingBlurPixelShader,
                skylightingBlurPixelShader_.GetAddressOf(),
            },
        };
        for (std::size_t index = 0; index < skylightingShaders.size(); ++index) {
            result = device_->CreatePixelShader(
                skylightingShaders[index].first->GetBufferPointer(),
                skylightingShaders[index].first->GetBufferSize(),
                nullptr,
                skylightingShaders[index].second);
            if (FAILED(result)) {
                failedStage = static_cast<std::uint32_t>(385 + index);
                return false;
            }
        }
        result = device_->CreatePixelShader(
            program.lightingCompositePixelShader->GetBufferPointer(),
            program.lightingCompositePixelShader->GetBufferSize(),
            nullptr,
            lightingCompositePixelShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 397;
            return false;
        }
        result = device_->CreatePixelShader(
            program.reflectionTracePixelShader->GetBufferPointer(),
            program.reflectionTracePixelShader->GetBufferSize(),
            nullptr,
            reflectionTracePixelShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 398;
            return false;
        }
        result = device_->CreatePixelShader(
            program.reflectionCompositePixelShader->GetBufferPointer(),
            program.reflectionCompositePixelShader->GetBufferSize(),
            nullptr,
            reflectionCompositePixelShader_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 399;
            return false;
        }

        constexpr std::array inputElements{
            D3D11_INPUT_ELEMENT_DESC{
                "POSITION",
                0,
                DXGI_FORMAT_R32G32B32_FLOAT,
                0,
                0,
                D3D11_INPUT_PER_VERTEX_DATA,
                0,
            },
            D3D11_INPUT_ELEMENT_DESC{
                "TEXCOORD",
                0,
                DXGI_FORMAT_R32G32_FLOAT,
                0,
                12,
                D3D11_INPUT_PER_VERTEX_DATA,
                0,
            },
        };
        result = device_->CreateInputLayout(
            inputElements.data(),
            static_cast<UINT>(inputElements.size()),
            program.quadVertexShader->GetBufferPointer(),
            program.quadVertexShader->GetBufferSize(),
            inputLayout_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 215;
            return false;
        }

        D3D11_SAMPLER_DESC samplerDescription{};
        samplerDescription.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samplerDescription.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDescription.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDescription.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDescription.ComparisonFunc = D3D11_COMPARISON_NEVER;
        samplerDescription.MinLOD = 0.0F;
        samplerDescription.MaxLOD = D3D11_FLOAT32_MAX;
        result = device_->CreateSamplerState(
            &samplerDescription,
            linearSampler_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 216;
            return false;
        }
        samplerDescription.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        result = device_->CreateSamplerState(
            &samplerDescription,
            pointSampler_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 315;
            return false;
        }

        D3D11_BUFFER_DESC ssaoBufferDescription{};
        ssaoBufferDescription.ByteWidth = sizeof(SsaoConstants);
        ssaoBufferDescription.Usage = D3D11_USAGE_DYNAMIC;
        ssaoBufferDescription.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        ssaoBufferDescription.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        result = device_->CreateBuffer(
            &ssaoBufferDescription,
            nullptr,
            ssaoConstantsBuffer_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 316;
            return false;
        }
        D3D11_BUFFER_DESC contactShadowBufferDescription{};
        contactShadowBufferDescription.ByteWidth =
            sizeof(ContactShadowConstants);
        contactShadowBufferDescription.Usage = D3D11_USAGE_DYNAMIC;
        contactShadowBufferDescription.BindFlags =
            D3D11_BIND_CONSTANT_BUFFER;
        contactShadowBufferDescription.CPUAccessFlags =
            D3D11_CPU_ACCESS_WRITE;
        result = device_->CreateBuffer(
            &contactShadowBufferDescription,
            nullptr,
            contactShadowConstantsBuffer_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 379;
            return false;
        }
        D3D11_BUFFER_DESC skylightingBufferDescription{};
        skylightingBufferDescription.ByteWidth =
            sizeof(SkylightingConstants);
        skylightingBufferDescription.Usage = D3D11_USAGE_DYNAMIC;
        skylightingBufferDescription.BindFlags =
            D3D11_BIND_CONSTANT_BUFFER;
        skylightingBufferDescription.CPUAccessFlags =
            D3D11_CPU_ACCESS_WRITE;
        result = device_->CreateBuffer(
            &skylightingBufferDescription,
            nullptr,
            skylightingConstantsBuffer_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 388;
            return false;
        }
        D3D11_BUFFER_DESC reflectionBufferDescription{};
        reflectionBufferDescription.ByteWidth =
            sizeof(ReflectionConstants);
        reflectionBufferDescription.Usage = D3D11_USAGE_DYNAMIC;
        reflectionBufferDescription.BindFlags =
            D3D11_BIND_CONSTANT_BUFFER;
        reflectionBufferDescription.CPUAccessFlags =
            D3D11_CPU_ACCESS_WRITE;
        result = device_->CreateBuffer(
            &reflectionBufferDescription,
            nullptr,
            reflectionConstantsBuffer_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 400;
            return false;
        }
        D3D11_BUFFER_DESC lightingCompositeBufferDescription{};
        lightingCompositeBufferDescription.ByteWidth =
            sizeof(LightingCompositeConstants);
        lightingCompositeBufferDescription.Usage = D3D11_USAGE_DYNAMIC;
        lightingCompositeBufferDescription.BindFlags =
            D3D11_BIND_CONSTANT_BUFFER;
        lightingCompositeBufferDescription.CPUAccessFlags =
            D3D11_CPU_ACCESS_WRITE;
        result = device_->CreateBuffer(
            &lightingCompositeBufferDescription,
            nullptr,
            lightingCompositeConstantsBuffer_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 401;
            return false;
        }
        D3D11_BUFFER_DESC depthExtractBufferDescription{};
        depthExtractBufferDescription.ByteWidth =
            sizeof(DepthExtractConstants);
        depthExtractBufferDescription.Usage = D3D11_USAGE_DYNAMIC;
        depthExtractBufferDescription.BindFlags =
            D3D11_BIND_CONSTANT_BUFFER;
        depthExtractBufferDescription.CPUAccessFlags =
            D3D11_CPU_ACCESS_WRITE;
        result = device_->CreateBuffer(
            &depthExtractBufferDescription,
            nullptr,
            depthExtractConstantsBuffer_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 372;
            return false;
        }
        D3D11_BUFFER_DESC colorFilterBufferDescription{};
        colorFilterBufferDescription.ByteWidth =
            sizeof(ColorFilterAtlasConstants);
        colorFilterBufferDescription.Usage = D3D11_USAGE_DYNAMIC;
        colorFilterBufferDescription.BindFlags =
            D3D11_BIND_CONSTANT_BUFFER;
        colorFilterBufferDescription.CPUAccessFlags =
            D3D11_CPU_ACCESS_WRITE;
        result = device_->CreateBuffer(
            &colorFilterBufferDescription,
            nullptr,
            colorFilterAtlasConstantsBuffer_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 373;
            return false;
        }

        D3D11_RASTERIZER_DESC rasterizerDescription{};
        rasterizerDescription.FillMode = D3D11_FILL_SOLID;
        rasterizerDescription.CullMode = D3D11_CULL_NONE;
        rasterizerDescription.DepthClipEnable = TRUE;
        result = device_->CreateRasterizerState(
            &rasterizerDescription,
            rasterizerState_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 217;
            return false;
        }

        D3D11_BLEND_DESC blendDescription{};
        blendDescription.RenderTarget[0].RenderTargetWriteMask =
            D3D11_COLOR_WRITE_ENABLE_ALL;
        result = device_->CreateBlendState(
            &blendDescription,
            blendState_.GetAddressOf());
        if (FAILED(result)) {
            failedStage = 217;
            return false;
        }

        if (!createNeutralPalette(neutralPalette_, result)) {
            failedStage = 217;
            return false;
        }
        return true;
    }

    bool EffectsExecutor::createTexture(
        const std::uint32_t width,
        const std::uint32_t height,
        const DXGI_FORMAT format,
        const std::uint32_t bindFlags,
        Texture& texture,
        HRESULT& result) noexcept
    {
        D3D11_TEXTURE2D_DESC description{};
        description.Width = width;
        description.Height = height;
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = format;
        description.SampleDesc = { 1, 0 };
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = bindFlags;
        result = device_->CreateTexture2D(
            &description,
            nullptr,
            texture.texture.GetAddressOf());
        if (FAILED(result)) {
            return false;
        }
        if ((bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0) {
            result = device_->CreateShaderResourceView(
                texture.texture.Get(),
                nullptr,
                texture.srv.GetAddressOf());
            if (FAILED(result)) {
                return false;
            }
        }
        if ((bindFlags & D3D11_BIND_RENDER_TARGET) != 0) {
            result = device_->CreateRenderTargetView(
                texture.texture.Get(),
                nullptr,
                texture.rtv.GetAddressOf());
            if (FAILED(result)) {
                return false;
            }
        }
        texture.width = width;
        texture.height = height;
        return true;
    }

    bool EffectsExecutor::ensureDepthSourceView(
        const EffectsDepthResource& depthResource,
        HRESULT& result) noexcept
    {
        if (depthSourceTexture_.Get() == depthResource.texture &&
            depthSourceView_ &&
            depthSourceViewFormat_ == depthResource.shaderResourceFormat) {
            result = S_OK;
            return true;
        }
        if (!depthResource.accepted() ||
            (depthResource.description.BindFlags &
                D3D11_BIND_SHADER_RESOURCE) == 0) {
            result = E_INVALIDARG;
            return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC description{};
        description.Format = depthResource.shaderResourceFormat;
        description.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        description.Texture2D.MostDetailedMip = 0;
        description.Texture2D.MipLevels = 1;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> replacement;
        result = device_->CreateShaderResourceView(
            depthResource.texture,
            &description,
            replacement.GetAddressOf());
        if (FAILED(result) || !replacement) {
            return false;
        }

        depthSourceTexture_ = depthResource.texture;
        depthSourceView_ = std::move(replacement);
        depthSourceViewFormat_ = depthResource.shaderResourceFormat;
        result = S_OK;
        return true;
    }

    bool EffectsExecutor::ensureColorFilterResources(
        ID3D11Texture2D* sourceAtlas,
        const std::uint32_t atlasWidth,
        const std::uint32_t atlasHeight,
        const DXGI_FORMAT format,
        bool& resourcesCreated,
        HRESULT& result) noexcept
    {
        resourcesCreated = false;
        if (!sourceAtlas || atlasWidth == 0 || atlasHeight == 0 ||
            format == DXGI_FORMAT_UNKNOWN) {
            result = E_INVALIDARG;
            return false;
        }
        if (colorFilter_.sourceTexture.Get() == sourceAtlas &&
            colorFilter_.atlasWidth == atlasWidth &&
            colorFilter_.atlasHeight == atlasHeight &&
            colorFilter_.format == format &&
            colorFilter_.sourceView && colorFilter_.output.texture &&
            colorFilter_.output.rtv) {
            result = S_OK;
            return true;
        }

        ColorFilterResources replacement{};
        result = device_->CreateShaderResourceView(
            sourceAtlas,
            nullptr,
            replacement.sourceView.GetAddressOf());
        if (FAILED(result) || !replacement.sourceView) {
            return false;
        }
        if (!createTexture(
                atlasWidth,
                atlasHeight,
                format,
                D3D11_BIND_RENDER_TARGET,
                replacement.output,
                result)) {
            return false;
        }
        replacement.sourceTexture = sourceAtlas;
        replacement.atlasWidth = atlasWidth;
        replacement.atlasHeight = atlasHeight;
        replacement.format = format;
        colorFilter_ = std::move(replacement);
        resourcesCreated = true;
        result = S_OK;
        return true;
    }

    bool EffectsExecutor::createDownsampleTexture(
        DownsampleTexture& texture,
        HRESULT& result) noexcept
    {
        D3D11_TEXTURE2D_DESC description{};
        description.Width = kEffectsDownsampleSize;
        description.Height = kEffectsDownsampleSize;
        description.MipLevels = 3;
        description.ArraySize = 1;
        description.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        description.SampleDesc = { 1, 0 };
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = D3D11_BIND_RENDER_TARGET |
            D3D11_BIND_SHADER_RESOURCE;
        description.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        result = device_->CreateTexture2D(
            &description,
            nullptr,
            texture.texture.GetAddressOf());
        if (FAILED(result)) {
            return false;
        }

        D3D11_RENDER_TARGET_VIEW_DESC rtvDescription{};
        rtvDescription.Format = description.Format;
        rtvDescription.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rtvDescription.Texture2D.MipSlice = 0;
        result = device_->CreateRenderTargetView(
            texture.texture.Get(),
            &rtvDescription,
            texture.rtv.GetAddressOf());
        if (FAILED(result)) {
            return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDescription{};
        srvDescription.Format = description.Format;
        srvDescription.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDescription.Texture2D.MostDetailedMip = 0;
        srvDescription.Texture2D.MipLevels = 1;
        result = device_->CreateShaderResourceView(
            texture.texture.Get(),
            &srvDescription,
            texture.baseSrv.GetAddressOf());
        if (FAILED(result)) {
            return false;
        }
        srvDescription.Texture2D.MostDetailedMip = 2;
        srvDescription.Texture2D.MipLevels = 1;
        result = device_->CreateShaderResourceView(
            texture.texture.Get(),
            &srvDescription,
            texture.blurrySrv.GetAddressOf());
        if (FAILED(result)) {
            return false;
        }
        srvDescription.Texture2D.MostDetailedMip = 0;
        srvDescription.Texture2D.MipLevels = 3;
        result = device_->CreateShaderResourceView(
            texture.texture.Get(),
            &srvDescription,
            texture.chainSrv.GetAddressOf());
        return SUCCEEDED(result);
    }

    bool EffectsExecutor::createNeutralPalette(
        Texture& texture,
        HRESULT& result) noexcept
    {
        std::array<std::uint32_t, 256> pixels{};
        for (std::uint32_t value = 0; value < pixels.size(); ++value) {
            pixels[value] = value | (value << 8U) | (value << 16U) |
                0xFF000000U;
        }

        D3D11_TEXTURE2D_DESC description{};
        description.Width = static_cast<UINT>(pixels.size());
        description.Height = 1;
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc = { 1, 0 };
        description.Usage = D3D11_USAGE_IMMUTABLE;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{};
        data.pSysMem = pixels.data();
        data.SysMemPitch = static_cast<UINT>(sizeof(pixels));
        result = device_->CreateTexture2D(
            &description,
            &data,
            texture.texture.GetAddressOf());
        if (FAILED(result)) {
            return false;
        }
        result = device_->CreateShaderResourceView(
            texture.texture.Get(),
            nullptr,
            texture.srv.GetAddressOf());
        return SUCCEEDED(result);
    }

    bool EffectsExecutor::ensureResourceGraph(
        const std::uint32_t eyeWidth,
        const std::uint32_t eyeHeight,
        const EffectsDepthResource* depthResource,
        const bool ssaoActive,
        const bool contactShadowActive,
        const bool skylightingActive,
        const bool reflectionsActive,
        const bool directAtlasCommit,
        const StereoLayoutInspection* originalBloomLayout,
        bool& resourcesCreated,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        resourcesCreated = false;
        const auto depthRequired = requiresDepth_ || ssaoActive ||
            contactShadowActive || skylightingActive || reflectionsActive;
        const auto depthResourceFormat = depthRequired && depthResource ?
            depthResource->description.Format : DXGI_FORMAT_UNKNOWN;
        const auto depthShaderResourceFormat =
            depthRequired && depthResource ?
                depthResource->shaderResourceFormat :
                DXGI_FORMAT_UNKNOWN;
        const auto originalBloomEyeWidth = originalBloomLayout ?
            originalBloomLayout->eyeWidth : 0;
        const auto originalBloomEyeHeight = originalBloomLayout ?
            originalBloomLayout->eyeHeight : 0;
        if (graph_.hdrInput.texture && graph_.eyeWidth == eyeWidth &&
            graph_.eyeHeight == eyeHeight &&
            graph_.originalBloomEyeWidth == originalBloomEyeWidth &&
            graph_.originalBloomEyeHeight == originalBloomEyeHeight &&
            graph_.ssao.allocated == ssaoActive &&
            graph_.contactShadows.allocated == contactShadowActive &&
            graph_.skylighting.allocated == skylightingActive &&
            graph_.reflections.allocated == reflectionsActive &&
            graph_.directAtlasCommit == directAtlasCommit &&
            graph_.depthAllocated == depthRequired &&
            graph_.depthResourceFormat == depthResourceFormat &&
            graph_.depthShaderResourceFormat ==
                depthShaderResourceFormat) {
            initializeOutputTransferProbe();
            initializeSsaoSignalProbe();
            return true;
        }

        ResourceGraph newGraph{};
        if (!createResourceGraph(
                eyeWidth,
                eyeHeight,
                depthResource,
                ssaoActive,
                contactShadowActive,
                skylightingActive,
                reflectionsActive,
                directAtlasCommit,
                originalBloomLayout,
                newGraph,
                result,
                failedStage)) {
            return false;
        }
        if (!bindResourceGraph(newGraph, result, failedStage)) {
            clearProgramResources();
            return false;
        }
        graph_ = std::move(newGraph);
        initializeOutputTransferProbe();
        initializeSsaoSignalProbe();
        resourcesCreated = true;
        return true;
    }

    bool EffectsExecutor::createResourceGraph(
        const std::uint32_t eyeWidth,
        const std::uint32_t eyeHeight,
        const EffectsDepthResource* depthResource,
        const bool ssaoActive,
        const bool contactShadowActive,
        const bool skylightingActive,
        const bool reflectionsActive,
        const bool directAtlasCommit,
        const StereoLayoutInspection* originalBloomLayout,
        ResourceGraph& graph,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        constexpr auto shaderAndTarget = D3D11_BIND_SHADER_RESOURCE |
            D3D11_BIND_RENDER_TARGET;
        if (!createTexture(
                eyeWidth,
                eyeHeight,
                DXGI_FORMAT_R11G11B10_FLOAT,
                D3D11_BIND_SHADER_RESOURCE,
                graph.hdrInput,
                result)) {
            failedStage = 220;
            return false;
        }
        const auto depthRequired = requiresDepth_ || ssaoActive ||
            contactShadowActive || skylightingActive || reflectionsActive;
        if (depthRequired) {
            if (!depthResource || !depthResource->accepted()) {
                failedStage = 281;
                return false;
            }
            for (auto& depthInput : graph.depthInputs) {
                if (!createTexture(
                        eyeWidth,
                        eyeHeight,
                        DXGI_FORMAT_R32_FLOAT,
                        shaderAndTarget,
                        depthInput,
                        result)) {
                    failedStage = 281;
                    return false;
                }
            }
            graph.depthResourceFormat =
                depthResource->description.Format;
            graph.depthShaderResourceFormat =
                depthResource->shaderResourceFormat;
            graph.depthAllocated = true;
        }
        const std::array hdrIntermediates{
            &graph.prePassOutput,
            &graph.prePassTemp,
        };
        for (std::size_t index = 0;
             index < hdrIntermediates.size();
             ++index) {
            if (!createTexture(
                    eyeWidth,
                    eyeHeight,
                    DXGI_FORMAT_R16G16B16A16_FLOAT,
                    shaderAndTarget,
                    *hdrIntermediates[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(282 + index);
                return false;
            }
        }
        if (!createDownsampleTexture(graph.downsample, result)) {
            failedStage = 221;
            return false;
        }
        for (std::size_t index = 0;
             index < graph.fixedTargets.size();
             ++index) {
            if (!createTexture(
                    kEffectsFixedTargetSizes[index],
                    kEffectsFixedTargetSizes[index],
                    DXGI_FORMAT_R16G16B16A16_FLOAT,
                    shaderAndTarget,
                    graph.fixedTargets[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(222 + index);
                return false;
            }
        }
        constexpr std::array fullSizeFormats{
            DXGI_FORMAT_R8G8B8A8_UNORM,
            DXGI_FORMAT_R16G16B16A16_UNORM,
            DXGI_FORMAT_R16G16B16A16_FLOAT,
            DXGI_FORMAT_R16_FLOAT,
            DXGI_FORMAT_R32_FLOAT,
            DXGI_FORMAT_R11G11B10_FLOAT,
        };
        for (std::size_t index = 0;
             index < graph.fullSizeTargets.size();
             ++index) {
            if (!createTexture(
                    eyeWidth,
                    eyeHeight,
                    fullSizeFormats[index],
                    shaderAndTarget,
                    graph.fullSizeTargets[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(289 + index);
                return false;
            }
        }
        const std::array bloomTextures{
            &graph.bloomOutput,
            &graph.bloomTemp,
        };
        for (std::size_t index = 0;
             index < bloomTextures.size();
             ++index) {
            if (!createTexture(
                    kEffectsDownsampleSize,
                    kEffectsDownsampleSize,
                    DXGI_FORMAT_R16G16B16A16_FLOAT,
                    shaderAndTarget,
                    *bloomTextures[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(296 + index);
                return false;
            }
        }
        if (originalBloomLayout) {
            for (std::size_t index = 0;
                 index < graph.originalBloomInputs.size();
                 ++index) {
                if (!createTexture(
                        originalBloomLayout->eyeWidth,
                        originalBloomLayout->eyeHeight,
                        DXGI_FORMAT_R11G11B10_FLOAT,
                        D3D11_BIND_SHADER_RESOURCE,
                        graph.originalBloomInputs[index],
                        result)) {
                    failedStage = static_cast<std::uint32_t>(308 + index);
                    return false;
                }
            }
        }
        const std::array lensTextures{
            &graph.lensOutput,
            &graph.lensTemp,
        };
        for (std::size_t index = 0;
             index < lensTextures.size();
             ++index) {
            if (!createTexture(
                    eyeWidth,
                    eyeHeight,
                    DXGI_FORMAT_R16G16B16A16_FLOAT,
                    shaderAndTarget,
                    *lensTextures[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(298 + index);
                return false;
            }
        }
        if (!createTexture(
                16,
                16,
                DXGI_FORMAT_R32_FLOAT,
                shaderAndTarget,
                graph.adaptationCurrent,
                result)) {
            failedStage = 300;
            return false;
        }
        for (std::size_t index = 0;
             index < graph.adaptationEyeCurrent.size();
             ++index) {
            if (!createTexture(
                    16,
                    16,
                    DXGI_FORMAT_R32_FLOAT,
                    shaderAndTarget,
                    graph.adaptationEyeCurrent[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(306 + index);
                return false;
            }
        }
        for (std::size_t index = 0;
             index < graph.adaptationHistory.size();
             ++index) {
            if (!createTexture(
                    1,
                    1,
                    DXGI_FORMAT_R32_FLOAT,
                    shaderAndTarget,
                    graph.adaptationHistory[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(301 + index);
                return false;
            }
        }
        const auto sdrEyeCount = directAtlasCommit ?
            kEffectsEyeCount : 1U;
        for (std::size_t eyeIndex = 0;
             eyeIndex < sdrEyeCount;
             ++eyeIndex) {
            for (std::size_t targetIndex = 0;
                 targetIndex < graph.sdr[eyeIndex].size();
                 ++targetIndex) {
                if (!createTexture(
                        eyeWidth,
                        eyeHeight,
                        DXGI_FORMAT_R10G10B10A2_UNORM,
                        shaderAndTarget,
                        graph.sdr[eyeIndex][targetIndex],
                        result)) {
                    failedStage = static_cast<std::uint32_t>(
                        303 + eyeIndex * 2 + targetIndex);
                    return false;
                }
            }
        }
        if (!directAtlasCommit) {
            for (std::size_t index = 0;
                 index < graph.finalOutputs.size();
                 ++index) {
                if (!createTexture(
                        eyeWidth,
                        eyeHeight,
                        DXGI_FORMAT_R11G11B10_FLOAT,
                        D3D11_BIND_RENDER_TARGET,
                        graph.finalOutputs[index],
                        result)) {
                    failedStage = static_cast<std::uint32_t>(229 + index);
                    return false;
                }
            }
        }
        if (ssaoActive) {
            const auto scaledDimension = [](
                                             const std::uint32_t dimension,
                                             const float scale) noexcept {
                const auto scaled = static_cast<std::uint32_t>(
                    static_cast<float>(dimension) * scale);
                return std::max(4U, scaled & ~3U);
            };
            graph.ssao.aoWidth = scaledDimension(
                eyeWidth,
                ssaoPreset_.resolutionScale);
            graph.ssao.aoHeight = scaledDimension(
                eyeHeight,
                ssaoPreset_.resolutionScale);
            graph.ssao.sourceWidth = scaledDimension(
                eyeWidth,
                ssaoPreset_.sourceTexturesScale);
            graph.ssao.sourceHeight = scaledDimension(
                eyeHeight,
                ssaoPreset_.sourceTexturesScale);
            if ((ssaoPreset_.useIndirectLighting &&
                 !createTexture(
                     graph.ssao.sourceWidth,
                     graph.ssao.sourceHeight,
                     DXGI_FORMAT_R11G11B10_FLOAT,
                     shaderAndTarget,
                     graph.ssao.sourceColor,
                     result)) ||
                !createTexture(
                    graph.ssao.sourceWidth,
                    graph.ssao.sourceHeight,
                    DXGI_FORMAT_R16G16B16A16_FLOAT,
                    shaderAndTarget,
                    graph.ssao.normalDepth,
                    result)) {
                failedStage = 317;
                return false;
            }
            for (auto& occlusion : graph.ssao.occlusion) {
                if (!createTexture(
                        graph.ssao.aoWidth,
                        graph.ssao.aoHeight,
                        DXGI_FORMAT_R16G16B16A16_FLOAT,
                        shaderAndTarget,
                        occlusion,
                        result)) {
                    failedStage = 318;
                    return false;
                }
            }
            for (auto& filter : graph.ssao.fullFilter) {
                if (!createTexture(
                        eyeWidth,
                        eyeHeight,
                        DXGI_FORMAT_R16G16B16A16_FLOAT,
                        shaderAndTarget,
                        filter,
                        result)) {
                    failedStage = 319;
                    return false;
                }
            }
            graph.ssao.allocated = true;
        }
        if (contactShadowActive) {
            const auto scaledDimension = [](
                                             const std::uint32_t dimension,
                                             const float scale) noexcept {
                const auto scaled = static_cast<std::uint32_t>(
                    static_cast<float>(dimension) * scale);
                return std::max(4U, scaled & ~3U);
            };
            graph.contactShadows.width = scaledDimension(
                eyeWidth,
                detailedShadowPreset_.resolutionScale());
            graph.contactShadows.height = scaledDimension(
                eyeHeight,
                detailedShadowPreset_.resolutionScale());
            for (auto& visibility : graph.contactShadows.visibility) {
                if (!createTexture(
                        graph.contactShadows.width,
                        graph.contactShadows.height,
                        DXGI_FORMAT_R16_FLOAT,
                        shaderAndTarget,
                        visibility,
                        result)) {
                    failedStage = 380;
                    return false;
                }
            }
            graph.contactShadows.allocated = true;
        }
        if (skylightingActive) {
            const auto scaledDimension = [](
                                             const std::uint32_t dimension) noexcept {
                const auto scaled = static_cast<std::uint32_t>(
                    static_cast<float>(dimension) * 0.75F);
                return std::max(4U, scaled & ~3U);
            };
            graph.skylighting.width = scaledDimension(eyeWidth);
            graph.skylighting.height = scaledDimension(eyeHeight);
            for (auto& visibility : graph.skylighting.visibility) {
                if (!createTexture(
                        graph.skylighting.width,
                        graph.skylighting.height,
                        DXGI_FORMAT_R16_FLOAT,
                        shaderAndTarget,
                        visibility,
                        result)) {
                    failedStage = 389;
                    return false;
                }
            }
            graph.skylighting.allocated = true;
        }
        if ((ssaoActive || contactShadowActive || skylightingActive) &&
            !createTexture(
                eyeWidth,
                eyeHeight,
                DXGI_FORMAT_R16G16B16A16_FLOAT,
                shaderAndTarget,
                graph.lightingComposite,
                result)) {
            failedStage = 390;
            return false;
        }
        if (reflectionsActive) {
            graph.reflections.traceWidth = std::max(4U, eyeWidth / 2U);
            graph.reflections.traceHeight = std::max(4U, eyeHeight / 2U);
            if (!createTexture(
                    graph.reflections.traceWidth,
                    graph.reflections.traceHeight,
                    DXGI_FORMAT_R16G16B16A16_FLOAT,
                    shaderAndTarget,
                    graph.reflections.trace,
                    result) ||
                !createTexture(
                    eyeWidth,
                    eyeHeight,
                    DXGI_FORMAT_R11G11B10_FLOAT,
                    shaderAndTarget,
                    graph.reflections.composite,
                    result)) {
                failedStage = 401;
                return false;
            }
            graph.reflections.allocated = true;
        }
        const auto probeSize = static_cast<std::uint32_t>(
            kOutputTransferProbeGridSize);
        if (!createTexture(
                probeSize,
                probeSize,
                DXGI_FORMAT_R11G11B10_FLOAT,
                0,
                graph.stockOutputProbe,
                result)) {
            failedStage = 270;
            return false;
        }
        const std::array nativeBloomInputs{
            &graph.nativeDestinationBloom,
            &graph.nativeScratch4ABloom,
        };
        for (std::size_t index = 0;
             index < nativeBloomInputs.size();
             ++index) {
            if (!createTexture(
                    probeSize,
                    probeSize,
                    DXGI_FORMAT_R11G11B10_FLOAT,
                    D3D11_BIND_SHADER_RESOURCE,
                    *nativeBloomInputs[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(271 + index);
                return false;
            }
        }
        const std::array originalControls{
            &graph.originalGeneratedControl,
            &graph.originalDestinationControl,
            &graph.originalScratch4AControl,
        };
        for (std::size_t index = 0;
             index < originalControls.size();
             ++index) {
            if (!createTexture(
                    probeSize,
                    probeSize,
                    DXGI_FORMAT_R11G11B10_FLOAT,
                    D3D11_BIND_RENDER_TARGET,
                    *originalControls[index],
                    result)) {
                failedStage = static_cast<std::uint32_t>(
                    273 + index);
                return false;
            }
        }
        graph.eyeWidth = eyeWidth;
        graph.eyeHeight = eyeHeight;
        graph.originalBloomEyeWidth = originalBloomLayout ?
            originalBloomLayout->eyeWidth : 0;
        graph.originalBloomEyeHeight = originalBloomLayout ?
            originalBloomLayout->eyeHeight : 0;
        graph.directAtlasCommit = directAtlasCommit;
        constexpr std::array<float, 4> neutralAdaptation{
            1.0F,
            1.0F,
            1.0F,
            1.0F,
        };
        for (const auto& adaptation : graph.adaptationHistory) {
            context_->ClearRenderTargetView(
                adaptation.rtv.Get(), neutralAdaptation.data());
        }
        adaptationWriteIndex_ = 0;
        return true;
    }

    bool EffectsExecutor::bindResourceGraph(
        ResourceGraph& graph,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        const auto bind = [&](ID3DX11EffectShaderResourceVariable* variable,
                              ID3D11ShaderResourceView* resource) noexcept {
            if (!variable) {
                return true;
            }
            result = variable->SetResource(resource);
            return SUCCEEDED(result);
        };
        for (std::size_t effectIndex = 0;
             effectIndex < bindings_.effects.size();
             ++effectIndex) {
            auto& effect = bindings_.effects[effectIndex];
            if (!effect.graph.effect) {
                continue;
            }
            if (!bind(effect.textureOriginal, graph.hdrInput.srv.Get()) ||
                !bind(effect.textureDepth, graph.depthInputs[0].srv.Get()) ||
                !bind(effect.textureDownsampled,
                    graph.downsample.baseSrv.Get()) ||
                !bind(effect.textureBloom, graph.bloomOutput.srv.Get()) ||
                !bind(effect.textureLens, graph.lensOutput.srv.Get()) ||
                (customAdaptation_ &&
                 !bind(effect.textureAdaptation,
                     graph.adaptationHistory[0].srv.Get()))) {
                failedStage = static_cast<std::uint32_t>(231 + effectIndex);
                return false;
            }
            for (std::size_t index = 0;
                 index < effect.fixedTargets.size();
                 ++index) {
                if (!bind(effect.fixedTargets[index],
                        graph.fixedTargets[index].srv.Get())) {
                    failedStage = static_cast<std::uint32_t>(240 + index);
                    return false;
                }
            }
            for (std::size_t index = 0;
                 index < effect.fullSizeTargets.size();
                 ++index) {
                if (!bind(effect.fullSizeTargets[index],
                        graph.fullSizeTargets[index].srv.Get())) {
                    failedStage = static_cast<std::uint32_t>(247 + index);
                    return false;
                }
            }
        }
        return true;
    }

    bool EffectsExecutor::needsNativeControlCapture() const noexcept
    {
        return initialized_ && graph_.hdrInput.texture &&
            bindings_.probeOriginalPass &&
            bindings_.probeScreenSize && bindings_.probeBloom &&
            outputTransferProbe_.state ==
                OutputTransferProbeState::kReady;
    }

    bool EffectsExecutor::copyLeftEyeProbeGrid(
        ID3D11Texture2D* source,
        const std::uint32_t sourceEyeWidth,
        const std::uint32_t sourceHeight,
        ID3D11Texture2D* destination) noexcept
    {
        if (!source || !destination || sourceEyeWidth == 0 ||
            sourceHeight == 0) {
            return false;
        }

        for (std::size_t row = 0;
             row < kOutputTransferProbeGridSize;
             ++row) {
            const auto sourceY = static_cast<UINT>(
                ((2U * row + 1U) * sourceHeight) /
                (2U * kOutputTransferProbeGridSize));
            for (std::size_t column = 0;
                 column < kOutputTransferProbeGridSize;
                 ++column) {
                const auto sourceX = static_cast<UINT>(
                    ((2U * column + 1U) * sourceEyeWidth) /
                    (2U * kOutputTransferProbeGridSize));
                const D3D11_BOX sourceBox{
                    sourceX,
                    sourceY,
                    0,
                    sourceX + 1U,
                    sourceY + 1U,
                    1,
                };
                context_->CopySubresourceRegion(
                    destination,
                    0,
                    static_cast<UINT>(column),
                    static_cast<UINT>(row),
                    0,
                    source,
                    0,
                    &sourceBox);
            }
        }
        return true;
    }

    void EffectsExecutor::captureNativeDestinationBeforeStock(
        ID3D11Texture2D* destinationAtlas) noexcept
    {
        if (!needsNativeControlCapture() ||
            outputTransferProbe_.nativeDestinationReady) {
            return;
        }
        if (!destinationAtlas) {
            outputTransferProbe_.failure = E_POINTER;
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
            return;
        }

        D3D11_TEXTURE2D_DESC description{};
        destinationAtlas->GetDesc(&description);
        Microsoft::WRL::ComPtr<ID3D11Device> resourceDevice;
        destinationAtlas->GetDevice(resourceDevice.GetAddressOf());
        if (!resourceDevice || resourceDevice.Get() != device_.Get() ||
            description.Width % 2U != 0 ||
            description.Width / 2U != graph_.eyeWidth ||
            description.Height != graph_.eyeHeight ||
            description.MipLevels != 1 || description.ArraySize != 1 ||
            description.Format != DXGI_FORMAT_R11G11B10_FLOAT ||
            description.SampleDesc.Count != 1 ||
            !copyLeftEyeProbeGrid(
                destinationAtlas,
                graph_.eyeWidth,
                graph_.eyeHeight,
                graph_.nativeDestinationBloom.texture.Get())) {
            outputTransferProbe_.failure = E_INVALIDARG;
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
            return;
        }
        outputTransferProbe_.nativeDestinationReady = true;
    }

    void EffectsExecutor::captureNativeScratchAfterStock(
        ID3D11Texture2D* scratchAtlas) noexcept
    {
        if (!needsNativeControlCapture() ||
            !outputTransferProbe_.nativeDestinationReady ||
            outputTransferProbe_.nativeScratch4AReady) {
            return;
        }
        if (!scratchAtlas) {
            outputTransferProbe_.failure = E_POINTER;
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
            return;
        }

        D3D11_TEXTURE2D_DESC description{};
        scratchAtlas->GetDesc(&description);
        const auto layout = inspectStereoLayout(description);
        Microsoft::WRL::ComPtr<ID3D11Device> resourceDevice;
        scratchAtlas->GetDevice(resourceDevice.GetAddressOf());
        if (!layout.accepted() || !resourceDevice ||
            resourceDevice.Get() != device_.Get() ||
            !copyLeftEyeProbeGrid(
                scratchAtlas,
                layout.eyeWidth,
                layout.eyeHeight,
                graph_.nativeScratch4ABloom.texture.Get())) {
            outputTransferProbe_.failure = E_INVALIDARG;
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
            return;
        }
        outputTransferProbe_.nativeScratch4AReady = true;
    }

    void EffectsExecutor::initializeOutputTransferProbe() noexcept
    {
        if (outputTransferProbe_.state !=
            OutputTransferProbeState::kUninitialized) {
            return;
        }

        D3D11_TEXTURE2D_DESC description{};
        description.Width = static_cast<UINT>(
            kOutputTransferProbeGridSize);
        description.Height = static_cast<UINT>(
            kOutputTransferProbeGridSize);
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        description.SampleDesc = { 1, 0 };
        description.Usage = D3D11_USAGE_STAGING;
        description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (auto& texture : outputTransferProbe_.stagingTextures) {
            const auto result = device_->CreateTexture2D(
                &description,
                nullptr,
                texture.GetAddressOf());
            if (FAILED(result)) {
                outputTransferProbe_.failure = result;
                outputTransferProbe_.state =
                    OutputTransferProbeState::kFailed;
                return;
            }
        }
        description.Width = 1;
        description.Height = 1;
        auto result = device_->CreateTexture2D(
            &description,
            nullptr,
            outputTransferProbe_.adaptationStaging.GetAddressOf());
        if (FAILED(result)) {
            outputTransferProbe_.failure = result;
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
            return;
        }

        constexpr D3D11_QUERY_DESC queryDescription{
            D3D11_QUERY_EVENT,
            0,
        };
        result = device_->CreateQuery(
            &queryDescription,
            outputTransferProbe_.completion.GetAddressOf());
        if (FAILED(result)) {
            outputTransferProbe_.failure = result;
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
            return;
        }
        outputTransferProbe_.state = OutputTransferProbeState::kReady;
    }

    void EffectsExecutor::pollOutputTransferProbe(
        OutputTransferProbeCapture& capture) noexcept
    {
        if (outputTransferProbe_.published) {
            return;
        }
        if (outputTransferProbe_.state ==
            OutputTransferProbeState::kFailed) {
            capture.available = true;
            capture.result = outputTransferProbe_.failure;
            outputTransferProbe_.published = true;
            return;
        }
        if (outputTransferProbe_.state !=
                OutputTransferProbeState::kPending ||
            !outputTransferProbe_.completion) {
            return;
        }

        BOOL completed = FALSE;
        const auto result = context_->GetData(
            outputTransferProbe_.completion.Get(),
            &completed,
            sizeof(completed),
            D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (result == S_FALSE || (SUCCEEDED(result) && !completed)) {
            ++outputTransferProbe_.polls;
            if (outputTransferProbe_.polls >=
                kOutputTransferProbeMaxPolls) {
                outputTransferProbe_.failure =
                    HRESULT_FROM_WIN32(WAIT_TIMEOUT);
                outputTransferProbe_.state =
                    OutputTransferProbeState::kFailed;
                capture.available = true;
                capture.result = outputTransferProbe_.failure;
                outputTransferProbe_.published = true;
            }
            return;
        }
        if (FAILED(result)) {
            outputTransferProbe_.failure = result;
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
            capture.available = true;
            capture.result = result;
            outputTransferProbe_.published = true;
            return;
        }
        if (!readOutputTransferProbe(capture)) {
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
            capture.available = true;
            capture.result = outputTransferProbe_.failure;
            outputTransferProbe_.published = true;
            return;
        }
        const auto sourceIsBlack = std::ranges::all_of(
            capture.source,
            [](const auto value) noexcept { return value == 0; });
        const auto stockIsBlack = std::ranges::all_of(
            capture.stock,
            [](const auto value) noexcept { return value == 0; });
        if (sourceIsBlack && stockIsBlack) {
            ++outputTransferProbe_.rejectedBlackCaptures;
            if (outputTransferProbe_.rejectedBlackCaptures >=
                kOutputTransferProbeMaxBlackRejections) {
                outputTransferProbe_.failure =
                    HRESULT_FROM_WIN32(ERROR_NO_DATA);
                outputTransferProbe_.state =
                    OutputTransferProbeState::kFailed;
                capture = {};
                capture.available = true;
                capture.result = outputTransferProbe_.failure;
                capture.rejectedBlackCaptures =
                    outputTransferProbe_.rejectedBlackCaptures;
                outputTransferProbe_.published = true;
                return;
            }

            capture = {};
            outputTransferProbe_.polls = 0;
            outputTransferProbe_.nativeDestinationReady = false;
            outputTransferProbe_.nativeScratch4AReady = false;
            outputTransferProbe_.state = OutputTransferProbeState::kReady;
            return;
        }
        capture.rejectedBlackCaptures =
            outputTransferProbe_.rejectedBlackCaptures;
        outputTransferProbe_.state = OutputTransferProbeState::kComplete;
        outputTransferProbe_.published = true;
    }

    bool EffectsExecutor::readOutputTransferProbe(
        OutputTransferProbeCapture& capture) noexcept
    {
        std::array<std::array<std::uint32_t,
                       kOutputTransferProbeSampleCount>*,
            6>
            outputs{
                &capture.source,
                &capture.stock,
                &capture.custom,
                &capture.originalGenerated,
                &capture.originalPreStockDestination,
                &capture.originalScratch4A,
            };
        for (std::size_t textureIndex = 0;
             textureIndex < outputTransferProbe_.stagingTextures.size();
             ++textureIndex) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            const auto result = context_->Map(
                outputTransferProbe_.stagingTextures[textureIndex].Get(),
                0,
                D3D11_MAP_READ,
                0,
                &mapped);
            if (FAILED(result)) {
                outputTransferProbe_.failure = result;
                return false;
            }
            auto& output = *outputs[textureIndex];
            for (std::size_t row = 0;
                 row < kOutputTransferProbeGridSize;
                 ++row) {
                const auto* sourceRow =
                    static_cast<const std::uint8_t*>(mapped.pData) +
                    row * mapped.RowPitch;
                std::memcpy(
                    output.data() + row * kOutputTransferProbeGridSize,
                    sourceRow,
                    kOutputTransferProbeGridSize * sizeof(std::uint32_t));
            }
            context_->Unmap(
                outputTransferProbe_.stagingTextures[textureIndex].Get(),
                0);
        }
        D3D11_MAPPED_SUBRESOURCE mappedAdaptation{};
        const auto adaptationResult = context_->Map(
            outputTransferProbe_.adaptationStaging.Get(),
            0,
            D3D11_MAP_READ,
            0,
            &mappedAdaptation);
        if (FAILED(adaptationResult)) {
            outputTransferProbe_.failure = adaptationResult;
            return false;
        }
        std::memcpy(
            &capture.adaptation,
            mappedAdaptation.pData,
            sizeof(capture.adaptation));
        context_->Unmap(outputTransferProbe_.adaptationStaging.Get(), 0);
        capture.result = S_OK;
        capture.available = true;
        return true;
    }

    void EffectsExecutor::scheduleOutputTransferProbe(
        ID3D11Texture2D* sourceAtlas,
        ID3D11Texture2D* stockOutput,
        const std::uint32_t stockWidth,
        const std::uint32_t stockHeight,
        ID3D11Texture2D* customOutput,
        const std::uint32_t customWidth,
        const std::uint32_t customHeight,
        ID3D11Texture2D* adaptationTexture) noexcept
    {
        if (outputTransferProbe_.state !=
                OutputTransferProbeState::kReady ||
            !sourceAtlas || !stockOutput || !customOutput ||
            stockWidth == 0 || stockHeight == 0 ||
            customWidth == 0 || customHeight == 0 ||
            !adaptationTexture ||
            !outputTransferProbe_.nativeDestinationReady ||
            !outputTransferProbe_.nativeScratch4AReady ||
            !graph_.originalGeneratedControl.texture ||
            !graph_.originalDestinationControl.texture ||
            !graph_.originalScratch4AControl.texture) {
            return;
        }

        struct ProbeSource final
        {
            ID3D11Texture2D* texture{};
            std::uint32_t width{};
            std::uint32_t height{};
        };
        const auto probeSize = static_cast<std::uint32_t>(
            kOutputTransferProbeGridSize);
        const std::array sources{
            ProbeSource{ sourceAtlas, graph_.eyeWidth, graph_.eyeHeight },
            ProbeSource{ stockOutput, stockWidth, stockHeight },
            ProbeSource{ customOutput, customWidth, customHeight },
            ProbeSource{
                graph_.originalGeneratedControl.texture.Get(),
                probeSize,
                probeSize,
            },
            ProbeSource{
                graph_.originalDestinationControl.texture.Get(),
                probeSize,
                probeSize,
            },
            ProbeSource{
                graph_.originalScratch4AControl.texture.Get(),
                probeSize,
                probeSize,
            },
        };
        for (std::size_t sourceIndex = 0;
             sourceIndex < sources.size();
             ++sourceIndex) {
            const auto& source = sources[sourceIndex];
            for (std::size_t row = 0;
                 row < kOutputTransferProbeGridSize;
                 ++row) {
                const auto sourceY = static_cast<UINT>(
                    ((2U * row + 1U) * source.height) /
                    (2U * kOutputTransferProbeGridSize));
                for (std::size_t column = 0;
                     column < kOutputTransferProbeGridSize;
                     ++column) {
                    const auto sourceX = static_cast<UINT>(
                        ((2U * column + 1U) * source.width) /
                        (2U * kOutputTransferProbeGridSize));
                    const D3D11_BOX sourceBox{
                        sourceX,
                        sourceY,
                        0,
                        sourceX + 1U,
                        sourceY + 1U,
                        1,
                    };
                    context_->CopySubresourceRegion(
                        outputTransferProbe_
                            .stagingTextures[sourceIndex]
                            .Get(),
                        0,
                        static_cast<UINT>(column),
                        static_cast<UINT>(row),
                        0,
                        source.texture,
                        0,
                        &sourceBox);
                }
            }
        }
        context_->CopySubresourceRegion(
            outputTransferProbe_.adaptationStaging.Get(),
            0,
            0,
            0,
            0,
            adaptationTexture,
            0,
            nullptr);
        context_->End(outputTransferProbe_.completion.Get());
        outputTransferProbe_.polls = 0;
        outputTransferProbe_.state = OutputTransferProbeState::kPending;
    }

    void EffectsExecutor::initializeSsaoSignalProbe() noexcept
    {
        if (ssaoSignalProbe_.state !=
            SsaoSignalProbeState::kUninitialized) {
            return;
        }

        D3D11_TEXTURE2D_DESC description{};
        description.Width = static_cast<UINT>(kSsaoSignalProbeGridSize);
        description.Height = static_cast<UINT>(kSsaoSignalProbeGridSize);
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        description.SampleDesc = { 1, 0 };
        description.Usage = D3D11_USAGE_STAGING;
        description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (auto& texture : ssaoSignalProbe_.stagingTextures) {
            const auto result = device_->CreateTexture2D(
                &description,
                nullptr,
                texture.GetAddressOf());
            if (FAILED(result)) {
                ssaoSignalProbe_.failure = result;
                ssaoSignalProbe_.state = SsaoSignalProbeState::kFailed;
                return;
            }
        }

        constexpr D3D11_QUERY_DESC queryDescription{
            D3D11_QUERY_EVENT,
            0,
        };
        const auto result = device_->CreateQuery(
            &queryDescription,
            ssaoSignalProbe_.completion.GetAddressOf());
        if (FAILED(result)) {
            ssaoSignalProbe_.failure = result;
            ssaoSignalProbe_.state = SsaoSignalProbeState::kFailed;
            return;
        }
        ssaoSignalProbe_.state = SsaoSignalProbeState::kReady;
    }

    bool EffectsExecutor::copySsaoSignalProbeGrid(
        ID3D11Texture2D* source,
        const std::uint32_t sourceWidth,
        const std::uint32_t sourceHeight,
        ID3D11Texture2D* destination) noexcept
    {
        if (!source || !destination || sourceWidth == 0 ||
            sourceHeight == 0) {
            return false;
        }

        for (std::size_t row = 0; row < kSsaoSignalProbeGridSize; ++row) {
            const auto sourceY = static_cast<UINT>(
                ((2U * row + 1U) * sourceHeight) /
                (2U * kSsaoSignalProbeGridSize));
            for (std::size_t column = 0;
                 column < kSsaoSignalProbeGridSize;
                 ++column) {
                const auto sourceX = static_cast<UINT>(
                    ((2U * column + 1U) * sourceWidth) /
                    (2U * kSsaoSignalProbeGridSize));
                const D3D11_BOX sourceBox{
                    sourceX,
                    sourceY,
                    0,
                    sourceX + 1U,
                    sourceY + 1U,
                    1,
                };
                context_->CopySubresourceRegion(
                    destination,
                    0,
                    static_cast<UINT>(column),
                    static_cast<UINT>(row),
                    0,
                    source,
                    0,
                    &sourceBox);
            }
        }
        return true;
    }

    void EffectsExecutor::scheduleSsaoSignalProbe(
        const std::size_t eyeIndex,
        const std::size_t filterOutputIndex) noexcept
    {
        if (eyeIndex != 0 ||
            filterOutputIndex >= graph_.ssao.fullFilter.size() ||
            ssaoSignalProbe_.state != SsaoSignalProbeState::kReady ||
            !ssaoSignalProbe_.completion) {
            return;
        }

        const std::array sources{
            graph_.ssao.normalDepth.texture.Get(),
            graph_.ssao.occlusion[0].texture.Get(),
            graph_.ssao.fullFilter[filterOutputIndex].texture.Get(),
        };
        const std::array widths{
            graph_.ssao.sourceWidth,
            graph_.ssao.aoWidth,
            graph_.eyeWidth,
        };
        const std::array heights{
            graph_.ssao.sourceHeight,
            graph_.ssao.aoHeight,
            graph_.eyeHeight,
        };
        for (std::size_t index = 0; index < sources.size(); ++index) {
            if (!copySsaoSignalProbeGrid(
                    sources[index],
                    widths[index],
                    heights[index],
                    ssaoSignalProbe_.stagingTextures[index].Get())) {
                ssaoSignalProbe_.failure = E_POINTER;
                ssaoSignalProbe_.state = SsaoSignalProbeState::kFailed;
                return;
            }
        }
        context_->End(ssaoSignalProbe_.completion.Get());
        ssaoSignalProbe_.polls = 0;
        ssaoSignalProbe_.state = SsaoSignalProbeState::kPending;
    }

    bool EffectsExecutor::readSsaoSignalProbe(
        SsaoSignalProbeCapture& capture) noexcept
    {
        using SignalPixel = std::array<float, 4>;
        std::array<std::array<SignalPixel, kSsaoSignalProbeSampleCount>, 3>
            samples{};
        for (std::size_t textureIndex = 0;
             textureIndex < ssaoSignalProbe_.stagingTextures.size();
             ++textureIndex) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            const auto result = context_->Map(
                ssaoSignalProbe_.stagingTextures[textureIndex].Get(),
                0,
                D3D11_MAP_READ,
                0,
                &mapped);
            if (FAILED(result) || !mapped.pData) {
                ssaoSignalProbe_.failure = FAILED(result) ? result : E_FAIL;
                return false;
            }
            for (std::size_t row = 0;
                 row < kSsaoSignalProbeGridSize;
                 ++row) {
                const auto* sourceRow =
                    static_cast<const std::uint8_t*>(mapped.pData) +
                    row * mapped.RowPitch;
                for (std::size_t column = 0;
                     column < kSsaoSignalProbeGridSize;
                     ++column) {
                    const auto* packed = reinterpret_cast<
                        const std::uint16_t*>(
                        sourceRow + column * 4U * sizeof(std::uint16_t));
                    auto& pixel = samples[textureIndex][
                        row * kSsaoSignalProbeGridSize + column];
                    for (std::size_t channel = 0;
                         channel < pixel.size();
                         ++channel) {
                        pixel[channel] =
                            DirectX::PackedVector::XMConvertHalfToFloat(
                                packed[channel]);
                    }
                }
            }
            context_->Unmap(
                ssaoSignalProbe_.stagingTextures[textureIndex].Get(),
                0);
        }

        struct Accumulator final
        {
            float minimum{ std::numeric_limits<float>::infinity() };
            float maximum{ -std::numeric_limits<float>::infinity() };
            double total{};
            std::uint32_t count{};

            void add(const float value) noexcept
            {
                if (!std::isfinite(value)) {
                    return;
                }
                minimum = std::min(minimum, value);
                maximum = std::max(maximum, value);
                total += value;
                ++count;
            }

            [[nodiscard]] SsaoSignalStatistics statistics() const noexcept
            {
                if (count == 0) {
                    return {};
                }
                return {
                    minimum,
                    static_cast<float>(total / count),
                    maximum,
                };
            }
        };

        Accumulator surfaceDistance;
        Accumulator rawVisibility;
        Accumulator filteredVisibility;
        Accumulator rawIndirect;
        Accumulator filteredIndirect;
        for (std::size_t index = 0;
             index < kSsaoSignalProbeSampleCount;
             ++index) {
            const auto& surface = samples[0][index];
            if (!std::isfinite(surface[3]) || surface[3] <= 0.0F) {
                continue;
            }
            const auto& raw = samples[1][index];
            const auto& filtered = samples[2][index];
            surfaceDistance.add(surface[3]);
            rawVisibility.add(raw[3]);
            filteredVisibility.add(filtered[3]);
            rawIndirect.add(
                raw[0] * 0.2126F + raw[1] * 0.7152F +
                raw[2] * 0.0722F);
            filteredIndirect.add(
                filtered[0] * 0.2126F + filtered[1] * 0.7152F +
                filtered[2] * 0.0722F);
        }
        capture.surfaceDistance = surfaceDistance.statistics();
        capture.rawVisibility = rawVisibility.statistics();
        capture.filteredVisibility = filteredVisibility.statistics();
        capture.rawIndirectLuminance = rawIndirect.statistics();
        capture.filteredIndirectLuminance =
            filteredIndirect.statistics();
        capture.surfaceSamples = surfaceDistance.count;
        capture.totalSamples = static_cast<std::uint32_t>(
            kSsaoSignalProbeSampleCount);
        capture.result = S_OK;
        capture.available = true;
        return true;
    }

    void EffectsExecutor::pollSsaoSignalProbe(
        SsaoSignalProbeCapture& capture) noexcept
    {
        if (ssaoSignalProbe_.published) {
            return;
        }
        if (ssaoSignalProbe_.state == SsaoSignalProbeState::kFailed) {
            capture.available = true;
            capture.result = ssaoSignalProbe_.failure;
            ssaoSignalProbe_.published = true;
            return;
        }
        if (ssaoSignalProbe_.state != SsaoSignalProbeState::kPending ||
            !ssaoSignalProbe_.completion) {
            return;
        }

        BOOL completed = FALSE;
        const auto result = context_->GetData(
            ssaoSignalProbe_.completion.Get(),
            &completed,
            sizeof(completed),
            D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (result == S_FALSE || (SUCCEEDED(result) && !completed)) {
            ++ssaoSignalProbe_.polls;
            if (ssaoSignalProbe_.polls >= kSsaoSignalProbeMaxPolls) {
                ssaoSignalProbe_.failure = HRESULT_FROM_WIN32(WAIT_TIMEOUT);
                ssaoSignalProbe_.state = SsaoSignalProbeState::kFailed;
                capture.available = true;
                capture.result = ssaoSignalProbe_.failure;
                ssaoSignalProbe_.published = true;
            }
            return;
        }
        if (FAILED(result)) {
            ssaoSignalProbe_.failure = result;
            ssaoSignalProbe_.state = SsaoSignalProbeState::kFailed;
            capture.available = true;
            capture.result = result;
            ssaoSignalProbe_.published = true;
            return;
        }
        if (!readSsaoSignalProbe(capture)) {
            ssaoSignalProbe_.state = SsaoSignalProbeState::kFailed;
            capture.available = true;
            capture.result = ssaoSignalProbe_.failure;
            ssaoSignalProbe_.published = true;
            return;
        }
        ssaoSignalProbe_.state = SsaoSignalProbeState::kComplete;
        ssaoSignalProbe_.published = true;
    }

    void EffectsExecutor::renderOutputTransferControls() noexcept
    {
        if (outputTransferProbe_.state !=
                OutputTransferProbeState::kReady ||
            !outputTransferProbe_.nativeDestinationReady ||
            !outputTransferProbe_.nativeScratch4AReady) {
            return;
        }

        struct Control final
        {
            ID3D11ShaderResourceView* bloom{};
            ID3D11RenderTargetView* output{};
            std::uint32_t stage{};
        };
        const std::array controls{
            Control{
                graph_.bloomOutput.srv.Get(),
                graph_.originalGeneratedControl.rtv.Get(),
                276,
            },
            Control{
                graph_.nativeDestinationBloom.srv.Get(),
                graph_.originalDestinationControl.rtv.Get(),
                277,
            },
            Control{
                graph_.nativeScratch4ABloom.srv.Get(),
                graph_.originalScratch4AControl.rtv.Get(),
                278,
            },
        };
        std::uint32_t controlDraws{};
        HRESULT result{ S_OK };
        std::uint32_t failedStage{};
        const std::array probePasses{ bindings_.probeOriginalPass };
        for (const auto& control : controls) {
            if (!control.bloom || !control.output) {
                result = E_POINTER;
                failedStage = control.stage;
                break;
            }
            result = bindings_.probeBloom->SetResource(control.bloom);
            if (FAILED(result) ||
                !drawTechnique(
                    probePasses,
                    bindings_.probeScreenSize,
                    control.output,
                    static_cast<std::uint32_t>(
                        kOutputTransferProbeGridSize),
                    static_cast<std::uint32_t>(
                        kOutputTransferProbeGridSize),
                    controlDraws,
                    result,
                    failedStage,
                    control.stage)) {
                break;
            }
        }
        const auto restoreResult = bindings_.probeBloom->SetResource(
            originalBloom_ ? graph_.originalBloomInputs[0].srv.Get() :
                             graph_.bloomOutput.srv.Get());
        if (FAILED(restoreResult) || FAILED(result) ||
            controlDraws != controls.size()) {
            if (SUCCEEDED(result)) {
                result = FAILED(restoreResult) ?
                    restoreResult : E_UNEXPECTED;
            }
            outputTransferProbe_.failure = FAILED(result) ?
                result : E_UNEXPECTED;
            outputTransferProbe_.state =
                OutputTransferProbeState::kFailed;
        }
    }

    void EffectsExecutor::clearProgramResources() noexcept
    {
        const auto clear = [](ID3DX11EffectShaderResourceVariable* variable) {
            if (variable) {
                (void)variable->SetResource(nullptr);
            }
        };
        for (auto& effect : bindings_.effects) {
            clear(effect.textureOriginal);
            clear(effect.textureColor);
            clear(effect.textureDownsampled);
            clear(effect.textureDepth);
            clear(effect.textureBloom);
            clear(effect.textureLens);
            clear(effect.textureAdaptation);
            clear(effect.textureCurrent);
            clear(effect.texturePrevious);
            for (auto* variable : effect.fixedTargets) {
                clear(variable);
            }
            for (auto* variable : effect.fullSizeTargets) {
                clear(variable);
            }
        }
    }

    EffectsExecutionResult EffectsExecutor::execute(
        ID3D11Texture2D* sourceAtlas,
        ID3D11Texture2D* destinationAtlas,
        const EffectsNativeResources& nativeResources,
        const EffectsExecutionOptions& options) noexcept
    {
        EffectsExecutionResult execution{};
        execution.ssaoConfigured = ssaoPreset_.enabled;
        execution.detailedShadowsConfigured = detailedShadowPreset_.enabled;
        execution.skylightingConfigured = skylightingPreset_.enabled;
        execution.reflectionsConfigured = reflectionPreset_.requested();
        const auto ssaoActive = options.enableSsao &&
            ssaoPreset_.activeFor(interior_);
        execution.ssaoEnabled = ssaoActive;
        const auto contactShadowRequested =
            options.enableDetailedShadows && detailedShadowPreset_.enabled;
        execution.detailedShadowsEnabled = contactShadowRequested;
        const auto skylightingRequested = options.enableSkylighting &&
            skylightingPreset_.enabled;
        execution.skylightingEnabled = skylightingRequested;
        const auto reflectionsEnabled = options.enableReflections &&
            reflectionPreset_.enabled;
        const auto puddleReflectionsEnabled =
            options.enablePuddleReflections &&
            reflectionPreset_.puddlesEnabled;
        const auto reflectionRequested =
            reflectionsEnabled || puddleReflectionsEnabled;
        execution.reflectionsEnabled = reflectionRequested;
        const auto depthRequired = requiresDepth_ || ssaoActive ||
            contactShadowRequested || skylightingRequested ||
            reflectionRequested;
        const auto* depthResource = options.depth;
        execution.result = E_POINTER;
        execution.failedStage = 241;
        if (!initialized_ || !sourceAtlas || !destinationAtlas ||
            !nativeResources.adaptation ||
            (originalBloom_ && !nativeResources.bloomAtlas) ||
            sourceAtlas == destinationAtlas) {
            return execution;
        }

        D3D11_TEXTURE2D_DESC sourceDescription{};
        D3D11_TEXTURE2D_DESC destinationDescription{};
        sourceAtlas->GetDesc(&sourceDescription);
        destinationAtlas->GetDesc(&destinationDescription);
        const auto plan = inspectEffectsExecutionPlan(
            sourceDescription,
            destinationDescription);
        execution.planVerdict = plan.verdict;
        if (!plan.accepted()) {
            execution.result = E_INVALIDARG;
            execution.failedStage = 242;
            return execution;
        }

        Microsoft::WRL::ComPtr<ID3D11Device> sourceDevice;
        Microsoft::WRL::ComPtr<ID3D11Device> destinationDevice;
        Microsoft::WRL::ComPtr<ID3D11Device> adaptationDevice;
        sourceAtlas->GetDevice(sourceDevice.GetAddressOf());
        destinationAtlas->GetDevice(destinationDevice.GetAddressOf());
        nativeResources.adaptation->GetDevice(
            adaptationDevice.GetAddressOf());
        if (!sourceDevice || !destinationDevice ||
            !adaptationDevice ||
            sourceDevice.Get() != device_.Get() ||
            destinationDevice.Get() != device_.Get() ||
            adaptationDevice.Get() != device_.Get()) {
            execution.result = E_INVALIDARG;
            execution.failedStage = 243;
            return execution;
        }
        const auto directAtlasCommit = validateDirectAtlasCommit(
            destinationAtlas,
            nativeResources.destinationView);
        execution.directAtlasCommit = directAtlasCommit;
        if (depthRequired) {
            if (!depthResource || !depthResource->accepted() ||
                depthResource->description.Width !=
                    sourceDescription.Width ||
                depthResource->description.Height !=
                    sourceDescription.Height ||
                depthResource->description.MipLevels == 0 ||
                depthResource->description.ArraySize != 1 ||
                depthResource->description.SampleDesc.Count != 1 ||
                depthResource->description.SampleDesc.Quality != 0) {
                execution.result = E_PENDING;
                execution.failedStage = 245;
                return execution;
            }
            Microsoft::WRL::ComPtr<ID3D11Device> depthDevice;
            depthResource->texture->GetDevice(
                depthDevice.GetAddressOf());
            if (!depthDevice || depthDevice.Get() != device_.Get()) {
                execution.result = E_INVALIDARG;
                execution.failedStage = 246;
                return execution;
            }
        }
        if ((ssaoActive || reflectionRequested) &&
            (!options.camera || !options.camera->accepted() ||
             depthResource->epoch == 0 ||
             depthResource->epoch != options.camera->epoch)) {
            execution.result = E_PENDING;
            execution.failedStage = 321;
            return execution;
        }
        const auto contactShadowActive = contactShadowRequested &&
            options.camera && options.camera->accepted() &&
            options.directionalLight &&
            options.directionalLight->accepted() &&
            depthResource->epoch != 0 &&
            depthResource->epoch == options.camera->epoch &&
            depthResource->epoch == options.directionalLight->epoch;
        const auto finiteSkylighting =
            std::isfinite(options.skylighting.ambientMinimum) &&
            std::isfinite(options.skylighting.ambientIntensity) &&
            std::isfinite(options.skylighting.skyAmbientTop) &&
            std::isfinite(options.skylighting.skyAmbientBottom);
        const auto resourceOwnedByDevice = [&](ID3D11DeviceChild* child) noexcept {
            if (!child) {
                return false;
            }
            Microsoft::WRL::ComPtr<ID3D11Device> owner;
            child->GetDevice(owner.GetAddressOf());
            return owner.Get() == device_.Get();
        };
        const auto textureViewMatchesSource =
            [&](ID3D11ShaderResourceView* view) noexcept {
                if (!view || !resourceOwnedByDevice(view)) {
                    return false;
                }
                Microsoft::WRL::ComPtr<ID3D11Resource> resource;
                view->GetResource(resource.GetAddressOf());
                Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
                if (!resource || FAILED(resource.As(&texture)) || !texture) {
                    return false;
                }
                D3D11_TEXTURE2D_DESC description{};
                texture->GetDesc(&description);
                return description.Width == sourceDescription.Width &&
                    description.Height == sourceDescription.Height &&
                    description.ArraySize == 1 &&
                    description.SampleDesc.Count == 1 &&
                    description.SampleDesc.Quality == 0;
            };
        const auto skylightingActive = skylightingRequested &&
            finiteSkylighting && options.camera &&
            options.camera->accepted() && depthResource->epoch != 0 &&
            depthResource->epoch == options.camera->epoch &&
            options.dflight &&
            options.dflight->accepted() &&
            resourceOwnedByDevice(options.dflight->albedo.Get()) &&
            resourceOwnedByDevice(options.dflight->packedNormal.Get()) &&
            resourceOwnedByDevice(options.dflight->shadowArray.Get()) &&
            resourceOwnedByDevice(options.dflight->shadowSampler.Get()) &&
            resourceOwnedByDevice(options.dflight->dflightConstants.Get()) &&
            resourceOwnedByDevice(options.dflight->stereoConstants.Get()) &&
            resourceOwnedByDevice(options.dflight->cameraConstants.Get());
        const auto reflectionActive = reflectionRequested &&
            options.dflight && options.dflight->accepted() &&
            textureViewMatchesSource(options.dflight->packedNormal.Get()) &&
            textureViewMatchesSource(options.dflight->material.Get());
        D3D11_TEXTURE2D_DESC adaptationDescription{};
        nativeResources.adaptation->GetDesc(&adaptationDescription);
        if (adaptationDescription.Width != 1 ||
            adaptationDescription.Height != 1 ||
            adaptationDescription.MipLevels != 1 ||
            adaptationDescription.ArraySize != 1 ||
            adaptationDescription.Format !=
                DXGI_FORMAT_R11G11B10_FLOAT ||
            adaptationDescription.SampleDesc.Count != 1) {
            execution.result = E_INVALIDARG;
            execution.failedStage = 243;
            return execution;
        }

        StereoLayoutInspection originalBloomLayout{};
        const StereoLayoutInspection* originalBloomLayoutPointer = nullptr;
        if (originalBloom_) {
            D3D11_TEXTURE2D_DESC originalBloomDescription{};
            nativeResources.bloomAtlas->GetDesc(&originalBloomDescription);
            originalBloomLayout = inspectStereoLayout(
                originalBloomDescription);
            Microsoft::WRL::ComPtr<ID3D11Device> originalBloomDevice;
            nativeResources.bloomAtlas->GetDevice(
                originalBloomDevice.GetAddressOf());
            if (!originalBloomLayout.accepted() ||
                !originalBloomDevice ||
                originalBloomDevice.Get() != device_.Get()) {
                execution.result = E_INVALIDARG;
                execution.failedStage = 309;
                return execution;
            }
            originalBloomLayoutPointer = &originalBloomLayout;
        }

        pollOutputTransferProbe(execution.outputTransferProbe);
        pollSsaoSignalProbe(execution.ssaoSignalProbe);

        if (!ensureResourceGraph(
                plan.eyeWidth,
                plan.eyeHeight,
                depthResource,
                ssaoActive,
                contactShadowRequested,
                skylightingRequested,
                reflectionRequested,
                directAtlasCommit,
                originalBloomLayoutPointer,
                execution.resourcesCreated,
                execution.result,
                execution.failedStage)) {
            return execution;
        }
        if (depthRequired &&
            !ensureDepthSourceView(*depthResource, execution.result)) {
            execution.failedStage = 373;
            return execution;
        }

        ScopedContextState isolated(context1_.Get(), isolatedContextState_);
        if (!isolated.active()) {
            execution.result = E_FAIL;
            execution.failedStage = 244;
            return execution;
        }
        auto gpuFrame = gpuProfiler_ ?
            gpuProfiler_->scopedFrame(context_.Get()) :
            GpuFrameProfiler<32>::ScopedFrame{};
        auto gpuTotal = gpuProfiler_ ?
            gpuProfiler_->scopedSpan(
                context_.Get(),
                GpuProfileStage::kEffectsTotal) :
            GpuFrameProfiler<32>::ScopedSpan{};

        const UINT stride = sizeof(QuadVertex);
        constexpr UINT offset = 0;
        auto* vertexBuffer = quadVertexBuffer_.Get();
        context_->IASetVertexBuffers(0, 1, &vertexBuffer, &stride, &offset);
        context_->IASetInputLayout(inputLayout_.Get());
        context_->IASetPrimitiveTopology(
            D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context_->RSSetState(rasterizerState_.Get());
        constexpr std::array<float, 4> blendFactor{};
        context_->OMSetBlendState(
            blendState_.Get(),
            blendFactor.data(),
            0xFFFFFFFFU);
        context_->OMSetDepthStencilState(nullptr, 0);
        execution.expectedDrawSubmissions = depthRequired ?
            kEffectsDepthDrawsPerCommittedFrame : 0;
        execution.expectedCopySubmissions =
            kEffectsBaseCopiesPerCommittedFrame +
            (directAtlasCommit ?
                0 : kEffectsFallbackCommitCopiesPerCommittedFrame) +
            (originalBloom_ ?
                kEffectsOriginalBloomCopiesPerCommittedFrame : 0);

        std::array<ID3D11ShaderResourceView*, kEffectsEyeCount>
            finalSdrOutputs{};

        for (std::size_t eyeIndex = 0;
             eyeIndex < kEffectsEyeCount;
             ++eyeIndex) {
            {
                auto gpuInput = gpuProfiler_ ?
                    gpuProfiler_->scopedSpan(
                        context_.Get(),
                        GpuProfileStage::kInputTransport) :
                    GpuFrameProfiler<32>::ScopedSpan{};
                const auto sourceBox = toD3DBox(
                    plan.extractionRegions[eyeIndex]);
                context_->CopySubresourceRegion(
                    graph_.hdrInput.texture.Get(),
                    0,
                    0,
                    0,
                    0,
                    sourceAtlas,
                    0,
                    &sourceBox);
                ++execution.copySubmissions;
                if (originalBloom_) {
                    const auto originalBloomBox = toD3DBox(
                        eyeIndex == 0 ? originalBloomLayout.leftEye :
                                        originalBloomLayout.rightEye);
                    context_->CopySubresourceRegion(
                        graph_.originalBloomInputs[eyeIndex].texture.Get(),
                        0,
                        0,
                        0,
                        0,
                        nativeResources.bloomAtlas,
                        0,
                        &originalBloomBox);
                    ++execution.copySubmissions;
                }
            }
            if (depthRequired) {
                auto gpuDepth = gpuProfiler_ ?
                    gpuProfiler_->scopedSpan(
                        context_.Get(),
                        GpuProfileStage::kDepthExtract) :
                    GpuFrameProfiler<32>::ScopedSpan{};
                if (!drawDepthExtract(
                        eyeIndex,
                        execution.drawSubmissions,
                        execution.result,
                        execution.failedStage)) {
                    clearPixelShaderResources();
                    clearOutput();
                    return execution;
                }
            }
            if (!renderEye(
                    eyeIndex,
                    options.camera,
                    ssaoActive,
                    options.directionalLight,
                    contactShadowActive,
                    options.dflight,
                    options.skylighting,
                    skylightingActive,
                    reflectionActive,
                    reflectionsEnabled,
                    puddleReflectionsEnabled,
                    options.enableStereoSsaoReuse,
                    options.enableStereoContactShadowReuse,
                    options.enableStereoSkylightingReuse,
                    options.enableFoveatedReflections,
                    finalSdrOutputs[eyeIndex],
                    execution.drawSubmissions,
                    execution.expectedDrawSubmissions,
                    execution.result,
                    execution.failedStage)) {
                clearPixelShaderResources();
                clearOutput();
                return execution;
            }
            if (eyeIndex == 0) {
                renderOutputTransferControls();
            }
        }

        if (customAdaptation_ && !finalizeCustomAdaptation(
                execution.drawSubmissions,
                execution.expectedDrawSubmissions,
                execution.result,
                execution.failedStage)) {
            clearPixelShaderResources();
            clearOutput();
            return execution;
        }

        clearPixelShaderResources();
        clearOutput();
        execution.result = device_->GetDeviceRemovedReason();
        if (FAILED(execution.result)) {
            execution.failedStage = 269;
            return execution;
        }

        {
            auto gpuOutput = gpuProfiler_ ?
                gpuProfiler_->scopedSpan(
                    context_.Get(),
                    GpuProfileStage::kOutputCommit) :
                GpuFrameProfiler<32>::ScopedSpan{};
            if (directAtlasCommit) {
                const auto captureStock =
                    outputTransferProbe_.state ==
                        OutputTransferProbeState::kReady &&
                    outputTransferProbe_.nativeDestinationReady &&
                    outputTransferProbe_.nativeScratch4AReady;
                if (captureStock && !copyLeftEyeProbeGrid(
                        destinationAtlas,
                        graph_.eyeWidth,
                        graph_.eyeHeight,
                        graph_.stockOutputProbe.texture.Get())) {
                    outputTransferProbe_.failure = E_FAIL;
                    outputTransferProbe_.state =
                        OutputTransferProbeState::kFailed;
                }

                // Both terminal eye images are complete before either
                // canonical atlas half is replaced. The unchanged host
                // transfer shader then targets each native viewport directly.
                for (std::size_t eyeIndex = 0;
                     eyeIndex < kEffectsEyeCount;
                     ++eyeIndex) {
                    if (!drawGameTargetTransfer(
                            finalSdrOutputs[eyeIndex],
                            nativeResources.destinationView,
                            graph_.eyeWidth,
                            graph_.eyeHeight,
                            plan.commitOffsetsX[eyeIndex],
                            execution.drawSubmissions,
                            execution.result,
                            execution.failedStage)) {
                        return execution;
                    }
                    ++execution.expectedDrawSubmissions;
                }
                scheduleOutputTransferProbe(
                    sourceAtlas,
                    graph_.stockOutputProbe.texture.Get(),
                    graph_.stockOutputProbe.width,
                    graph_.stockOutputProbe.height,
                    destinationAtlas,
                    graph_.eyeWidth,
                    graph_.eyeHeight,
                    nativeResources.adaptation);
            } else {
                scheduleOutputTransferProbe(
                    sourceAtlas,
                    destinationAtlas,
                    graph_.eyeWidth,
                    graph_.eyeHeight,
                    graph_.finalOutputs[0].texture.Get(),
                    graph_.eyeWidth,
                    graph_.eyeHeight,
                    nativeResources.adaptation);
                for (std::size_t eyeIndex = 0;
                     eyeIndex < kEffectsEyeCount;
                     ++eyeIndex) {
                    context_->CopySubresourceRegion(
                        destinationAtlas,
                        0,
                        plan.commitOffsetsX[eyeIndex],
                        0,
                        0,
                        graph_.finalOutputs[eyeIndex].texture.Get(),
                        0,
                        nullptr);
                    ++execution.copySubmissions;
                }
            }
        }
        execution.result = device_->GetDeviceRemovedReason();
        if (FAILED(execution.result)) {
            execution.failedStage = 270;
            return execution;
        }

        execution.result = S_OK;
        execution.failedStage = 0;
        execution.ssaoExecuted = ssaoActive;
        execution.detailedShadowsExecuted = contactShadowActive;
        execution.skylightingExecuted = skylightingActive;
        execution.reflectionsExecuted = reflectionActive;
        return execution;
    }

    ColorFilterExecutionResult EffectsExecutor::executeColorFilter(
        ID3D11Texture2D* sourceAtlas,
        ID3D11Texture2D* destinationAtlas) noexcept
    {
        ColorFilterExecutionResult execution{};
        execution.result = E_POINTER;
        execution.failedStage = 311;
        if (!initialized_ || !sourceAtlas || !destinationAtlas ||
            !rGameLutPixelShader_ || sourceAtlas == destinationAtlas) {
            return execution;
        }

        D3D11_TEXTURE2D_DESC sourceDescription{};
        D3D11_TEXTURE2D_DESC destinationDescription{};
        sourceAtlas->GetDesc(&sourceDescription);
        destinationAtlas->GetDesc(&destinationDescription);
        const auto plan = inspectEffectsExecutionPlan(
            sourceDescription,
            destinationDescription);
        execution.planVerdict = plan.verdict;
        if (!plan.accepted()) {
            execution.result = E_INVALIDARG;
            execution.failedStage = 312;
            return execution;
        }

        Microsoft::WRL::ComPtr<ID3D11Device> sourceDevice;
        Microsoft::WRL::ComPtr<ID3D11Device> destinationDevice;
        sourceAtlas->GetDevice(sourceDevice.GetAddressOf());
        destinationAtlas->GetDevice(destinationDevice.GetAddressOf());
        if (!sourceDevice || !destinationDevice ||
            sourceDevice.Get() != device_.Get() ||
            destinationDevice.Get() != device_.Get()) {
            execution.result = E_INVALIDARG;
            execution.failedStage = 313;
            return execution;
        }
        if (!ensureColorFilterResources(
                sourceAtlas,
                sourceDescription.Width,
                sourceDescription.Height,
                sourceDescription.Format,
                execution.resourcesCreated,
                execution.result)) {
            execution.failedStage = 314;
            return execution;
        }

        ScopedContextState isolated(context1_.Get(), isolatedContextState_);
        if (!isolated.active()) {
            execution.result = E_FAIL;
            execution.failedStage = 315;
            return execution;
        }
        auto gpuFrame = gpuProfiler_ ?
            gpuProfiler_->scopedFrame(context_.Get()) :
            GpuFrameProfiler<32>::ScopedFrame{};
        auto gpuColorFilter = gpuProfiler_ ?
            gpuProfiler_->scopedSpan(
                context_.Get(),
                GpuProfileStage::kColorFilter) :
            GpuFrameProfiler<32>::ScopedSpan{};

        const UINT stride = sizeof(QuadVertex);
        constexpr UINT offset = 0;
        auto* vertexBuffer = quadVertexBuffer_.Get();
        context_->IASetVertexBuffers(0, 1, &vertexBuffer, &stride, &offset);
        context_->IASetInputLayout(inputLayout_.Get());
        context_->IASetPrimitiveTopology(
            D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

        for (std::size_t eyeIndex = 0;
             eyeIndex < kEffectsEyeCount;
             ++eyeIndex) {
            if (!drawColorFilter(
                    colorFilter_.sourceView.Get(),
                    colorFilter_.output.rtv.Get(),
                    eyeIndex,
                    plan.eyeWidth,
                    plan.eyeHeight,
                    execution.result)) {
                execution.failedStage = 316;
                clearPixelShaderResources();
                clearOutput();
                return execution;
            }
            ++execution.drawSubmissions;
        }

        clearPixelShaderResources();
        clearOutput();
        execution.result = device_->GetDeviceRemovedReason();
        if (FAILED(execution.result)) {
            execution.failedStage = 317;
            return execution;
        }

        // Both eye outputs are complete in private storage before the native
        // atlas changes. A failure before this point leaves stock untouched.
        context_->CopyResource(
            destinationAtlas,
            colorFilter_.output.texture.Get());
        ++execution.copySubmissions;
        execution.result = device_->GetDeviceRemovedReason();
        if (FAILED(execution.result)) {
            execution.failedStage = 318;
            return execution;
        }

        execution.result = S_OK;
        execution.failedStage = 0;
        return execution;
    }

    EffectsExecutor::RenderTargetBinding EffectsExecutor::resolveRenderTarget(
        const std::string_view name,
        const Texture& fallback) noexcept
    {
        if (name.empty()) {
            return { fallback.rtv.Get(), fallback.width, fallback.height };
        }
        for (std::size_t index = 0;
             index < kFixedTargetVariables.size();
             ++index) {
            if (equalsIgnoreCase(
                    name,
                    kFixedTargetVariables[index])) {
                const auto& target = graph_.fixedTargets[index];
                return { target.rtv.Get(), target.width, target.height };
            }
        }
        for (std::size_t index = 0;
             index < kFullSizeTargetVariables.size();
             ++index) {
            if (equalsIgnoreCase(
                    name,
                    kFullSizeTargetVariables[index])) {
                const auto& target = graph_.fullSizeTargets[index];
                return { target.rtv.Get(), target.width, target.height };
            }
        }
        return { fallback.rtv.Get(), fallback.width, fallback.height };
    }

    bool EffectsExecutor::validateDirectAtlasCommit(
        ID3D11Texture2D* destinationAtlas,
        ID3D11RenderTargetView* destinationView) const noexcept
    {
        if (!destinationAtlas || !destinationView || !device_) {
            return false;
        }

        Microsoft::WRL::ComPtr<ID3D11Device> viewDevice;
        destinationView->GetDevice(viewDevice.GetAddressOf());
        Microsoft::WRL::ComPtr<ID3D11Resource> viewResource;
        destinationView->GetResource(viewResource.GetAddressOf());
        if (viewDevice.Get() != device_.Get() ||
            viewResource.Get() != destinationAtlas) {
            return false;
        }

        D3D11_RENDER_TARGET_VIEW_DESC description{};
        destinationView->GetDesc(&description);
        return description.Format == DXGI_FORMAT_R11G11B10_FLOAT &&
            description.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D &&
            description.Texture2D.MipSlice == 0;
    }

    bool EffectsExecutor::executeTechniqueSequence(
        EffectVariables& effect,
        const TechniqueSequence& sequence,
        ID3D11ShaderResourceView* input,
        Texture& output,
        Texture& temporary,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage,
        bool& resultInOutput) noexcept
    {
        resultInOutput = false;
        if (!effect.graph.effect || !input || !output.rtv || !output.srv ||
            !temporary.rtv || !temporary.srv) {
            result = E_POINTER;
            failedStage = stage;
            return false;
        }

        std::uint32_t swapCounter{};
        bool executed{};
        for (const auto& step : sequence.steps) {
            if (step.passes.empty() || !step.enabled()) {
                continue;
            }

            ID3D11ShaderResourceView* stepInput{};
            Texture* stepOutput{};
            if (sequence.steps.size() == 1 || swapCounter == 0) {
                stepInput = input;
                stepOutput = &output;
            } else if ((swapCounter & 1U) == 0) {
                stepInput = temporary.srv.Get();
                stepOutput = &output;
            } else {
                stepInput = output.srv.Get();
                stepOutput = &temporary;
            }

            auto target = RenderTargetBinding{
                stepOutput->rtv.Get(),
                stepOutput->width,
                stepOutput->height,
            };
            if (!step.renderTarget.empty()) {
                target = resolveRenderTarget(
                    step.renderTarget,
                    *stepOutput);
            } else {
                ++swapCounter;
            }
            if (effect.textureColor) {
                result = effect.textureColor->SetResource(stepInput);
                if (FAILED(result)) {
                    failedStage = stage;
                    return false;
                }
            }
            expectedDrawSubmissions += step.passCount;
            if (!drawTechnique(
                    step.passes,
                    effect.screenSize,
                    target.view,
                    target.width,
                    target.height,
                    drawSubmissions,
                    result,
                    failedStage,
                    stage)) {
                return false;
            }
            executed = true;
            resultInOutput = target.view == output.rtv.Get();
        }
        if (!executed) {
            result = E_INVALIDARG;
            failedStage = stage;
            return false;
        }
        return true;
    }

    bool EffectsExecutor::executeNamedTechnique(
        EffectVariables& effect,
        const char* name,
        Texture& output,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        const auto* sequence = effect.graph.find(name);
        if (!sequence || !output.rtv) {
            result = E_INVALIDARG;
            failedStage = stage;
            return false;
        }
        bool executed{};
        for (const auto& step : sequence->steps) {
            if (step.passes.empty() || !step.enabled()) {
                continue;
            }
            const auto target = resolveRenderTarget(
                step.renderTarget,
                output);
            expectedDrawSubmissions += step.passCount;
            if (!drawTechnique(
                    step.passes,
                    effect.screenSize,
                    target.view,
                    target.width,
                    target.height,
                    drawSubmissions,
                    result,
                    failedStage,
                    stage)) {
                return false;
            }
            executed = true;
        }
        if (!executed) {
            result = E_INVALIDARG;
            failedStage = stage;
            return false;
        }
        return true;
    }

    bool EffectsExecutor::updateSsaoConstants(
        const SsaoConstants& constants,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        result = context_->Map(
            ssaoConstantsBuffer_.Get(),
            0,
            D3D11_MAP_WRITE_DISCARD,
            0,
            &mapped);
        if (FAILED(result) || !mapped.pData) {
            failedStage = stage;
            return false;
        }
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        context_->Unmap(ssaoConstantsBuffer_.Get(), 0);
        auto* buffer = ssaoConstantsBuffer_.Get();
        context_->PSSetConstantBuffers(0, 1, &buffer);
        return true;
    }

    bool EffectsExecutor::updateContactShadowConstants(
        const ContactShadowConstants& constants,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        result = context_->Map(
            contactShadowConstantsBuffer_.Get(),
            0,
            D3D11_MAP_WRITE_DISCARD,
            0,
            &mapped);
        if (FAILED(result) || !mapped.pData) {
            failedStage = stage;
            return false;
        }
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        context_->Unmap(contactShadowConstantsBuffer_.Get(), 0);
        auto* buffer = contactShadowConstantsBuffer_.Get();
        context_->PSSetConstantBuffers(0, 1, &buffer);
        return true;
    }

    bool EffectsExecutor::updateSkylightingConstants(
        const SkylightingConstants& constants,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        result = context_->Map(
            skylightingConstantsBuffer_.Get(),
            0,
            D3D11_MAP_WRITE_DISCARD,
            0,
            &mapped);
        if (FAILED(result) || !mapped.pData) {
            failedStage = stage;
            return false;
        }
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        context_->Unmap(skylightingConstantsBuffer_.Get(), 0);
        auto* buffer = skylightingConstantsBuffer_.Get();
        context_->PSSetConstantBuffers(0, 1, &buffer);
        return true;
    }

    bool EffectsExecutor::updateReflectionConstants(
        const ReflectionConstants& constants,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        result = context_->Map(
            reflectionConstantsBuffer_.Get(),
            0,
            D3D11_MAP_WRITE_DISCARD,
            0,
            &mapped);
        if (FAILED(result) || !mapped.pData) {
            failedStage = stage;
            return false;
        }
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        context_->Unmap(reflectionConstantsBuffer_.Get(), 0);
        auto* buffer = reflectionConstantsBuffer_.Get();
        context_->PSSetConstantBuffers(0, 1, &buffer);
        return true;
    }

    bool EffectsExecutor::updateLightingCompositeConstants(
        const LightingCompositeConstants& constants,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        result = context_->Map(
            lightingCompositeConstantsBuffer_.Get(),
            0,
            D3D11_MAP_WRITE_DISCARD,
            0,
            &mapped);
        if (FAILED(result) || !mapped.pData) {
            failedStage = stage;
            return false;
        }
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        context_->Unmap(lightingCompositeConstantsBuffer_.Get(), 0);
        return true;
    }

    bool EffectsExecutor::drawSkylightingPass(
        ID3D11PixelShader* shader,
        const std::span<ID3D11ShaderResourceView* const> inputs,
        ID3D11RenderTargetView* output,
        const std::uint32_t width,
        const std::uint32_t height,
        const DFLightCaptureSnapshot& dflight,
        const SkylightingPassBindings bindings,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        const auto usesShadowProjection =
            bindings == SkylightingPassBindings::kShadowProjection;
        const auto usesNativeConstants = usesShadowProjection;
        if (!shader || !output || width == 0 || height == 0 ||
            inputs.empty() ||
            std::ranges::any_of(inputs, [](const auto* input) {
                return input == nullptr;
            }) ||
            (usesNativeConstants && !dflight.accepted())) {
            result = E_POINTER;
            failedStage = stage;
            return false;
        }
        clearPixelShaderResources();
        clearOutput();
        const D3D11_VIEWPORT viewport{
            0.0F,
            0.0F,
            static_cast<float>(width),
            static_cast<float>(height),
            0.0F,
            1.0F,
        };
        context_->RSSetViewports(1, &viewport);
        context_->OMSetRenderTargets(1, &output, nullptr);
        constexpr std::array<float, 4> blendFactor{};
        context_->OMSetBlendState(
            blendState_.Get(), blendFactor.data(), 0xFFFFFFFFU);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->RSSetState(rasterizerState_.Get());
        context_->VSSetShader(downsampleVertexShader_.Get(), nullptr, 0);
        context_->PSSetShader(shader, nullptr, 0);
        std::array<ID3D11SamplerState*, 2> samplers{
            pointSampler_.Get(),
            usesShadowProjection ? dflight.shadowSampler.Get() :
                                   linearSampler_.Get(),
        };
        context_->PSSetSamplers(
            0, static_cast<UINT>(samplers.size()), samplers.data());
        context_->PSSetShaderResources(
            0, static_cast<UINT>(inputs.size()), inputs.data());
        if (usesShadowProjection) {
            auto* dflightBuffer = dflight.dflightConstants.Get();
            context_->PSSetConstantBuffers(2, 1, &dflightBuffer);
        }
        if (usesNativeConstants) {
            auto* stereoBuffer = dflight.stereoConstants.Get();
            auto* cameraBuffer = dflight.cameraConstants.Get();
            context_->PSSetConstantBuffers(8, 1, &stereoBuffer);
            context_->PSSetConstantBuffers(12, 1, &cameraBuffer);
        }
        context_->Draw(4, 0);
        ++drawSubmissions;
        ++expectedDrawSubmissions;
        clearPixelShaderResources();
        clearOutput();
        if (usesShadowProjection) {
            ID3D11Buffer* nullBuffer{};
            context_->PSSetConstantBuffers(2, 1, &nullBuffer);
        }
        if (usesNativeConstants) {
            ID3D11Buffer* nullBuffer{};
            context_->PSSetConstantBuffers(8, 1, &nullBuffer);
            context_->PSSetConstantBuffers(12, 1, &nullBuffer);
        }
        result = device_->GetDeviceRemovedReason();
        if (FAILED(result)) {
            failedStage = stage;
            return false;
        }
        result = S_OK;
        return true;
    }

    bool EffectsExecutor::drawSsaoPass(
        ID3D11PixelShader* shader,
        const std::span<ID3D11ShaderResourceView* const> inputs,
        ID3D11RenderTargetView* output,
        const std::uint32_t width,
        const std::uint32_t height,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        if (!shader || !output || width == 0 || height == 0 ||
            inputs.empty() ||
            std::ranges::any_of(inputs, [](const auto* input) {
                return input == nullptr;
            })) {
            result = E_POINTER;
            failedStage = stage;
            return false;
        }
        clearPixelShaderResources();
        clearOutput();
        const D3D11_VIEWPORT viewport{
            0.0F,
            0.0F,
            static_cast<float>(width),
            static_cast<float>(height),
            0.0F,
            1.0F,
        };
        context_->RSSetViewports(1, &viewport);
        context_->OMSetRenderTargets(1, &output, nullptr);
        constexpr std::array<float, 4> blendFactor{};
        context_->OMSetBlendState(
            blendState_.Get(),
            blendFactor.data(),
            0xFFFFFFFFU);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->RSSetState(rasterizerState_.Get());
        context_->VSSetShader(downsampleVertexShader_.Get(), nullptr, 0);
        context_->PSSetShader(shader, nullptr, 0);
        std::array<ID3D11SamplerState*, 2> samplers{
            shader == downsamplePixelShader_.Get() ?
                linearSampler_.Get() : pointSampler_.Get(),
            linearSampler_.Get(),
        };
        context_->PSSetSamplers(
            0,
            static_cast<UINT>(samplers.size()),
            samplers.data());
        context_->PSSetShaderResources(
            0,
            static_cast<UINT>(inputs.size()),
            inputs.data());
        context_->Draw(4, 0);
        ++drawSubmissions;
        ++expectedDrawSubmissions;
        clearPixelShaderResources();
        clearOutput();
        result = device_->GetDeviceRemovedReason();
        if (FAILED(result)) {
            failedStage = stage;
            return false;
        }
        result = S_OK;
        return true;
    }

    bool EffectsExecutor::drawDepthExtract(
        const std::size_t eyeIndex,
        std::uint32_t& drawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (eyeIndex >= kEffectsEyeCount || !depthSourceView_ ||
            !graph_.depthInputs[eyeIndex].rtv || !depthExtractPixelShader_ ||
            !depthExtractConstantsBuffer_) {
            result = E_POINTER;
            failedStage = 374;
            return false;
        }

        D3D11_MAPPED_SUBRESOURCE mapped{};
        result = context_->Map(
            depthExtractConstantsBuffer_.Get(),
            0,
            D3D11_MAP_WRITE_DISCARD,
            0,
            &mapped);
        if (FAILED(result) || !mapped.pData) {
            failedStage = 375;
            return false;
        }
        const DepthExtractConstants constants{
            .uvScaleBias = {
                0.5F,
                1.0F,
                eyeIndex == 0 ? 0.0F : 0.5F,
                0.0F,
            },
        };
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        context_->Unmap(depthExtractConstantsBuffer_.Get(), 0);

        clearPixelShaderResources();
        clearOutput();
        const D3D11_VIEWPORT viewport{
            0.0F,
            0.0F,
            static_cast<float>(graph_.eyeWidth),
            static_cast<float>(graph_.eyeHeight),
            0.0F,
            1.0F,
        };
        context_->RSSetViewports(1, &viewport);
        auto* output = graph_.depthInputs[eyeIndex].rtv.Get();
        context_->OMSetRenderTargets(1, &output, nullptr);
        constexpr std::array<float, 4> blendFactor{};
        context_->OMSetBlendState(
            blendState_.Get(),
            blendFactor.data(),
            0xFFFFFFFFU);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->RSSetState(rasterizerState_.Get());
        context_->VSSetShader(downsampleVertexShader_.Get(), nullptr, 0);
        context_->PSSetShader(depthExtractPixelShader_.Get(), nullptr, 0);
        auto* constantsBuffer = depthExtractConstantsBuffer_.Get();
        context_->PSSetConstantBuffers(0, 1, &constantsBuffer);
        auto* sampler = pointSampler_.Get();
        context_->PSSetSamplers(0, 1, &sampler);
        auto* source = depthSourceView_.Get();
        context_->PSSetShaderResources(0, 1, &source);
        context_->Draw(4, 0);
        ++drawSubmissions;
        clearPixelShaderResources();
        clearOutput();
        ID3D11Buffer* nullBuffer{};
        context_->PSSetConstantBuffers(0, 1, &nullBuffer);
        result = device_->GetDeviceRemovedReason();
        if (FAILED(result)) {
            failedStage = 376;
            return false;
        }
        result = S_OK;
        return true;
    }

    bool EffectsExecutor::executeSsaoSsillEye(
        const std::size_t eyeIndex,
        const StereoCameraSnapshot& camera,
        const bool enableStereoReuse,
        ID3D11ShaderResourceView*& hdrSource,
        ID3D11ShaderResourceView*& aoSignal,
        bool& finalFilterInComposite,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (eyeIndex >= kEffectsEyeCount || !camera.accepted() ||
            !graph_.ssao.allocated || !graph_.depthInputs[eyeIndex].srv ||
            !hdrSource) {
            result = E_POINTER;
            failedStage = 322;
            return false;
        }
        finalFilterInComposite = false;

        SsaoConstants constants{};
        constants.inverseComposite = camera.inverseComposite[eyeIndex];
        constants.leftComposite = camera.composite[0];
        constants.leftInverseComposite = camera.inverseComposite[0];
        constants.fullSize = {
            static_cast<float>(graph_.eyeWidth),
            static_cast<float>(graph_.eyeHeight),
            1.0F / static_cast<float>(graph_.eyeWidth),
            1.0F / static_cast<float>(graph_.eyeHeight),
        };
        constants.aoSize = {
            static_cast<float>(graph_.ssao.aoWidth),
            static_cast<float>(graph_.ssao.aoHeight),
            1.0F / static_cast<float>(graph_.ssao.aoWidth),
            1.0F / static_cast<float>(graph_.ssao.aoHeight),
        };
        constants.sourceSize = {
            static_cast<float>(graph_.ssao.sourceWidth),
            static_cast<float>(graph_.ssao.sourceHeight),
            1.0F / static_cast<float>(graph_.ssao.sourceWidth),
            1.0F / static_cast<float>(graph_.ssao.sourceHeight),
        };
        constants.parameters = {
            std::max(ssaoPreset_.samplingRange, 1.0e-4F),
            ssaoPreset_.selectedAoIntensity(interior_),
            ssaoPreset_.selectedAoAmount(interior_),
            ssaoPreset_.selectedIlAmount(interior_),
        };
        constants.flags = {
            ssaoPreset_.sampleCount(),
            (ssaoPreset_.useSelfIntersecting ? 1U : 0U) |
                (ssaoPreset_.useIndirectLighting ? 2U : 0U) |
                (ssaoPreset_.useComplexAmbientOcclusion ? 4U : 0U) |
                (interior_ ? 8U : 0U),
            ssaoPreset_.filterRadius(),
            ssaoPreset_.selectedMixingType(interior_),
        };
        constants.stereoParameters = {
            2.5F,
            1.0e-4F,
            0.0F,
            0.0F,
        };
        constants.stereoFlags = {
            static_cast<std::uint32_t>(eyeIndex),
            enableStereoReuse && eyeIndex == 1 ? 1U : 0U,
            0U,
            0U,
        };

        if (!updateSsaoConstants(constants, result, failedStage, 323)) {
            return false;
        }
        if (ssaoPreset_.useIndirectLighting) {
            const std::array inputs{ hdrSource };
            if (!drawSsaoPass(
                    downsamplePixelShader_.Get(),
                    inputs,
                    graph_.ssao.sourceColor.rtv.Get(),
                    graph_.ssao.sourceWidth,
                    graph_.ssao.sourceHeight,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    324)) {
                return false;
            }
        }
        {
            const std::array inputs{ graph_.depthInputs[eyeIndex].srv.Get() };
            if (!drawSsaoPass(
                    ssaoNormalDepthPixelShader_.Get(),
                    inputs,
                    graph_.ssao.normalDepth.rtv.Get(),
                    graph_.ssao.sourceWidth,
                    graph_.ssao.sourceHeight,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    325)) {
                return false;
            }
        }
        {
            const std::array inputs{
                graph_.depthInputs[eyeIndex].srv.Get(),
                graph_.ssao.normalDepth.srv.Get(),
                ssaoPreset_.useIndirectLighting ?
                    graph_.ssao.sourceColor.srv.Get() : hdrSource,
                graph_.ssao.occlusion[eyeIndex == 1 ? 0 : 1].srv.Get(),
                graph_.depthInputs[0].srv.Get(),
            };
            if (!drawSsaoPass(
                    ssaoEvaluatePixelShader_.Get(),
                    inputs,
                    graph_.ssao.occlusion[eyeIndex].rtv.Get(),
                    graph_.ssao.aoWidth,
                    graph_.ssao.aoHeight,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    326)) {
                return false;
            }
        }

        ID3D11ShaderResourceView* filterInput =
            graph_.ssao.occlusion[eyeIndex].srv.Get();
        const auto* rawOcclusion = filterInput;
        std::size_t filterOutputIndex{};
        if (ssaoPreset_.enableComplexFilter) {
            constants.filterParameters = {
                0.0F,
                0.0F,
                1.0F / static_cast<float>(graph_.ssao.aoWidth),
                1.0F / static_cast<float>(graph_.ssao.aoHeight),
            };
            if (!updateSsaoConstants(constants, result, failedStage, 327)) {
                return false;
            }
            const std::array inputs{
                filterInput,
                graph_.depthInputs[eyeIndex].srv.Get(),
                graph_.ssao.normalDepth.srv.Get(),
            };
            if (!drawSsaoPass(
                    ssaoFilterPixelShader_.Get(),
                    inputs,
                    graph_.ssao.fullFilter[0].rtv.Get(),
                    graph_.eyeWidth,
                    graph_.eyeHeight,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    327)) {
                return false;
            }
            filterInput = graph_.ssao.fullFilter[0].srv.Get();
            filterOutputIndex = 1;
        }

        constants.filterParameters = {
            1.0F,
            0.0F,
            filterInput == rawOcclusion ?
                1.0F / static_cast<float>(graph_.ssao.aoWidth) :
                1.0F / static_cast<float>(graph_.eyeWidth),
            filterInput == rawOcclusion ?
                1.0F / static_cast<float>(graph_.ssao.aoHeight) :
                1.0F / static_cast<float>(graph_.eyeHeight),
        };
        if (!updateSsaoConstants(constants, result, failedStage, 328)) {
            return false;
        }
        {
            const std::array inputs{
                filterInput,
                graph_.depthInputs[eyeIndex].srv.Get(),
                graph_.ssao.normalDepth.srv.Get(),
            };
            if (!drawSsaoPass(
                    ssaoFilterPixelShader_.Get(),
                    inputs,
                    graph_.ssao.fullFilter[filterOutputIndex].rtv.Get(),
                    graph_.eyeWidth,
                    graph_.eyeHeight,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    328)) {
                return false;
            }
        }
        filterInput = graph_.ssao.fullFilter[filterOutputIndex].srv.Get();
        filterOutputIndex = 1U - filterOutputIndex;
        constants.filterParameters = {
            0.0F,
            1.0F,
            1.0F / static_cast<float>(graph_.eyeWidth),
            1.0F / static_cast<float>(graph_.eyeHeight),
        };
        if (!updateSsaoConstants(constants, result, failedStage, 329)) {
            return false;
        }
        const auto captureFinalFilter = eyeIndex == 0 &&
            ssaoSignalProbe_.state == SsaoSignalProbeState::kReady;
        if (captureFinalFilter) {
            const std::array inputs{
                filterInput,
                graph_.depthInputs[eyeIndex].srv.Get(),
                graph_.ssao.normalDepth.srv.Get(),
            };
            if (!drawSsaoPass(
                    ssaoFilterPixelShader_.Get(),
                    inputs,
                    graph_.ssao.fullFilter[filterOutputIndex].rtv.Get(),
                    graph_.eyeWidth,
                    graph_.eyeHeight,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    329)) {
                return false;
            }
            scheduleSsaoSignalProbe(eyeIndex, filterOutputIndex);
            aoSignal = graph_.ssao.fullFilter[filterOutputIndex].srv.Get();
        } else {
            // The lighting composite evaluates this identical final vertical
            // filter and explicitly quantizes its result through fp16 before
            // AO/IL composition. That preserves the former R16 target
            // boundary while removing one full-resolution draw per eye.
            aoSignal = filterInput;
            finalFilterInComposite = true;
        }
        return true;
    }

    bool EffectsExecutor::executeContactShadowEye(
        const std::size_t eyeIndex,
        const StereoCameraSnapshot& camera,
        const DirectionalLightSnapshot& directionalLight,
        const bool enableStereoReuse,
        ID3D11ShaderResourceView*& contactSignal,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (eyeIndex >= kEffectsEyeCount || !camera.accepted() ||
            !directionalLight.accepted() ||
            camera.epoch != directionalLight.epoch ||
            !graph_.contactShadows.allocated ||
            !graph_.depthInputs[eyeIndex].srv) {
            result = E_POINTER;
            failedStage = 381;
            return false;
        }

        ContactShadowConstants constants{};
        constants.composite = camera.composite[eyeIndex];
        constants.inverseComposite = camera.inverseComposite[eyeIndex];
        constants.leftComposite = camera.composite[0];
        constants.leftInverseComposite = camera.inverseComposite[0];
        constants.fullSize = {
            static_cast<float>(graph_.eyeWidth),
            static_cast<float>(graph_.eyeHeight),
            1.0F / static_cast<float>(graph_.eyeWidth),
            1.0F / static_cast<float>(graph_.eyeHeight),
        };
        constants.shadowSize = {
            static_cast<float>(graph_.contactShadows.width),
            static_cast<float>(graph_.contactShadows.height),
            1.0F / static_cast<float>(graph_.contactShadows.width),
            1.0F / static_cast<float>(graph_.contactShadows.height),
        };
        constants.lightDirection = {
            directionalLight.surfaceToLight[0],
            directionalLight.surfaceToLight[1],
            directionalLight.surfaceToLight[2],
            directionalLight.cascadeAgreement,
        };
        constants.parameters = {
            64.0F,
            3.0F,
            0.55F,
            12.0F,
        };
        constants.flags = {
            detailedShadowPreset_.sampleCount(),
            detailedShadowPreset_.firstPersonModels ? 1U : 0U,
            0U,
            0U,
        };
        constants.stereoParameters = {
            2.5F,
            1.0e-4F,
            0.0F,
            0.0F,
        };
        constants.stereoFlags = {
            static_cast<std::uint32_t>(eyeIndex),
            enableStereoReuse && eyeIndex == 1 ? 1U : 0U,
            0U,
            0U,
        };
        if (!updateContactShadowConstants(
                constants,
                result,
                failedStage,
                382)) {
            return false;
        }
        {
            const std::array inputs{
                graph_.depthInputs[eyeIndex].srv.Get(),
                graph_.contactShadows.visibility[
                    eyeIndex == 1 ? 0 : 1].srv.Get(),
                graph_.depthInputs[0].srv.Get(),
            };
            if (!drawSsaoPass(
                    contactShadowEvaluatePixelShader_.Get(),
                    inputs,
                    graph_.contactShadows.visibility[eyeIndex].rtv.Get(),
                    graph_.contactShadows.width,
                    graph_.contactShadows.height,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    383)) {
                return false;
            }
        }
        contactSignal = graph_.contactShadows.visibility[eyeIndex].srv.Get();
        return true;
    }

    bool EffectsExecutor::executeSkylightingEye(
        const std::size_t eyeIndex,
        const StereoCameraSnapshot& camera,
        const DFLightCaptureSnapshot& dflight,
        const SkylightingFrameParameters& parameters,
        const bool enableStereoReuse,
        ID3D11ShaderResourceView*& skylightingSignal,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (eyeIndex >= kEffectsEyeCount || !camera.accepted() ||
            !dflight.accepted() ||
            !graph_.skylighting.allocated ||
            !graph_.depthInputs[eyeIndex].srv) {
            result = E_POINTER;
            failedStage = 391;
            return false;
        }

        SkylightingConstants constants{};
        constants.composite = camera.composite[eyeIndex];
        constants.inverseComposite = camera.inverseComposite[eyeIndex];
        constants.leftComposite = camera.composite[0];
        constants.leftInverseComposite = camera.inverseComposite[0];
        constants.fullSize = {
            static_cast<float>(graph_.eyeWidth),
            static_cast<float>(graph_.eyeHeight),
            1.0F / static_cast<float>(graph_.eyeWidth),
            1.0F / static_cast<float>(graph_.eyeHeight),
        };
        constants.skylightSize = {
            static_cast<float>(graph_.skylighting.width),
            static_cast<float>(graph_.skylighting.height),
            1.0F / static_cast<float>(graph_.skylighting.width),
            1.0F / static_cast<float>(graph_.skylighting.height),
        };
        constants.parameters = {
            std::clamp(parameters.ambientMinimum, 0.0F, 1.0F),
            std::clamp(parameters.ambientIntensity, 0.0F, 4.0F),
            std::clamp(parameters.skyAmbientTop, 0.0F, 4.0F),
            std::clamp(parameters.skyAmbientBottom, 0.0F, 4.0F),
        };
        constants.flags = {
            static_cast<std::uint32_t>(eyeIndex),
            skylightingPreset_.skyAmbientCalculation ? 1U : 0U,
            interior_ ? 1U : 0U,
            0U,
        };
        constants.stereoParameters = {
            1.25F,
            5.0e-4F,
            0.0F,
            0.0F,
        };
        constants.stereoFlags = {
            static_cast<std::uint32_t>(eyeIndex),
            enableStereoReuse && eyeIndex == 1 ? 1U : 0U,
            0U,
            0U,
        };
        if (!updateSkylightingConstants(constants, result, failedStage, 392)) {
            return false;
        }
        {
            const auto evaluationOutputIndex = eyeIndex == 0 ? 2U : 1U;
            const std::array inputs{
                graph_.depthInputs[eyeIndex].srv.Get(),
                dflight.shadowArray.Get(),
                graph_.skylighting.visibility[
                    eyeIndex == 0 ? 1U : 2U].srv.Get(),
                graph_.depthInputs[0].srv.Get(),
            };
            if (!drawSkylightingPass(
                    skylightingEvaluatePixelShader_.Get(),
                    inputs,
                    graph_.skylighting.visibility[
                        evaluationOutputIndex].rtv.Get(),
                    graph_.skylighting.width,
                    graph_.skylighting.height,
                    dflight,
                    SkylightingPassBindings::kShadowProjection,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    393)) {
                return false;
            }
        }

        constexpr std::array<std::array<float, 4>, 3> blurPasses{
            std::array<float, 4>{ 0.0F, 0.0F, 7.0F, 0.0F },
            std::array<float, 4>{ 0.0F, 0.0F, 5.0F, 1.0F },
            std::array<float, 4>{ 0.0F, 0.0F, 2.0F, 2.0F },
        };
        ID3D11ShaderResourceView* blurInput =
            graph_.skylighting.visibility[eyeIndex == 0 ? 2U : 1U]
                .srv.Get();
        std::size_t outputIndex{};
        for (std::size_t pass = 0; pass < blurPasses.size(); ++pass) {
            constants.blurParameters = blurPasses[pass];
            if (!updateSkylightingConstants(
                    constants,
                    result,
                    failedStage,
                    static_cast<std::uint32_t>(394 + pass))) {
                return false;
            }
            const std::array inputs{
                blurInput,
                graph_.depthInputs[eyeIndex].srv.Get(),
            };
            if (!drawSkylightingPass(
                    skylightingBlurPixelShader_.Get(),
                    inputs,
                    graph_.skylighting.visibility[outputIndex].rtv.Get(),
                    graph_.skylighting.width,
                    graph_.skylighting.height,
                    dflight,
                    SkylightingPassBindings::kNone,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    static_cast<std::uint32_t>(394 + pass))) {
                return false;
            }
            blurInput = graph_.skylighting.visibility[outputIndex].srv.Get();
            outputIndex = 1U - outputIndex;
        }

        skylightingSignal = blurInput;
        return true;
    }

    bool EffectsExecutor::executeLightingCompositeEye(
        const std::size_t eyeIndex,
        const DFLightCaptureSnapshot* dflight,
        const bool ssaoActive,
        const bool ssaoFinalFilterInComposite,
        const bool contactShadowActive,
        const bool skylightingActive,
        ID3D11ShaderResourceView* aoSignal,
        ID3D11ShaderResourceView* contactSignal,
        ID3D11ShaderResourceView* skylightingSignal,
        ID3D11ShaderResourceView*& hdrSource,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (eyeIndex >= kEffectsEyeCount ||
            (!ssaoActive && !contactShadowActive && !skylightingActive) ||
            !hdrSource || !graph_.depthInputs[eyeIndex].srv ||
            !graph_.lightingComposite.rtv ||
            !graph_.lightingComposite.srv ||
            !lightingCompositePixelShader_ ||
            !lightingCompositeConstantsBuffer_ ||
            (ssaoActive && !aoSignal) ||
            (contactShadowActive && !contactSignal) ||
            (skylightingActive &&
             (!skylightingSignal || !dflight || !dflight->accepted()))) {
            result = E_POINTER;
            failedStage = 397;
            return false;
        }

        const LightingCompositeConstants constants{
            .enabled = {
                ssaoActive ? 1U : 0U,
                contactShadowActive ? 1U : 0U,
                skylightingActive ? 1U : 0U,
                ssaoFinalFilterInComposite ? 1U : 0U,
            },
        };
        if (!updateLightingCompositeConstants(
                constants, result, failedStage, 397)) {
            return false;
        }

        clearPixelShaderResources();
        clearOutput();
        const D3D11_VIEWPORT viewport{
            0.0F,
            0.0F,
            static_cast<float>(graph_.eyeWidth),
            static_cast<float>(graph_.eyeHeight),
            0.0F,
            1.0F,
        };
        context_->RSSetViewports(1, &viewport);
        auto* output = graph_.lightingComposite.rtv.Get();
        context_->OMSetRenderTargets(1, &output, nullptr);
        constexpr std::array<float, 4> blendFactor{};
        context_->OMSetBlendState(
            blendState_.Get(), blendFactor.data(), 0xFFFFFFFFU);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->RSSetState(rasterizerState_.Get());
        context_->VSSetShader(downsampleVertexShader_.Get(), nullptr, 0);
        context_->PSSetShader(lightingCompositePixelShader_.Get(), nullptr, 0);
        const std::array samplers{
            pointSampler_.Get(),
            linearSampler_.Get(),
        };
        context_->PSSetSamplers(
            0, static_cast<UINT>(samplers.size()), samplers.data());
        const std::array inputs{
            hdrSource,
            aoSignal,
            contactSignal,
            graph_.depthInputs[eyeIndex].srv.Get(),
            skylightingSignal,
            ssaoActive ? graph_.ssao.normalDepth.srv.Get() : nullptr,
        };
        context_->PSSetShaderResources(
            0, static_cast<UINT>(inputs.size()), inputs.data());
        const std::array buffers{
            ssaoConstantsBuffer_.Get(),
            contactShadowConstantsBuffer_.Get(),
            skylightingConstantsBuffer_.Get(),
            lightingCompositeConstantsBuffer_.Get(),
        };
        context_->PSSetConstantBuffers(
            0, static_cast<UINT>(buffers.size()), buffers.data());
        if (skylightingActive) {
            auto* stereoBuffer = dflight->stereoConstants.Get();
            auto* cameraBuffer = dflight->cameraConstants.Get();
            context_->PSSetConstantBuffers(8, 1, &stereoBuffer);
            context_->PSSetConstantBuffers(12, 1, &cameraBuffer);
        }
        context_->Draw(4, 0);
        ++drawSubmissions;
        ++expectedDrawSubmissions;
        clearPixelShaderResources();
        clearOutput();
        constexpr std::array<ID3D11Buffer*, 4> nullBuffers{};
        context_->PSSetConstantBuffers(
            0, static_cast<UINT>(nullBuffers.size()), nullBuffers.data());
        if (skylightingActive) {
            ID3D11Buffer* nullBuffer{};
            context_->PSSetConstantBuffers(8, 1, &nullBuffer);
            context_->PSSetConstantBuffers(12, 1, &nullBuffer);
        }
        result = device_->GetDeviceRemovedReason();
        if (FAILED(result)) {
            failedStage = 397;
            return false;
        }
        hdrSource = graph_.lightingComposite.srv.Get();
        result = S_OK;
        failedStage = 0;
        return true;
    }

    bool EffectsExecutor::executeReflectionEye(
        const std::size_t eyeIndex,
        const StereoCameraSnapshot& camera,
        const DFLightCaptureSnapshot& dflight,
        const bool enableReflections,
        const bool enablePuddleReflections,
        const bool enableFoveatedReflections,
        ID3D11ShaderResourceView*& hdrSource,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (eyeIndex >= kEffectsEyeCount || !camera.accepted() ||
            !dflight.accepted() || !dflight.packedNormal ||
            !dflight.material ||
            !graph_.reflections.allocated ||
            !graph_.reflections.trace.rtv ||
            !graph_.reflections.composite.rtv ||
            !graph_.depthInputs[eyeIndex].srv || !hdrSource ||
            (!enableReflections && !enablePuddleReflections)) {
            result = E_POINTER;
            failedStage = 402;
            return false;
        }

        ReflectionConstants constants{};
        constants.composite = camera.composite[eyeIndex];
        constants.inverseComposite = camera.inverseComposite[eyeIndex];
        constants.fullSize = {
            static_cast<float>(graph_.eyeWidth),
            static_cast<float>(graph_.eyeHeight),
            1.0F / static_cast<float>(graph_.eyeWidth),
            1.0F / static_cast<float>(graph_.eyeHeight),
        };
        constants.traceSize = {
            static_cast<float>(graph_.reflections.traceWidth),
            static_cast<float>(graph_.reflections.traceHeight),
            1.0F / static_cast<float>(graph_.reflections.traceWidth),
            1.0F / static_cast<float>(graph_.reflections.traceHeight),
        };
        constants.parameters = {
            2500.0F,
            2.5F,
            0.0015F,
            0.06F,
        };
        constants.flags = {
            static_cast<std::uint32_t>(eyeIndex),
            reflectionPreset_.sampleCount(),
            reflectionPreset_.refinementCount(),
            (enableReflections ? 1U : 0U) |
                (enablePuddleReflections ? 2U : 0U) |
                (enableFoveatedReflections ? 4U : 0U),
        };
        if (!updateReflectionConstants(
                constants, result, failedStage, 403)) {
            return false;
        }

        const std::array traceInputs{
            hdrSource,
            graph_.depthInputs[eyeIndex].srv.Get(),
            dflight.packedNormal.Get(),
            dflight.material.Get(),
        };
        if (!drawSsaoPass(
                reflectionTracePixelShader_.Get(),
                traceInputs,
                graph_.reflections.trace.rtv.Get(),
                graph_.reflections.traceWidth,
                graph_.reflections.traceHeight,
                drawSubmissions,
                expectedDrawSubmissions,
                result,
                failedStage,
                404)) {
            return false;
        }
        const std::array compositeInputs{
            hdrSource,
            graph_.reflections.trace.srv.Get(),
            graph_.depthInputs[eyeIndex].srv.Get(),
            dflight.packedNormal.Get(),
            dflight.material.Get(),
        };
        if (!drawSsaoPass(
                reflectionCompositePixelShader_.Get(),
                compositeInputs,
                graph_.reflections.composite.rtv.Get(),
                graph_.eyeWidth,
                graph_.eyeHeight,
                drawSubmissions,
                expectedDrawSubmissions,
                result,
                failedStage,
                405)) {
            return false;
        }
        hdrSource = graph_.reflections.composite.srv.Get();
        return true;
    }

    bool EffectsExecutor::renderEye(
        const std::size_t eyeIndex,
        const StereoCameraSnapshot* camera,
        const bool ssaoActive,
        const DirectionalLightSnapshot* directionalLight,
        const bool contactShadowActive,
        const DFLightCaptureSnapshot* dflight,
        const SkylightingFrameParameters& skylighting,
        const bool skylightingActive,
        const bool reflectionsActive,
        const bool enableReflections,
        const bool enablePuddleReflections,
        const bool enableStereoSsaoReuse,
        const bool enableStereoContactShadowReuse,
        const bool enableStereoSkylightingReuse,
        const bool enableFoveatedReflections,
        ID3D11ShaderResourceView*& finalSdrOutput,
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        finalSdrOutput = nullptr;
        clearPixelShaderResources();
        clearOutput();

        const auto slot = [&](const profile::EffectSlot effectSlot)
            -> EffectVariables& {
            return bindings_.effects[static_cast<std::size_t>(effectSlot)];
        };
        const auto bind = [&](ID3DX11EffectShaderResourceVariable* variable,
                              ID3D11ShaderResourceView* resource,
                              const std::uint32_t stage) noexcept {
            if (!variable) {
                return true;
            }
            result = variable->SetResource(resource);
            if (FAILED(result)) {
                failedStage = stage;
                return false;
            }
            return true;
        };

        if (graph_.depthAllocated) {
            for (auto& effect : bindings_.effects) {
                if (effect.graph.effect &&
                    !bind(
                        effect.textureDepth,
                        graph_.depthInputs[eyeIndex].srv.Get(),
                        319)) {
                    return false;
                }
            }
        }

        ID3D11ShaderResourceView* hdrSource = graph_.hdrInput.srv.Get();
        {
            auto gpuPreparation = gpuProfiler_ ?
                gpuProfiler_->scopedSpan(
                    context_.Get(),
                    GpuProfileStage::kPresetPreparation) :
                GpuFrameProfiler<32>::ScopedSpan{};
            {
                auto gpuPrePass = gpuProfiler_ ?
                    gpuProfiler_->scopedSpan(
                        context_.Get(),
                        GpuProfileStage::kPresetPrePass) :
                    GpuFrameProfiler<32>::ScopedSpan{};
                auto& prePass = slot(profile::EffectSlot::kPrePass);
                if (prePass.graph.effect) {
                    const auto* sequence = prePass.graph.selected();
                    bool inOutput{};
                    if (!sequence ||
                        !bind(prePass.textureOriginal,
                            graph_.hdrInput.srv.Get(), 320) ||
                        !executeTechniqueSequence(
                            prePass,
                            *sequence,
                            graph_.hdrInput.srv.Get(),
                            graph_.prePassOutput,
                            graph_.prePassTemp,
                            drawSubmissions,
                            expectedDrawSubmissions,
                            result,
                            failedStage,
                            320,
                            inOutput)) {
                        return false;
                    }
                    hdrSource = inOutput ?
                        graph_.prePassOutput.srv.Get() :
                        graph_.prePassTemp.srv.Get();
                }
            }

            {
                auto gpuDownsample = gpuProfiler_ ?
                    gpuProfiler_->scopedSpan(
                        context_.Get(),
                        GpuProfileStage::kPresetDownsample) :
                    GpuFrameProfiler<32>::ScopedSpan{};
                D3D11_VIEWPORT viewport{};
                viewport.Width = static_cast<float>(
                    kEffectsDownsampleSize);
                viewport.Height = static_cast<float>(
                    kEffectsDownsampleSize);
                viewport.MaxDepth = 1.0F;
                context_->RSSetViewports(1, &viewport);
                auto* downsampleOutput = graph_.downsample.rtv.Get();
                context_->OMSetRenderTargets(1, &downsampleOutput, nullptr);
                constexpr std::array<float, 4> hostBlendFactor{};
                context_->OMSetBlendState(
                    blendState_.Get(),
                    hostBlendFactor.data(),
                    0xFFFFFFFFU);
                context_->OMSetDepthStencilState(nullptr, 0);
                context_->RSSetState(rasterizerState_.Get());
                context_->VSSetShader(
                    downsampleVertexShader_.Get(), nullptr, 0);
                context_->PSSetShader(
                    downsamplePixelShader_.Get(), nullptr, 0);
                auto* sampler = linearSampler_.Get();
                context_->PSSetSamplers(0, 1, &sampler);
                context_->PSSetShaderResources(0, 1, &hdrSource);
                context_->Draw(4, 0);
                ++drawSubmissions;
                ++expectedDrawSubmissions;
                clearPixelShaderResources();
                clearOutput();
                context_->GenerateMips(graph_.downsample.chainSrv.Get());
            }

            ID3D11ShaderResourceView* bloomOutput = originalBloom_ ?
                graph_.originalBloomInputs[eyeIndex].srv.Get() : nullptr;
            {
                auto gpuBloom = gpuProfiler_ ?
                    gpuProfiler_->scopedSpan(
                        context_.Get(),
                        GpuProfileStage::kPresetBloom) :
                    GpuFrameProfiler<32>::ScopedSpan{};
                auto& bloom = slot(profile::EffectSlot::kBloom);
                if (bloom.graph.effect) {
                    const auto* sequence = bloom.graph.selected();
                    bool inOutput{};
                    if (!sequence ||
                        !bind(bloom.textureOriginal,
                            graph_.hdrInput.srv.Get(), 330) ||
                        !bind(bloom.textureDownsampled,
                            graph_.downsample.baseSrv.Get(), 330) ||
                        !executeTechniqueSequence(
                            bloom,
                            *sequence,
                            graph_.downsample.baseSrv.Get(),
                            graph_.bloomOutput,
                            graph_.bloomTemp,
                            drawSubmissions,
                            expectedDrawSubmissions,
                            result,
                            failedStage,
                            330,
                            inOutput)) {
                        return false;
                    }
                    bloomOutput = inOutput ?
                        graph_.bloomOutput.srv.Get() :
                        graph_.bloomTemp.srv.Get();
                }
            }

            ID3D11ShaderResourceView* lensOutput = nullptr;
            {
                auto gpuLens = gpuProfiler_ ?
                    gpuProfiler_->scopedSpan(
                        context_.Get(),
                        GpuProfileStage::kPresetLens) :
                    GpuFrameProfiler<32>::ScopedSpan{};
                auto& lens = slot(profile::EffectSlot::kLens);
                if (lens.graph.effect) {
                    const auto* sequence = lens.graph.selected();
                    bool inOutput{};
                    if (!sequence ||
                        !bind(lens.textureOriginal,
                            graph_.hdrInput.srv.Get(), 340) ||
                        !bind(lens.textureDownsampled,
                            graph_.downsample.baseSrv.Get(), 340) ||
                        !executeTechniqueSequence(
                            lens,
                            *sequence,
                            graph_.downsample.baseSrv.Get(),
                            graph_.lensOutput,
                            graph_.lensTemp,
                            drawSubmissions,
                            expectedDrawSubmissions,
                            result,
                            failedStage,
                            340,
                            inOutput)) {
                        return false;
                    }
                    lensOutput = inOutput ?
                        graph_.lensOutput.srv.Get() :
                        graph_.lensTemp.srv.Get();
                }
            }

            ID3D11ShaderResourceView* adaptationOutput = nullptr;
            {
                auto gpuAdaptation = gpuProfiler_ ?
                    gpuProfiler_->scopedSpan(
                        context_.Get(),
                        GpuProfileStage::kPresetAdaptation) :
                    GpuFrameProfiler<32>::ScopedSpan{};
                auto& adaptation = slot(profile::EffectSlot::kAdaptation);
                if (adaptation.graph.effect) {
                    if (!bind(adaptation.textureCurrent,
                            graph_.downsample.blurrySrv.Get(), 350) ||
                        !executeNamedTechnique(
                            adaptation,
                            "Downsample",
                            graph_.adaptationEyeCurrent[eyeIndex],
                            drawSubmissions,
                            expectedDrawSubmissions,
                            result,
                            failedStage,
                            350)) {
                        return false;
                    }
                    adaptationOutput = graph_.adaptationHistory[
                        1U - adaptationWriteIndex_].srv.Get();
                }
            }

            for (auto& effect : bindings_.effects) {
                if (!effect.graph.effect) {
                    continue;
                }
                if (!bind(effect.textureBloom, bloomOutput, 352) ||
                    !bind(effect.textureLens, lensOutput, 352) ||
                    (adaptationOutput &&
                     !bind(effect.textureAdaptation,
                         adaptationOutput, 352))) {
                    return false;
                }
            }
        }

        ID3D11ShaderResourceView* aoSignal{};
        bool ssaoFinalFilterInComposite{};
        ID3D11ShaderResourceView* contactSignal{};
        ID3D11ShaderResourceView* skylightingSignal{};
        if (ssaoActive) {
            auto gpuSsao = gpuProfiler_ ?
                gpuProfiler_->scopedSpan(
                    context_.Get(), GpuProfileStage::kSsao) :
                GpuFrameProfiler<32>::ScopedSpan{};
            if (!camera || !executeSsaoSsillEye(
                    eyeIndex,
                    *camera,
                    enableStereoSsaoReuse,
                    hdrSource,
                    aoSignal,
                    ssaoFinalFilterInComposite,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage)) {
                if (SUCCEEDED(result)) {
                    result = E_POINTER;
                    failedStage = 322;
                }
                return false;
            }
        }
        if (contactShadowActive) {
            auto gpuContact = gpuProfiler_ ?
                gpuProfiler_->scopedSpan(
                    context_.Get(), GpuProfileStage::kContactShadows) :
                GpuFrameProfiler<32>::ScopedSpan{};
            if (!camera || !directionalLight ||
                !executeContactShadowEye(
                    eyeIndex,
                    *camera,
                    *directionalLight,
                    enableStereoContactShadowReuse,
                    contactSignal,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage)) {
                if (SUCCEEDED(result)) {
                    result = E_POINTER;
                    failedStage = 381;
                }
                return false;
            }
        }
        if (skylightingActive) {
            auto gpuSkylighting = gpuProfiler_ ?
                gpuProfiler_->scopedSpan(
                    context_.Get(), GpuProfileStage::kSkylighting) :
                GpuFrameProfiler<32>::ScopedSpan{};
            if (!camera || !dflight || !executeSkylightingEye(
                    eyeIndex,
                    *camera,
                    *dflight,
                    skylighting,
                    enableStereoSkylightingReuse,
                    skylightingSignal,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage)) {
                if (SUCCEEDED(result)) {
                    result = E_POINTER;
                    failedStage = 391;
                }
                return false;
            }
        }
        if (ssaoActive || contactShadowActive || skylightingActive) {
            auto gpuComposite = gpuProfiler_ ?
                gpuProfiler_->scopedSpan(
                    context_.Get(),
                    GpuProfileStage::kLightingComposite) :
                GpuFrameProfiler<32>::ScopedSpan{};
            if (!executeLightingCompositeEye(
                    eyeIndex,
                    dflight,
                    ssaoActive,
                    ssaoFinalFilterInComposite,
                    contactShadowActive,
                    skylightingActive,
                    aoSignal,
                    contactSignal,
                    skylightingSignal,
                    hdrSource,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage)) {
                return false;
            }
        }
        if (reflectionsActive) {
            auto gpuReflections = gpuProfiler_ ?
                gpuProfiler_->scopedSpan(
                    context_.Get(), GpuProfileStage::kReflections) :
                GpuFrameProfiler<32>::ScopedSpan{};
            if (!camera || !dflight ||
                !executeReflectionEye(
                    eyeIndex,
                    *camera,
                    *dflight,
                    enableReflections,
                    enablePuddleReflections,
                    enableFoveatedReflections,
                    hdrSource,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage)) {
                if (SUCCEEDED(result)) {
                    result = E_POINTER;
                    failedStage = 402;
                }
                return false;
            }
        }

        auto gpuMain = gpuProfiler_ ?
            gpuProfiler_->scopedSpan(
                context_.Get(), GpuProfileStage::kPresetMain) :
            GpuFrameProfiler<32>::ScopedSpan{};
        auto& main = slot(profile::EffectSlot::kEffect);
        auto& eyeSdr = graph_.sdr[
            graph_.directAtlasCommit ? eyeIndex : 0U];
        const auto* mainSequence = originalPostProcessing_ ?
            main.graph.find("ORIGINALPOSTPROCESS") : main.graph.selected();
        bool mainInOutput{};
        if (!mainSequence ||
            !bind(main.textureOriginal,
                graph_.hdrInput.srv.Get(), 360) ||
            !executeTechniqueSequence(
                main,
                *mainSequence,
                hdrSource,
                eyeSdr[0],
                eyeSdr[1],
                drawSubmissions,
                expectedDrawSubmissions,
                result,
                failedStage,
                360,
                mainInOutput)) {
            return false;
        }
        auto* finalSdrTexture = mainInOutput ? &eyeSdr[0] : &eyeSdr[1];

        auto& post = slot(profile::EffectSlot::kPostPass);
        if (post.graph.effect) {
            auto* postOutput = mainInOutput ? &eyeSdr[1] : &eyeSdr[0];
            const auto* postSequence = post.graph.selected();
            bool postInOutput{};
            if (!postSequence ||
                !bind(post.textureOriginal,
                    finalSdrTexture->srv.Get(), 370) ||
                !executeTechniqueSequence(
                    post,
                    *postSequence,
                    finalSdrTexture->srv.Get(),
                    *postOutput,
                    *finalSdrTexture,
                    drawSubmissions,
                    expectedDrawSubmissions,
                    result,
                    failedStage,
                    370,
                    postInOutput)) {
                return false;
            }
            finalSdrTexture = postInOutput ?
                postOutput : finalSdrTexture;
        }
        finalSdrOutput = finalSdrTexture->srv.Get();
        // Fallout ENB effect techniques emit display-encoded LDR and the
        // post-pass intentionally sharpens in that domain. The native-control
        // capture proves FO4VR's R11 HDR destination instead expects the
        // corresponding linear value, so convert only at the host boundary.
        if (!graph_.directAtlasCommit) {
            if (!drawGameTargetTransfer(
                    finalSdrOutput,
                    graph_.finalOutputs[eyeIndex].rtv.Get(),
                    graph_.eyeWidth,
                    graph_.eyeHeight,
                    0,
                    drawSubmissions,
                    result,
                    failedStage)) {
                return false;
            }
            ++expectedDrawSubmissions;
        }
        return true;
    }

    bool EffectsExecutor::finalizeCustomAdaptation(
        std::uint32_t& drawSubmissions,
        std::uint32_t& expectedDrawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        auto& adaptation = bindings_.effects[static_cast<std::size_t>(
            profile::EffectSlot::kAdaptation)];
        if (!adaptation.graph.effect || !adaptationAveragePixelShader_ ||
            !graph_.adaptationCurrent.rtv ||
            !graph_.adaptationEyeCurrent[0].srv ||
            !graph_.adaptationEyeCurrent[1].srv) {
            result = E_POINTER;
            failedStage = 353;
            return false;
        }

        clearPixelShaderResources();
        clearOutput();
        D3D11_VIEWPORT viewport{};
        viewport.Width = 16.0F;
        viewport.Height = 16.0F;
        viewport.MaxDepth = 1.0F;
        context_->RSSetViewports(1, &viewport);
        auto* output = graph_.adaptationCurrent.rtv.Get();
        context_->OMSetRenderTargets(1, &output, nullptr);
        constexpr std::array<float, 4> hostBlendFactor{};
        context_->OMSetBlendState(
            blendState_.Get(),
            hostBlendFactor.data(),
            0xFFFFFFFFU);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->RSSetState(rasterizerState_.Get());
        context_->VSSetShader(downsampleVertexShader_.Get(), nullptr, 0);
        context_->PSSetShader(
            adaptationAveragePixelShader_.Get(),
            nullptr,
            0);
        const std::array inputs{
            graph_.adaptationEyeCurrent[0].srv.Get(),
            graph_.adaptationEyeCurrent[1].srv.Get(),
        };
        context_->PSSetShaderResources(
            0,
            static_cast<UINT>(inputs.size()),
            inputs.data());
        context_->Draw(4, 0);
        ++drawSubmissions;
        ++expectedDrawSubmissions;
        clearPixelShaderResources();
        clearOutput();

        const auto writeIndex = adaptationWriteIndex_;
        const auto readIndex = 1U - writeIndex;
        if (adaptation.textureCurrent) {
            result = adaptation.textureCurrent->SetResource(
                graph_.adaptationCurrent.srv.Get());
            if (FAILED(result)) {
                failedStage = 354;
                return false;
            }
        }
        if (adaptation.texturePrevious) {
            result = adaptation.texturePrevious->SetResource(
                graph_.adaptationHistory[readIndex].srv.Get());
            if (FAILED(result)) {
                failedStage = 354;
                return false;
            }
        }
        if (!executeNamedTechnique(
                adaptation,
                "Draw",
                graph_.adaptationHistory[writeIndex],
                drawSubmissions,
                expectedDrawSubmissions,
                result,
                failedStage,
                354)) {
            return false;
        }
        adaptationWriteIndex_ = readIndex;
        return true;
    }

    bool EffectsExecutor::drawColorFilter(
        ID3D11ShaderResourceView* input,
        ID3D11RenderTargetView* output,
        const std::size_t eyeIndex,
        const std::uint32_t width,
        const std::uint32_t height,
        HRESULT& result) noexcept
    {
        if (!input || !output || eyeIndex >= kEffectsEyeCount ||
            width == 0 || height == 0 || !rGameLutPixelShader_ ||
            !colorFilterAtlasConstantsBuffer_) {
            result = E_POINTER;
            return false;
        }

        clearPixelShaderResources();
        clearOutput();
        D3D11_VIEWPORT viewport{};
        viewport.TopLeftX = static_cast<float>(eyeIndex * width);
        viewport.Width = static_cast<float>(width);
        viewport.Height = static_cast<float>(height);
        viewport.MaxDepth = 1.0F;
        context_->RSSetViewports(1, &viewport);
        context_->OMSetRenderTargets(1, &output, nullptr);
        constexpr std::array<float, 4> blendFactor{};
        context_->OMSetBlendState(
            blendState_.Get(),
            blendFactor.data(),
            0xFFFFFFFFU);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->RSSetState(rasterizerState_.Get());
        context_->VSSetShader(downsampleVertexShader_.Get(), nullptr, 0);
        context_->PSSetShader(rGameLutPixelShader_.Get(), nullptr, 0);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        result = context_->Map(
            colorFilterAtlasConstantsBuffer_.Get(),
            0,
            D3D11_MAP_WRITE_DISCARD,
            0,
            &mapped);
        if (FAILED(result) || !mapped.pData) {
            clearOutput();
            return false;
        }
        ColorFilterAtlasConstants constants{};
        constants.uvScaleBias = {
            0.5F,
            1.0F,
            eyeIndex == 0 ? 0.0F : 0.5F,
            0.0F,
        };
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        context_->Unmap(colorFilterAtlasConstantsBuffer_.Get(), 0);
        auto* constantsBuffer = colorFilterAtlasConstantsBuffer_.Get();
        context_->PSSetConstantBuffers(0, 1, &constantsBuffer);
        auto* sampler = linearSampler_.Get();
        context_->PSSetSamplers(0, 1, &sampler);
        context_->PSSetShaderResources(0, 1, &input);
        context_->Draw(4, 0);
        clearPixelShaderResources();
        clearOutput();
        result = S_OK;
        return true;
    }

    bool EffectsExecutor::drawGameTargetTransfer(
        ID3D11ShaderResourceView* input,
        ID3D11RenderTargetView* output,
        const std::uint32_t width,
        const std::uint32_t height,
        const std::uint32_t outputOffsetX,
        std::uint32_t& drawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (!input || !output || width == 0 || height == 0 ||
            !gameTargetTransferPixelShader_) {
            result = E_POINTER;
            failedStage = 281;
            return false;
        }

        clearPixelShaderResources();
        clearOutput();
        D3D11_VIEWPORT viewport{};
        viewport.TopLeftX = static_cast<float>(outputOffsetX);
        viewport.Width = static_cast<float>(width);
        viewport.Height = static_cast<float>(height);
        viewport.MaxDepth = 1.0F;
        context_->RSSetViewports(1, &viewport);
        context_->OMSetRenderTargets(1, &output, nullptr);
        constexpr std::array<float, 4> hostBlendFactor{};
        context_->OMSetBlendState(
            blendState_.Get(),
            hostBlendFactor.data(),
            0xFFFFFFFFU);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->RSSetState(rasterizerState_.Get());
        context_->VSSetShader(downsampleVertexShader_.Get(), nullptr, 0);
        context_->PSSetShader(
            gameTargetTransferPixelShader_.Get(),
            nullptr,
            0);
        auto* sampler = linearSampler_.Get();
        context_->PSSetSamplers(0, 1, &sampler);
        context_->PSSetShaderResources(0, 1, &input);
        context_->Draw(4, 0);
        ++drawSubmissions;
        clearPixelShaderResources();
        clearOutput();
        result = S_OK;
        failedStage = 0;
        return true;
    }

    bool EffectsExecutor::drawTechnique(
        const std::span<ID3DX11EffectPass* const> passes,
        ID3DX11EffectVariable* screenSize,
        ID3D11RenderTargetView* output,
        const std::uint32_t width,
        const std::uint32_t height,
        std::uint32_t& drawSubmissions,
        HRESULT& result,
        std::uint32_t& failedStage,
        const std::uint32_t stage) noexcept
    {
        if (passes.empty() || !output || width == 0 || height == 0) {
            result = E_POINTER;
            failedStage = stage;
            return false;
        }

        const auto widthFloat = static_cast<float>(width);
        const auto heightFloat = static_cast<float>(height);
        const std::array screen{
            widthFloat,
            1.0F / widthFloat,
            widthFloat / heightFloat,
            heightFloat / widthFloat,
        };
        if (screenSize) {
            result = screenSize->SetRawValue(
                screen.data(),
                0,
                sizeof(screen));
            if (FAILED(result)) {
                failedStage = stage;
                return false;
            }
        }

        clearPixelShaderResources();
        clearOutput();
        D3D11_VIEWPORT viewport{};
        viewport.Width = widthFloat;
        viewport.Height = heightFloat;
        viewport.MaxDepth = 1.0F;
        context_->RSSetViewports(1, &viewport);
        context_->OMSetRenderTargets(1, &output, nullptr);
        for (auto* pass : passes) {
            if (!pass) {
                result = E_INVALIDARG;
                failedStage = stage;
                return false;
            }
            result = pass->Apply(0, context_.Get());
            if (FAILED(result)) {
                failedStage = stage;
                return false;
            }
            context_->Draw(4, 0);
            ++drawSubmissions;
        }
        return true;
    }

    void EffectsExecutor::clearPixelShaderResources() noexcept
    {
        constexpr std::array<ID3D11ShaderResourceView*,
            D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT>
            nullResources{};
        context_->PSSetShaderResources(
            0,
            static_cast<UINT>(nullResources.size()),
            nullResources.data());
    }

    void EffectsExecutor::clearOutput() noexcept
    {
        ID3D11RenderTargetView* nullOutput = nullptr;
        context_->OMSetRenderTargets(1, &nullOutput, nullptr);
    }
}
