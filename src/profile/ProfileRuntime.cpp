#include "PCH.h"

#include "profile/ProfileRuntime.h"

#include "control/RuntimeControl.h"
#include "profile/Effects11FrameBridge.h"
#include "profile/FalloutParameterBridge.h"
#include "profile/WorldStateBridge.h"
#include "profile/WorldStateProbe.h"
#include "renderer/HdrParameterProbe.h"
#include "renderer/RenderTargetProbe.h"
#include "renderer/SceneDepthProvider.h"
#include "renderer/EffectsHelperShaders.h"
#include "renderer/R11G11B10.h"
#include "renderer/StereoLayout.h"
#include "renderer/StereoCamera.h"
#include "support/Logger.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cmath>
#include <fstream>
#include <new>

namespace effects_10_5::profile
{
    namespace
    {
        constexpr std::uint64_t kGpuRetryMask = 0x3FF;

        class ScopedSceneDepthFrame final
        {
        public:
            explicit ScopedSceneDepthFrame(
                renderer::SceneDepthProvider& provider) noexcept :
                provider_(provider)
            {}

            ~ScopedSceneDepthFrame() noexcept
            {
                provider_.advanceFrame();
            }

            ScopedSceneDepthFrame(const ScopedSceneDepthFrame&) = delete;
            ScopedSceneDepthFrame& operator=(
                const ScopedSceneDepthFrame&) = delete;

        private:
            renderer::SceneDepthProvider& provider_;
        };

        [[nodiscard]] std::filesystem::path resolveProfileRoot(
            std::string& diagnostic) noexcept
        {
            diagnostic.clear();
            try {
                std::array<wchar_t, 32768> path{};
                const auto length = GetModuleFileNameW(
                    nullptr,
                    path.data(),
                    static_cast<DWORD>(path.size()));
                if (length == 0 || length >= path.size()) {
                    diagnostic =
                        "could not read the Fallout 4 VR executable path";
                    return {};
                }
                return discoverEffects11PresetRoot(
                    std::filesystem::path(path.data()).parent_path(),
                    diagnostic);
            } catch (const std::exception& error) {
                diagnostic = std::string(
                    "preset-root selection failed: ") + error.what();
                return {};
            } catch (...) {
                diagnostic = "unknown preset-root selection failure";
                return {};
            }
        }

        [[nodiscard]] bool readText(
            const std::filesystem::path& path,
            std::string& text) noexcept
        {
            try {
                std::ifstream stream(
                    path,
                    std::ios::binary | std::ios::ate);
                if (!stream.is_open()) {
                    return false;
                }
                const auto length = stream.tellg();
                if (length < 0) {
                    return false;
                }
                text.assign(static_cast<std::size_t>(length), '\0');
                stream.seekg(0, std::ios::beg);
                return stream.read(text.data(), length).good();
            } catch (...) {
                return false;
            }
        }

        class RootedInclude final : public ID3DInclude
        {
        public:
            explicit RootedInclude(std::filesystem::path root) :
                root_(std::move(root))
            {}

            HRESULT __stdcall Open(
                D3D_INCLUDE_TYPE,
                LPCSTR fileName,
                LPCVOID,
                LPCVOID* data,
                UINT* byteCount) override
            {
                try {
                    if (!fileName || !data || !byteCount) {
                        return E_INVALIDARG;
                    }
                    std::string text;
                    if (!readText(root_ / fileName, text)) {
                        auto normalized = std::filesystem::path(fileName)
                                              .generic_string();
                        std::ranges::transform(
                            normalized,
                            normalized.begin(),
                            [](const unsigned char character) {
                                return static_cast<char>(
                                    std::tolower(character));
                            });
                        if (normalized != "include/blendmodes.fxh") {
                            return E_FAIL;
                        }
                        text =
                            "#ifndef EFFECTS_10_5_BLENDMODES_FXH\n"
                            "#define EFFECTS_10_5_BLENDMODES_FXH\n"
                            "// Compatibility for Fallout 4 ENB presets "
                            "that include but do not use blend helpers.\n"
                            "#endif\n";
                        blendModesCompatibilityUsed_ = true;
                    }
                    if (text.size() > MAXUINT) {
                        return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
                    }
                    auto* buffer =
                        new (std::nothrow) char[text.size()];
                    if (!buffer) {
                        return E_OUTOFMEMORY;
                    }
                    std::memcpy(buffer, text.data(), text.size());
                    *data = buffer;
                    *byteCount = static_cast<UINT>(text.size());
                    return S_OK;
                } catch (const std::bad_alloc&) {
                    return E_OUTOFMEMORY;
                } catch (...) {
                    return E_FAIL;
                }
            }

            [[nodiscard]] bool blendModesCompatibilityUsed()
                const noexcept
            {
                return blendModesCompatibilityUsed_;
            }

            HRESULT __stdcall Close(LPCVOID data) override
            {
                delete[] static_cast<const char*>(data);
                return S_OK;
            }

        private:
            std::filesystem::path root_;
            bool blendModesCompatibilityUsed_{};
        };

        class ComApartment final
        {
        public:
            ~ComApartment() noexcept { CoUninitialize(); }

            ComApartment() = default;
            ComApartment(const ComApartment&) = delete;
            ComApartment& operator=(const ComApartment&) = delete;
        };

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

        [[nodiscard]] ID3DX11EffectShaderResourceVariable*
            findShaderResourceVariable(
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

        [[nodiscard]] std::string normalizedExtension(
            const std::filesystem::path& path)
        {
            auto extension = path.extension().string();
            std::ranges::transform(
                extension,
                extension.begin(),
                [](const unsigned char character) {
                    return static_cast<char>(std::tolower(character));
                });
            return extension;
        }

        [[nodiscard]] bool isPresetTexture(
            const std::filesystem::path& path)
        {
            const auto extension = normalizedExtension(path);
            return extension == ".dds" || extension == ".tga" ||
                extension == ".png" || extension == ".bmp" ||
                extension == ".jpg" || extension == ".jpeg" ||
                extension == ".tif" || extension == ".tiff";
        }

        [[nodiscard]] HRESULT loadPresetTexture(
            const std::filesystem::path& path,
            DirectX::ScratchImage& image) noexcept
        {
            const auto extension = normalizedExtension(path);
            if (extension == ".dds") {
                return DirectX::LoadFromDDSFile(
                    path.c_str(),
                    DirectX::DDS_FLAGS_NONE,
                    nullptr,
                    image);
            }
            if (extension == ".tga") {
                return DirectX::LoadFromTGAFile(
                    path.c_str(),
                    nullptr,
                    image);
            }
            return DirectX::LoadFromWICFile(
                path.c_str(),
                DirectX::WIC_FLAGS_NONE,
                nullptr,
                image);
        }

        [[nodiscard]] bool isAdaptedLightDescription(
            const D3D11_TEXTURE2D_DESC& texture,
            const D3D11_SHADER_RESOURCE_VIEW_DESC& view) noexcept
        {
            return texture.Width == 1 && texture.Height == 1 &&
                texture.MipLevels == 1 && texture.ArraySize == 1 &&
                texture.Format == DXGI_FORMAT_R11G11B10_FLOAT &&
                texture.SampleDesc.Count == 1 &&
                (texture.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0 &&
                view.Format == DXGI_FORMAT_R11G11B10_FLOAT &&
                view.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D &&
                view.Texture2D.MostDetailedMip == 0 &&
                view.Texture2D.MipLevels == 1;
        }
    }

    ProfileRuntime& ProfileRuntime::get() noexcept
    {
        static auto* runtime = new ProfileRuntime();
        return *runtime;
    }

    bool ProfileRuntime::startCompilation() noexcept
    {
        auto expected = ProfileRuntimeState::kPending;
        if (!state_.compare_exchange_strong(
                expected,
                ProfileRuntimeState::kCompiling,
                std::memory_order_acq_rel)) {
            return expected != ProfileRuntimeState::kCpuFailed;
        }

        try {
            std::string diagnostic;
            profileRoot_ = resolveProfileRoot(diagnostic);
            if (profileRoot_.empty() ||
                !loadEffects11Preset(profileRoot_, preset_, diagnostic)) {
                publishFailure(
                    ProfileRuntimeState::kCpuFailed,
                    1,
                    HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),
                    diagnostic.empty() ?
                        "deployed preset root is unavailable" :
                        diagnostic.c_str());
                return false;
            }
            complexParallaxQuality_.store(
                preset_.complexParallax.quality,
                std::memory_order_release);
            complexParallaxConfigured_.store(
                preset_.complexParallax.enabled,
                std::memory_order_release);
            waterConfigured_.store(
                preset_.water.enabled,
                std::memory_order_release);
            waterReflectionAmount_.store(
                preset_.water.reflectionAmount,
                std::memory_order_release);
            waterReflectionBlurring_.store(
                preset_.water.reflectionBlurring,
                std::memory_order_release);
            waterReflectionFlatness_.store(
                preset_.water.reflectionFlatness,
                std::memory_order_release);
            waterFresnelMultiplier_.store(
                preset_.water.fresnelMultiplier,
                std::memory_order_release);
            logging::info(
                "Auto-discovered Effects11 preset: path='{}', activeStages={}, weatherProfiles={}.",
                profileRoot_.string(),
                preset_.activeEffectCount(),
                preset_.weatherSettings.size());
            if ((preset_.ssaoSsill.enabled ||
                 preset_.detailedShadow.enabled) &&
                !renderer::initializeStereoCameraReader()) {
                publishFailure(
                    ProfileRuntimeState::kCpuFailed,
                    3,
                    HRESULT_FROM_WIN32(ERROR_BAD_EXE_FORMAT),
                    "FO4VR stereo-camera instruction identity gate failed");
                return false;
            }
            if (preset_.detailedShadow.enabled &&
                !renderer::initializeDirectionalLightReader()) {
                publishFailure(
                    ProfileRuntimeState::kCpuFailed,
                    4,
                    HRESULT_FROM_WIN32(ERROR_BAD_EXE_FORMAT),
                    "FO4VR directional-light instruction identity gate failed");
                return false;
            }
            if (preset_.detailedShadow.enabled &&
                !preset_.detailedShadow.firstPersonModels) {
                logging::warn(
                    "[SHADOW] DetailedShadowFirstPersonModels=false is preserved, but directional contact shadows currently include every surface in the submitted FO4VR depth atlas because no verified first-person stencil contract is available.");
            }

            compilationThread_ =
                std::jthread([this]() noexcept { compilationMain(); });
            statusSerial_.fetch_add(1, std::memory_order_release);
            return true;
        } catch (const std::bad_alloc&) {
            publishFailure(
                ProfileRuntimeState::kCpuFailed,
                2,
                E_OUTOFMEMORY,
                "profile compilation worker allocation failed");
            return false;
        } catch (...) {
            publishFailure(
                ProfileRuntimeState::kCpuFailed,
                2,
                E_FAIL,
                "profile compilation worker could not start");
            return false;
        }
    }

    void ProfileRuntime::compilationMain() noexcept
    {
        const auto comResult =
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(comResult)) {
            publishFailure(
                ProfileRuntimeState::kCpuFailed,
                3,
                comResult,
                "worker COM initialization failed");
            return;
        }
        const ComApartment apartment;

        try {
            const auto& fxRoot = preset_.effectsRoot;
            RootedInclude include(fxRoot);
            std::array<D3D_SHADER_MACRO, 3> macros{};
            std::size_t macroCount{};
            if (preset_.series.boolean(
                    "COLORCORRECTION",
                    "UsePaletteTexture",
                    false)) {
                macros[macroCount++] = { "E_CC_PALETTE", "1" };
            }
            if (preset_.series.boolean(
                    "COLORCORRECTION",
                    "UseProceduralCorrection",
                    false)) {
                macros[macroCount++] = { "E_CC_PROCEDURAL", "1" };
            }
            macros[macroCount] = { nullptr, nullptr };

            for (std::size_t index = 0;
                 index < preset_.effects.size();
                 ++index) {
                const auto& effectPreset = preset_.effects[index];
                if (!effectPreset.present || !effectPreset.enabled) {
                    bytecode_[index].Reset();
                    continue;
                }
                std::string source;
                const auto& path = effectPreset.path;
                if (!readText(path, source)) {
                    publishFailure(
                        ProfileRuntimeState::kCpuFailed,
                        static_cast<std::uint32_t>(10 + index),
                        HRESULT_FROM_WIN32(ERROR_READ_FAULT),
                        kEffects11EffectFiles[index]);
                    return;
                }

                Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
                const auto pathString = path.string();
                const auto result = D3DCompile(
                    source.data(),
                    source.size(),
                    pathString.c_str(),
                    macros.data(),
                    &include,
                    nullptr,
                    "fx_5_0",
                    D3DCOMPILE_OPTIMIZATION_LEVEL3,
                    0,
                    bytecode_[index].GetAddressOf(),
                    diagnostics.GetAddressOf());
                if (FAILED(result)) {
                    std::string detail = kEffects11EffectFiles[index];
                    if (diagnostics && diagnostics->GetBufferPointer()) {
                        detail.assign(
                            static_cast<const char*>(
                                diagnostics->GetBufferPointer()),
                            diagnostics->GetBufferSize());
                    }
                    publishFailure(
                        ProfileRuntimeState::kCpuFailed,
                        static_cast<std::uint32_t>(20 + index),
                        result,
                        detail.c_str());
                    return;
                }
            }
            if (include.blendModesCompatibilityUsed()) {
                logging::info(
                    "Effects11 used the built-in empty Blendmodes.fxh "
                    "compatibility include because the preset references "
                    "the file without distributing it.");
            }

            struct HelperShaderSource final
            {
                const char* source;
                std::size_t length;
                const char* name;
                const char* target;
            };
            const auto ssaoSampleBudget = std::to_string(
                preset_.ssaoSsill.sampleCount());
            const std::array<D3D_SHADER_MACRO, 5> helperMacros{
                D3D_SHADER_MACRO{
                    "EFFECTS_10_5_SSAO_SAMPLE_BUDGET",
                    ssaoSampleBudget.c_str(),
                },
                D3D_SHADER_MACRO{
                    "EFFECTS_10_5_SSAO_SELF_INTERSECTING",
                    preset_.ssaoSsill.useSelfIntersecting ? "1" : "0",
                },
                D3D_SHADER_MACRO{
                    "EFFECTS_10_5_SSAO_INDIRECT",
                    preset_.ssaoSsill.useIndirectLighting ? "1" : "0",
                },
                D3D_SHADER_MACRO{
                    "EFFECTS_10_5_SSAO_COMPLEX",
                    preset_.ssaoSsill.useComplexAmbientOcclusion ?
                        "1" : "0",
                },
                D3D_SHADER_MACRO{ nullptr, nullptr },
            };
            const std::array helperShaders{
                HelperShaderSource{
                    renderer::kQuadVertexShaderSource,
                    sizeof(renderer::kQuadVertexShaderSource) - 1,
                    "effects_10_5QuadVS.hlsl",
                    "vs_5_0",
                },
                HelperShaderSource{
                    renderer::kDownsamplePixelShaderSource,
                    sizeof(renderer::kDownsamplePixelShaderSource) - 1,
                    "effects_10_5DownsamplePS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kDepthExtractPixelShaderSource,
                    sizeof(renderer::kDepthExtractPixelShaderSource) - 1,
                    "effects_10_5DepthExtractPS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kAdaptationAveragePixelShaderSource,
                    sizeof(renderer::kAdaptationAveragePixelShaderSource) -
                        1,
                    "effects_10_5AdaptationAveragePS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kGameTargetTransferPixelShaderSource,
                    sizeof(renderer::kGameTargetTransferPixelShaderSource) -
                        1,
                    "effects_10_5GameTargetTransferPS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kRGameLutPixelShaderSource,
                    sizeof(renderer::kRGameLutPixelShaderSource) - 1,
                    "effects_10_5RGameLutPS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kSsaoNormalDepthPixelShaderSource,
                    sizeof(renderer::kSsaoNormalDepthPixelShaderSource) - 1,
                    "effects_10_5SsaoNormalDepthPS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kSsaoEvaluatePixelShaderSource,
                    sizeof(renderer::kSsaoEvaluatePixelShaderSource) - 1,
                    "effects_10_5SsaoEvaluatePS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kSsaoFilterPixelShaderSource,
                    sizeof(renderer::kSsaoFilterPixelShaderSource) - 1,
                    "effects_10_5SsaoFilterPS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kContactShadowEvaluatePixelShaderSource,
                    sizeof(renderer::kContactShadowEvaluatePixelShaderSource) -
                        1,
                    "effects_10_5ContactShadowEvaluatePS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kSkylightingEvaluatePixelShaderSource,
                    sizeof(renderer::kSkylightingEvaluatePixelShaderSource) -
                        1,
                    "effects_10_5SkylightingEvaluatePS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kSkylightingBlurPixelShaderSource,
                    sizeof(renderer::kSkylightingBlurPixelShaderSource) - 1,
                    "effects_10_5SkylightingBlurPS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kLightingCompositePixelShaderSource,
                    sizeof(renderer::kLightingCompositePixelShaderSource) -
                        1,
                    "effects_10_5LightingCompositePS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kReflectionTracePixelShaderSource,
                    sizeof(renderer::kReflectionTracePixelShaderSource) - 1,
                    "effects_10_5ReflectionTracePS.hlsl",
                    "ps_5_0",
                },
                HelperShaderSource{
                    renderer::kReflectionCompositePixelShaderSource,
                    sizeof(renderer::kReflectionCompositePixelShaderSource) -
                        1,
                    "effects_10_5ReflectionCompositePS.hlsl",
                    "ps_5_0",
                },
            };
            for (std::size_t index = 0;
                 index < helperShaders.size();
                 ++index) {
                const auto& helper = helperShaders[index];
                Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
                const auto result = D3DCompile(
                    helper.source,
                    helper.length,
                    helper.name,
                    helperMacros.data(),
                    nullptr,
                    "main",
                    helper.target,
                    D3DCOMPILE_OPTIMIZATION_LEVEL3,
                    0,
                    helperBytecode_[index].GetAddressOf(),
                    diagnostics.GetAddressOf());
                if (FAILED(result)) {
                    std::string detail = helper.name;
                    if (diagnostics && diagnostics->GetBufferPointer()) {
                        detail.assign(
                            static_cast<const char*>(
                                diagnostics->GetBufferPointer()),
                            diagnostics->GetBufferSize());
                    }
                    publishFailure(
                        ProfileRuntimeState::kCpuFailed,
                        static_cast<std::uint32_t>(25 + index),
                        result,
                        detail.c_str());
                    return;
                }
            }

            textureAssets_.clear();
            std::error_code iteratorError;
            for (std::filesystem::recursive_directory_iterator iterator(
                     fxRoot,
                     std::filesystem::directory_options::skip_permission_denied,
                     iteratorError),
                 end;
                 iterator != end;
                 iterator.increment(iteratorError)) {
                if (iteratorError) {
                    publishFailure(
                        ProfileRuntimeState::kCpuFailed,
                        30,
                        HRESULT_FROM_WIN32(iteratorError.value()),
                        "preset texture directory traversal failed");
                    return;
                }
                if (!iterator->is_regular_file(iteratorError) ||
                    !isPresetTexture(iterator->path())) {
                    continue;
                }
                PresetTextureAsset asset;
                asset.resourceName = std::filesystem::relative(
                    iterator->path(), fxRoot, iteratorError).
                    generic_string();
                if (iteratorError || asset.resourceName.empty()) {
                    publishFailure(
                        ProfileRuntimeState::kCpuFailed,
                        31,
                        E_INVALIDARG,
                        "preset texture has no relative resource name");
                    return;
                }
                const auto textureResult = loadPresetTexture(
                    iterator->path(), asset.image);
                if (FAILED(textureResult)) {
                    publishFailure(
                        ProfileRuntimeState::kCpuFailed,
                        32,
                        textureResult,
                        asset.resourceName.c_str());
                    return;
                }
                textureAssets_.push_back(std::move(asset));
            }

            if (preset_.series.boolean(
                    "COLORCORRECTION",
                    "UsePaletteTexture",
                    false)) {
                const auto palettePath = preset_.root / "enbpalette.bmp";
                std::error_code paletteFileError;
                const auto paletteExists = std::filesystem::exists(
                    palettePath,
                    paletteFileError);
                if (paletteFileError) {
                    publishFailure(
                        ProfileRuntimeState::kCpuFailed,
                        33,
                        HRESULT_FROM_WIN32(paletteFileError.value()),
                        "failed to inspect root enbpalette.bmp");
                    return;
                }
                if (paletteExists) {
                    const auto isPaletteFile =
                        std::filesystem::is_regular_file(
                            palettePath,
                            paletteFileError);
                    if (paletteFileError || !isPaletteFile) {
                        publishFailure(
                            ProfileRuntimeState::kCpuFailed,
                            33,
                            paletteFileError ?
                                HRESULT_FROM_WIN32(
                                    paletteFileError.value()) :
                                HRESULT_FROM_WIN32(ERROR_INVALID_DATA),
                            "root enbpalette.bmp is not a regular file");
                        return;
                    }
                    PresetTextureAsset palette;
                    palette.resourceName = "enbpalette.bmp";
                    palette.palette = true;
                    const auto paletteResult = loadPresetTexture(
                        palettePath,
                        palette.image);
                    if (FAILED(paletteResult)) {
                        publishFailure(
                            ProfileRuntimeState::kCpuFailed,
                            33,
                            paletteResult,
                            "root enbpalette.bmp is unreadable");
                        return;
                    }
                    textureAssets_.push_back(std::move(palette));
                } else {
                    paletteIdentityFallback_.store(
                        true,
                        std::memory_order_relaxed);
                }
            }

            lastResult_.store(S_OK, std::memory_order_relaxed);
            state_.store(
                ProfileRuntimeState::kCpuReady,
                std::memory_order_release);
            statusSerial_.fetch_add(1, std::memory_order_release);
        } catch (const std::bad_alloc&) {
            publishFailure(
                ProfileRuntimeState::kCpuFailed,
                4,
                E_OUTOFMEMORY,
                "profile CPU preparation allocation failed");
        } catch (const std::exception& error) {
            publishFailure(
                ProfileRuntimeState::kCpuFailed,
                4,
                E_FAIL,
                error.what());
        } catch (...) {
            publishFailure(
                ProfileRuntimeState::kCpuFailed,
                4,
                E_FAIL,
                "profile CPU preparation failed");
        }
    }

    void ProfileRuntime::captureNativeInputsBeforeStock(
        const std::uint32_t destinationTarget) noexcept
    {
        if (!control::RuntimeControl::get().effectsEnabled() ||
            state_.load(std::memory_order_acquire) !=
                ProfileRuntimeState::kGpuReady ||
            !executor_.needsNativeControlCapture()) {
            return;
        }

        const auto renderThread = renderThreadId_.load(
            std::memory_order_acquire);
        if (renderThread == 0 || renderThread != GetCurrentThreadId()) {
            return;
        }

        renderer::RenderTargetResources destinationResources;
        if (!renderer::RenderTargetProbe::get().acquireTargetResources(
                destinationTarget,
                destinationResources)) {
            executor_.captureNativeDestinationBeforeStock(nullptr);
            return;
        }
        executor_.captureNativeDestinationBeforeStock(
            destinationResources.texture.Get());
    }

    ColorFilterReplacementResult ProfileRuntime::replaceColorFilter(
        ID3D11Texture2D* sourceTexture,
        ID3D11Texture2D* destinationTexture) noexcept
    {
        if (preset_.hostPolicy.useOriginalColorFilter ||
            !control::RuntimeControl::get().effectsEnabled()) {
            return ColorFilterReplacementResult::kBypassed;
        }

        colorFilterRequests_.fetch_add(1, std::memory_order_relaxed);
        const auto failToStock =
            [this](const std::uint32_t stage,
                   const HRESULT result) noexcept {
                const auto failures = colorFilterFallbacks_.fetch_add(
                    1,
                    std::memory_order_relaxed) + 1;
                lastColorFilterFailureStage_.store(
                    stage,
                    std::memory_order_relaxed);
                lastColorFilterFailureResult_.store(
                    result,
                    std::memory_order_relaxed);
                if (failures == 1 || (failures & kGpuRetryMask) == 1) {
                    statusSerial_.fetch_add(1, std::memory_order_release);
                }
                return ColorFilterReplacementResult::kFallback;
            };

        if (state_.load(std::memory_order_acquire) !=
                ProfileRuntimeState::kGpuReady ||
            !renderingReady_.load(std::memory_order_acquire)) {
            return failToStock(360, E_PENDING);
        }

        const auto currentThread = GetCurrentThreadId();
        const auto renderThread = renderThreadId_.load(
            std::memory_order_acquire);
        if (renderThread == 0 || renderThread != currentThread) {
            return failToStock(361, RPC_E_WRONG_THREAD);
        }

        if (!sourceTexture || !destinationTexture) {
            return failToStock(362, E_POINTER);
        }
        if (sourceTexture == destinationTexture) {
            return failToStock(363, E_INVALIDARG);
        }

        const auto execution = executor_.executeColorFilter(
            sourceTexture,
            destinationTexture);
        if (!execution.accepted()) {
            return failToStock(
                execution.failedStage,
                execution.result);
        }

        drawSubmissions_.fetch_add(
            execution.drawSubmissions,
            std::memory_order_relaxed);
        copySubmissions_.fetch_add(
            execution.copySubmissions,
            std::memory_order_relaxed);
        if (execution.resourcesCreated) {
            rendererResourceGenerations_.fetch_add(
                1,
                std::memory_order_relaxed);
        }
        const auto replacements = colorFilterReplacements_.fetch_add(
            1,
            std::memory_order_relaxed) + 1;
        if (replacements == 1) {
            statusSerial_.fetch_add(1, std::memory_order_release);
        }
        return ColorFilterReplacementResult::kReplaced;
    }

    void ProfileRuntime::observeFrame(
        const std::uint32_t sourceTarget,
        const std::uint32_t destinationTarget,
        void* parameterWrapper) noexcept
    {
        const auto controls = control::RuntimeControl::get().snapshot();
        if (!controls.effectsEnabled) {
            renderer::SceneDepthProvider::get().setCaptureRequired(false);
            return;
        }

        const auto state = state_.load(std::memory_order_acquire);
        if (state != ProfileRuntimeState::kCpuReady &&
            state != ProfileRuntimeState::kGpuReady) {
            return;
        }

        const auto currentThread = GetCurrentThreadId();
        auto expectedThread = 0U;
        if (!renderThreadId_.compare_exchange_strong(
                expectedThread,
                currentThread,
                std::memory_order_acq_rel) &&
            expectedThread != currentThread) {
            publishFrameFailure(100, RPC_E_WRONG_THREAD);
            return;
        }

        renderer::RenderTargetResources sourceResources;
        if (!renderer::RenderTargetProbe::get().acquireTargetResources(
                sourceTarget,
                sourceResources)) {
            publishFrameFailure(101, E_POINTER);
            return;
        }

        renderer::RenderTargetResources destinationResources;
        if (!renderer::RenderTargetProbe::get().acquireTargetResources(
                destinationTarget,
                destinationResources,
                true)) {
            publishFrameFailure(105, E_POINTER);
            return;
        }
        if (sourceResources.texture.Get() ==
            destinationResources.texture.Get()) {
            publishFrameFailure(106, E_INVALIDARG);
            return;
        }

        D3D11_TEXTURE2D_DESC sourceDescription{};
        sourceResources.texture->GetDesc(&sourceDescription);
        const auto stereo = renderer::inspectStereoLayout(
            sourceDescription);
        if (!stereo.accepted()) {
            publishFrameFailure(102, E_INVALIDARG);
            return;
        }

        Microsoft::WRL::ComPtr<ID3D11Device> sourceDevice;
        sourceResources.texture->GetDevice(sourceDevice.GetAddressOf());
        if (!sourceDevice) {
            publishFrameFailure(103, E_POINTER);
            return;
        }
        if (!ensureDeviceObjects(sourceDevice.Get())) {
            return;
        }

        auto& depthProvider = renderer::SceneDepthProvider::get();
        depthProvider.setContext(executor_.context());
        depthProvider.setCaptureRequired(
            executor_.requiresDepth(
                controls.ssaoEnabled,
                controls.detailedShadowsEnabled,
                controls.skylightingEnabled,
                controls.reflectionsEnabled,
                controls.puddleReflectionsEnabled));
        depthProvider.noteSubmittedTarget(sourceResources.texture.Get());
        const ScopedSceneDepthFrame depthFrameScope(depthProvider);
        const auto capturedDepth = depthProvider.acquire(
            sourceResources.texture.Get(),
            sourceDescription);
        renderer::EffectsDepthResource depthResource{};
        if (capturedDepth.accepted()) {
            depthResource = {
                .texture = capturedDepth.texture.Get(),
                .description = capturedDepth.description,
                .shaderResourceFormat =
                    capturedDepth.shaderResourceFormat,
                .epoch = capturedDepth.epoch,
            };
        }

        HRESULT result = S_OK;
        std::uint32_t failedStage = 0;
        if (!updateFrameInputs(
                parameterWrapper,
                sourceDevice.Get(),
                stereo.eyeWidth,
                stereo.eyeHeight,
                result,
                failedStage)) {
            publishFrameFailure(failedStage, result);
            return;
        }

        renderer::RenderTargetResources originalBloomResources;
        const auto captureNativeControl =
            executor_.needsNativeControlCapture();
        if (executor_.requiresNativeBloom() || captureNativeControl) {
            if (renderer::RenderTargetProbe::get().acquireTargetResources(
                    0x4AU,
                    originalBloomResources)) {
                if (captureNativeControl) {
                    executor_.captureNativeScratchAfterStock(
                        originalBloomResources.texture.Get());
                }
            } else if (executor_.requiresNativeBloom()) {
                publishFrameFailure(107, E_POINTER);
                return;
            } else {
                executor_.captureNativeScratchAfterStock(
                    nullptr);
            }
        }

        const renderer::EffectsNativeResources nativeResources{
            .adaptation = adaptationTexture_.Get(),
            .bloomAtlas = originalBloomResources.texture.Get(),
            .destinationView =
                destinationResources.renderTargetView.Get(),
        };
        const auto ssaoRequested =
            controls.ssaoEnabled && preset_.ssaoSsill.enabled;
        const auto contactShadowRequested =
            controls.detailedShadowsEnabled &&
            preset_.detailedShadow.enabled;
        const auto skylightingRequested =
            controls.skylightingEnabled && preset_.skylighting.enabled;
        const auto reflectionRequested =
            (controls.reflectionsEnabled && preset_.reflections.enabled) ||
            (controls.puddleReflectionsEnabled &&
                preset_.reflections.puddlesEnabled);
        const auto camera =
            ssaoRequested || contactShadowRequested || reflectionRequested ?
            renderer::captureStereoCameraSnapshot(capturedDepth.epoch) :
            renderer::StereoCameraSnapshot{};
        const auto directionalLight = contactShadowRequested ?
            renderer::captureDirectionalLightSnapshot(capturedDepth.epoch) :
            renderer::DirectionalLightSnapshot{};
        const auto dflight = skylightingRequested || reflectionRequested ?
            renderer::DFLightCapture::get().snapshot() :
            renderer::DFLightCaptureSnapshot{};
        skylightingCaptureStage_.store(
            static_cast<std::uint32_t>(dflight.stage),
            std::memory_order_relaxed);
        skylightingCaptureId_.store(
            dflight.captureId,
            std::memory_order_relaxed);
        reflectionCaptureStage_.store(
            static_cast<std::uint32_t>(dflight.stage),
            std::memory_order_relaxed);
        reflectionCaptureId_.store(
            dflight.captureId,
            std::memory_order_relaxed);
        ssaoCameraStage_.store(
            static_cast<std::uint32_t>(camera.stage),
            std::memory_order_relaxed);
        ssaoDepthFormat_.store(
            static_cast<std::uint32_t>(capturedDepth.shaderResourceFormat),
            std::memory_order_relaxed);
        contactShadowLightStage_.store(
            static_cast<std::uint32_t>(directionalLight.stage),
            std::memory_order_relaxed);
        contactShadowCascadeAgreement_.store(
            directionalLight.cascadeAgreement,
            std::memory_order_relaxed);
        const renderer::EffectsExecutionOptions executionOptions{
            .depth = executor_.requiresDepth(
                controls.ssaoEnabled,
                controls.detailedShadowsEnabled,
                controls.skylightingEnabled,
                controls.reflectionsEnabled,
                controls.puddleReflectionsEnabled) ?
                &depthResource : nullptr,
            .camera = ssaoRequested || contactShadowRequested ||
                    reflectionRequested ?
                &camera : nullptr,
            .directionalLight = contactShadowRequested ?
                &directionalLight : nullptr,
            .dflight = skylightingRequested || reflectionRequested ?
                &dflight : nullptr,
            .skylighting = skylightingFrame_,
            .enableSsao = controls.ssaoEnabled,
            .enableDetailedShadows = controls.detailedShadowsEnabled,
            .enableSkylighting = controls.skylightingEnabled,
            .enableReflections = controls.reflectionsEnabled,
            .enablePuddleReflections =
                controls.puddleReflectionsEnabled,
            .enableStereoSsaoReuse =
                controls.stereoSsaoReuseEnabled,
            .enableStereoContactShadowReuse =
                controls.stereoContactShadowReuseEnabled,
            .enableStereoSkylightingReuse =
                controls.stereoSkylightingReuseEnabled,
            .enableFoveatedReflections =
                controls.foveatedReflectionsEnabled,
        };
        const auto execution = executor_.execute(
            sourceResources.texture.Get(),
            destinationResources.texture.Get(),
            nativeResources,
            executionOptions);
        publishOutputTransferProbe(execution.outputTransferProbe);
        publishSsaoSignalProbe(execution.ssaoSignalProbe);
        if (!execution.accepted()) {
            if (execution.ssaoEnabled) {
                ssaoFailures_.fetch_add(1, std::memory_order_relaxed);
            }
            if (execution.detailedShadowsEnabled) {
                contactShadowFailures_.fetch_add(
                    1,
                    std::memory_order_relaxed);
            }
            if (execution.skylightingEnabled) {
                skylightingFailures_.fetch_add(1, std::memory_order_relaxed);
            }
            if (execution.reflectionsEnabled) {
                reflectionFailures_.fetch_add(1, std::memory_order_relaxed);
            }
            publishRenderFailure(
                execution.failedStage,
                execution.result);
            return;
        }
        if (execution.ssaoExecuted) {
            ssaoFrames_.fetch_add(1, std::memory_order_relaxed);
            ssaoEyeExecutions_.fetch_add(
                renderer::kEffectsEyeCount,
                std::memory_order_relaxed);
        } else if (execution.ssaoConfigured) {
            ssaoBypasses_.fetch_add(1, std::memory_order_relaxed);
        }
        if (execution.detailedShadowsExecuted) {
            contactShadowFrames_.fetch_add(1, std::memory_order_relaxed);
        } else if (execution.detailedShadowsConfigured) {
            contactShadowBypasses_.fetch_add(1, std::memory_order_relaxed);
        }
        if (execution.skylightingExecuted) {
            skylightingFrames_.fetch_add(1, std::memory_order_relaxed);
        } else if (execution.skylightingConfigured) {
            skylightingBypasses_.fetch_add(1, std::memory_order_relaxed);
        }
        if (execution.reflectionsExecuted) {
            reflectionFrames_.fetch_add(1, std::memory_order_relaxed);
        } else if (execution.reflectionsConfigured) {
            reflectionBypasses_.fetch_add(1, std::memory_order_relaxed);
        }

        drawSubmissions_.fetch_add(
            execution.drawSubmissions,
            std::memory_order_relaxed);
        copySubmissions_.fetch_add(
            execution.copySubmissions,
            std::memory_order_relaxed);
        if (execution.resourcesCreated) {
            rendererResourceGenerations_.fetch_add(
                1,
                std::memory_order_relaxed);
        }
        (execution.directAtlasCommit ?
                directAtlasFrames_ : fallbackCommitFrames_)
            .fetch_add(1, std::memory_order_relaxed);
        renderedFrames_.fetch_add(1, std::memory_order_relaxed);
        const auto wasRendering = renderingReady_.exchange(
            true,
            std::memory_order_acq_rel);
        failedStage_.store(0, std::memory_order_relaxed);
        lastResult_.store(S_OK, std::memory_order_relaxed);
        if (!wasRendering) {
            statusSerial_.fetch_add(1, std::memory_order_release);
        }
    }

    void ProfileRuntime::publishOutputTransferProbe(
        const renderer::OutputTransferProbeCapture& capture) noexcept
    {
        if (!capture.available ||
            outputTransferProbeState_.load(std::memory_order_acquire) != 0) {
            return;
        }

        outputTransferProbeResult_.store(
            capture.result,
            std::memory_order_relaxed);
        if (capture.succeeded()) {
            outputTransferSource_ = capture.source;
            outputTransferStock_ = capture.stock;
            outputTransferCustom_ = capture.custom;
            outputTransferOriginalGenerated_ =
                capture.originalGenerated;
            outputTransferOriginalPreStockDestination_ =
                capture.originalPreStockDestination;
            outputTransferOriginalScratch4A_ =
                capture.originalScratch4A;
            outputTransferAdaptation_ = capture.adaptation;
            outputTransferRejectedBlackCaptures_ =
                capture.rejectedBlackCaptures;
            outputTransferProbeState_.store(1, std::memory_order_release);
        } else {
            outputTransferProbeState_.store(2, std::memory_order_release);
        }
        statusSerial_.fetch_add(1, std::memory_order_release);
    }

    void ProfileRuntime::publishSsaoSignalProbe(
        const renderer::SsaoSignalProbeCapture& capture) noexcept
    {
        if (!capture.available ||
            ssaoSignalProbeState_.load(std::memory_order_acquire) != 0) {
            return;
        }

        ssaoSignalProbe_ = capture;
        ssaoSignalProbeState_.store(
            capture.succeeded() ? 1 : 2,
            std::memory_order_release);
        statusSerial_.fetch_add(1, std::memory_order_release);
    }

    bool ProfileRuntime::ensureDeviceObjects(
        ID3D11Device* device) noexcept
    {
        if (!device) {
            publishFrameFailure(104, E_POINTER);
            return false;
        }

        const auto currentState =
            state_.load(std::memory_order_acquire);
        if (currentState == ProfileRuntimeState::kGpuReady &&
            device_.Get() == device) {
            return true;
        }
        if (currentState != ProfileRuntimeState::kCpuReady &&
            currentState != ProfileRuntimeState::kGpuReady) {
            return false;
        }

        auto expected = currentState;
        if (!state_.compare_exchange_strong(
                expected,
                ProfileRuntimeState::kGpuPreparing,
                std::memory_order_acq_rel)) {
            return false;
        }

        gpuAttempts_.fetch_add(1, std::memory_order_relaxed);

        HRESULT result = S_OK;
        std::uint32_t failedStage = 0;
        if (!createDeviceObjects(device, result, failedStage)) {
            publishFailure(
                ProfileRuntimeState::kGpuFailed,
                failedStage,
                result,
                "FO4VR device rejected profile objects");
            return false;
        }

        device_ = device;
        adaptationTexture_.Reset();
        adaptationView_.Reset();
        adaptationTextureAddress_.store(0, std::memory_order_relaxed);
        adaptationViewAddress_.store(0, std::memory_order_relaxed);
        adaptationTarget_.store(0, std::memory_order_relaxed);
        adaptationResourceIndex_.store(-1, std::memory_order_relaxed);
        frameInputsReady_.store(false, std::memory_order_relaxed);
        worldStateReady_.store(false, std::memory_order_relaxed);
        renderingReady_.store(false, std::memory_order_relaxed);
        deviceAddress_.store(
            reinterpret_cast<std::uintptr_t>(device_.Get()),
            std::memory_order_relaxed);
        effectCount_.store(
            static_cast<std::uint32_t>(preset_.activeEffectCount()),
            std::memory_order_relaxed);
        textureCount_.store(
            static_cast<std::uint32_t>(customTextureViews_.size()),
            std::memory_order_relaxed);
        deviceGenerations_.fetch_add(1, std::memory_order_relaxed);
        failedStage_.store(0, std::memory_order_relaxed);
        lastResult_.store(S_OK, std::memory_order_relaxed);
        state_.store(
            ProfileRuntimeState::kGpuReady,
            std::memory_order_release);
        statusSerial_.fetch_add(1, std::memory_order_release);
        return true;
    }

    bool ProfileRuntime::updateFrameInputs(
        void* parameterWrapper,
        ID3D11Device* sourceDevice,
        const std::uint32_t eyeWidth,
        const std::uint32_t eyeHeight,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        if (!params01Variable_ || !enbParams01Variable_) {
            result = E_POINTER;
            failedStage = 110;
            return false;
        }

        const auto native =
            renderer::HdrParameterProbe::get().readCurrent(
                parameterWrapper);
        if (!native.accepted()) {
            result = E_INVALIDARG;
            failedStage = 111 +
                static_cast<std::uint32_t>(native.verdict);
            return false;
        }
        const auto mapped = buildFalloutEffectFrame(
            native.parameters,
            eyeWidth,
            eyeHeight);
        if (!mapped.accepted()) {
            result = E_INVALIDARG;
            failedStage = 120;
            return false;
        }

        const auto milliseconds = GetTickCount64();
        if (lastFrameMilliseconds_ == 0) {
            lastFrameMilliseconds_ = milliseconds;
        }
        const auto delta = milliseconds >= lastFrameMilliseconds_ ?
            milliseconds - lastFrameMilliseconds_ : 0ULL;
        lastFrameMilliseconds_ = milliseconds;
        const auto frameSampleTime = std::chrono::steady_clock::now();
        if (lastFrameSampleTime_ ==
            std::chrono::steady_clock::time_point{}) {
            lastFrameSampleTime_ = frameSampleTime;
        }
        const auto frameDeltaSeconds =
            std::chrono::duration<double>(
                frameSampleTime - lastFrameSampleTime_).count();
        lastFrameSampleTime_ = frameSampleTime;
        const auto frameGlobals = buildEffects11CommonFrame(
            mapped.frame.screenSize,
            eyeWidth,
            eyeHeight,
            milliseconds,
            delta,
            frameSequence_,
            frameDeltaSeconds,
            averageFrameSeconds_);
        if (!frameGlobals.accepted()) {
            result = E_INVALIDARG;
            failedStage = 125 +
                static_cast<std::uint32_t>(frameGlobals.verdict);
            return false;
        }
        averageFrameSeconds_ = frameGlobals.nextAverageFrameSeconds;
        ++frameSequence_;

        const auto observedWorld = readCurrentWorldState();
        if (!observedWorld.accepted()) {
            result = E_POINTER;
            failedStage = 141 +
                static_cast<std::uint32_t>(observedWorld.verdict);
            return false;
        }
        const auto world = buildEffects11WorldFrame(
            observedWorld.gameHour,
            observedWorld.interior,
            observedWorld.currentWeatherId,
            observedWorld.outgoingWeatherId,
            observedWorld.weatherBlend,
            preset_.weather(observedWorld.currentWeatherId),
            preset_.weather(observedWorld.outgoingWeatherId),
            preset_.series);
        if (!world.accepted()) {
            result = E_INVALIDARG;
            failedStage = 150 +
                static_cast<std::uint32_t>(world.verdict);
            return false;
        }
        const auto* currentWeather = preset_.weather(
            observedWorld.currentWeatherId);
        const auto* outgoingWeather = preset_.weather(
            observedWorld.outgoingWeatherId);
        skylightingFrame_ = {
            .ambientMinimum = interpolateEffects11WeatherTimeValue(
                preset_.series,
                currentWeather,
                outgoingWeather,
                observedWorld.weatherBlend,
                observedWorld.interior,
                "SKYLIGHTING",
                "AmbientMinLevel",
                world.frame.timeOfDay1,
                world.frame.timeOfDay2,
                1.0F),
            .ambientIntensity = interpolateEffects11WeatherTimeValue(
                preset_.series,
                currentWeather,
                outgoingWeather,
                observedWorld.weatherBlend,
                observedWorld.interior,
                "ENVIRONMENT",
                "AmbientLightingIntensity",
                world.frame.timeOfDay1,
                world.frame.timeOfDay2,
                1.0F),
            .skyAmbientTop = interpolateEffects11WeatherTimeValue(
                preset_.series,
                currentWeather,
                outgoingWeather,
                observedWorld.weatherBlend,
                observedWorld.interior,
                "ENVIRONMENT",
                "SkyAmbientTopIntensity",
                world.frame.timeOfDay1,
                world.frame.timeOfDay2,
                0.0F),
            .skyAmbientBottom = interpolateEffects11WeatherTimeValue(
                preset_.series,
                currentWeather,
                outgoingWeather,
                observedWorld.weatherBlend,
                observedWorld.interior,
                "ENVIRONMENT",
                "SkyAmbientBottomIntensity",
                world.frame.timeOfDay1,
                world.frame.timeOfDay2,
                0.0F),
        };

        std::uint32_t adaptedTarget = 0;
        renderer::RenderTargetResources adaptedResources;
        if (!renderer::RenderTargetProbe::get().
                acquireAdaptedLightResources(
                    adaptedTarget,
                    adaptedResources)) {
            result = E_POINTER;
            failedStage = 121;
            return false;
        }

        D3D11_TEXTURE2D_DESC adaptedDescription{};
        adaptedResources.texture->GetDesc(&adaptedDescription);
        D3D11_SHADER_RESOURCE_VIEW_DESC adaptedViewDescription{};
        adaptedResources.shaderResourceView->GetDesc(
            &adaptedViewDescription);
        if (!isAdaptedLightDescription(
                adaptedDescription,
                adaptedViewDescription)) {
            result = E_INVALIDARG;
            failedStage = 122;
            return false;
        }

        Microsoft::WRL::ComPtr<ID3D11Device> adaptedDevice;
        adaptedResources.texture->GetDevice(adaptedDevice.GetAddressOf());
        if (!adaptedDevice || adaptedDevice.Get() != sourceDevice ||
            sourceDevice != device_.Get()) {
            result = E_INVALIDARG;
            failedStage = 123;
            return false;
        }

        result = params01Variable_->SetRawValue(
            mapped.frame.params01.data(),
            0,
            sizeof(mapped.frame.params01));
        if (FAILED(result)) {
            failedStage = 124;
            return false;
        }
        for (std::size_t index = 0;
             index < screenSizeVariables_.size();
             ++index) {
            auto* screenSize = screenSizeVariables_[index];
            if (screenSize) {
                result = screenSize->SetRawValue(
                    &mapped.frame.screenSize,
                    0,
                    sizeof(mapped.frame.screenSize));
                if (FAILED(result)) {
                    failedStage =
                        static_cast<std::uint32_t>(130 + index);
                    return false;
                }
            }
            auto* sourceSize = sourceSizeVariables_[index];
            if (sourceSize) {
                result = sourceSize->SetRawValue(
                    &frameGlobals.frame.sourceSize,
                    0,
                    sizeof(frameGlobals.frame.sourceSize));
                if (FAILED(result)) {
                    failedStage =
                        static_cast<std::uint32_t>(205 + index);
                    return false;
                }
            }
            auto* dynamicScaling = dynamicScalingVariables_[index];
            if (dynamicScaling) {
                result = dynamicScaling->SetRawValue(
                    &frameGlobals.frame.dynamicScaling,
                    0,
                    sizeof(frameGlobals.frame.dynamicScaling));
                if (FAILED(result)) {
                    failedStage =
                        static_cast<std::uint32_t>(211 + index);
                    return false;
                }
            }
            auto* adaptiveQuality = adaptiveQualityVariables_[index];
            if (adaptiveQuality) {
                result = adaptiveQuality->SetRawValue(
                    &frameGlobals.frame.adaptiveQuality,
                    0,
                    sizeof(frameGlobals.frame.adaptiveQuality));
                if (FAILED(result)) {
                    failedStage =
                        static_cast<std::uint32_t>(217 + index);
                    return false;
                }
            }
        }
        result = enbParams01Variable_->SetRawValue(
            &world.frame.enbParams01,
            0,
            sizeof(world.frame.enbParams01));
        if (FAILED(result)) {
            failedStage = 135;
            return false;
        }
        for (std::size_t index = 0;
             index < nightDayFactorVariables_.size();
             ++index) {
            auto* nightDay = nightDayFactorVariables_[index];
            auto* interior = interiorFactorVariables_[index];
            auto* timeOfDay1 = timeOfDay1Variables_[index];
            auto* timeOfDay2 = timeOfDay2Variables_[index];
            if (nightDay) {
                result = nightDay->SetRawValue(
                    &world.frame.nightDayFactor,
                    0,
                    sizeof(world.frame.nightDayFactor));
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(160 + index);
                    return false;
                }
            }
            if (interior) {
                result = interior->SetRawValue(
                    &world.frame.interiorFactor,
                    0,
                    sizeof(world.frame.interiorFactor));
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(165 + index);
                    return false;
                }
            }
            if (timeOfDay1) {
                result = timeOfDay1->SetRawValue(
                    &world.frame.timeOfDay1,
                    0,
                    sizeof(world.frame.timeOfDay1));
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(171 + index);
                    return false;
                }
            }
            if (timeOfDay2) {
                result = timeOfDay2->SetRawValue(
                    &world.frame.timeOfDay2,
                    0,
                    sizeof(world.frame.timeOfDay2));
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(177 + index);
                    return false;
                }
            }
        }

        for (std::size_t index = 0;
             index < timerVariables_.size();
             ++index) {
            if (timerVariables_[index]) {
                result = timerVariables_[index]->SetRawValue(
                    &frameGlobals.frame.timer,
                    0,
                    sizeof(frameGlobals.frame.timer));
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(183 + index);
                    return false;
                }
            }
            if (weatherVariables_[index]) {
                result = weatherVariables_[index]->SetRawValue(
                    &world.frame.weather,
                    0,
                    sizeof(world.frame.weather));
                if (FAILED(result)) {
                    failedStage = static_cast<std::uint32_t>(189 + index);
                    return false;
                }
            }
        }
        if (!executor_.applyWeather(
                observedWorld.currentWeatherId,
                observedWorld.outgoingWeatherId,
                observedWorld.weatherBlend,
                observedWorld.interior,
                {
                    world.frame.timeOfDay1.x,
                    world.frame.timeOfDay1.y,
                    world.frame.timeOfDay1.z,
                    world.frame.timeOfDay1.w,
                },
                {
                    world.frame.timeOfDay2.x,
                    world.frame.timeOfDay2.y,
                    world.frame.timeOfDay2.z,
                    world.frame.timeOfDay2.w,
                },
                result,
                failedStage)) {
            return false;
        }
        if (adaptationParametersVariable_) {
            const auto forceMinMax = preset_.series.boolean(
                "ADAPTATION", "ForceMinMaxValues", false);
            const auto adaptationTime = preset_.series.floating(
                "ADAPTATION", "AdaptationTime", 1.0F);
            const EffectFloat4 adaptationParameters{
                forceMinMax ? preset_.series.floating(
                    "ADAPTATION", "AdaptationMin", 0.0F) : 0.0F,
                forceMinMax ? preset_.series.floating(
                    "ADAPTATION", "AdaptationMax", 1.0F) : 65535.0F,
                preset_.series.floating(
                    "ADAPTATION", "AdaptationSensitivity", 0.5F),
                std::clamp(
                    adaptationTime > 0.0F ?
                        frameGlobals.frame.timer.w / adaptationTime : 1.0F,
                    0.0F,
                    1.0F),
            };
            result = adaptationParametersVariable_->SetRawValue(
                &adaptationParameters,
                0,
                sizeof(adaptationParameters));
            if (FAILED(result)) {
                failedStage = 201;
                return false;
            }
        }

        const auto viewChanged =
            adaptationView_.Get() !=
            adaptedResources.shaderResourceView.Get();
        if (viewChanged) {
            const auto adaptationIndex = static_cast<std::size_t>(
                EffectSlot::kAdaptation);
            const auto customAdaptation =
                preset_.effects[adaptationIndex].present &&
                preset_.effects[adaptationIndex].enabled;
            if (!customAdaptation &&
                preset_.hostPolicy.useOriginalAdaptation) {
                for (std::size_t index = 0;
                     index < adaptationVariables_.size();
                     ++index) {
                    auto* variable = adaptationVariables_[index];
                    if (!variable) {
                        continue;
                    }
                    result = variable->SetResource(
                        adaptedResources.shaderResourceView.Get());
                    if (FAILED(result)) {
                        failedStage = static_cast<std::uint32_t>(195 + index);
                        return false;
                    }
                }
            }
            adaptationTexture_ = std::move(adaptedResources.texture);
            adaptationView_ = std::move(
                adaptedResources.shaderResourceView);
            adaptationRebinds_.fetch_add(1, std::memory_order_relaxed);
            adaptationTextureAddress_.store(
                reinterpret_cast<std::uintptr_t>(
                    adaptationTexture_.Get()),
                std::memory_order_relaxed);
            adaptationViewAddress_.store(
                reinterpret_cast<std::uintptr_t>(adaptationView_.Get()),
                std::memory_order_relaxed);
        }

        adaptationTarget_.store(
            adaptedTarget,
            std::memory_order_relaxed);
        adaptationResourceIndex_.store(
            adaptedResources.resourceIndex,
            std::memory_order_relaxed);
        eyeWidth_.store(eyeWidth, std::memory_order_relaxed);
        eyeHeight_.store(eyeHeight, std::memory_order_relaxed);
        gameHour_.store(world.frame.gameHour, std::memory_order_relaxed);
        nightDayFactor_.store(
            world.frame.nightDayFactor,
            std::memory_order_relaxed);
        const auto worldWasReady = worldStateReady_.exchange(
            true,
            std::memory_order_acq_rel);
        const auto previousInterior = interiorFactor_.exchange(
            world.frame.interiorFactor,
            std::memory_order_relaxed);
        bloomAmount_.store(
            world.frame.bloomAmount,
            std::memory_order_relaxed);
        worldStateUpdates_.fetch_add(1, std::memory_order_relaxed);
        const auto interiorChanged = worldWasReady &&
            previousInterior != world.frame.interiorFactor;
        if (interiorChanged) {
            interiorTransitions_.fetch_add(1, std::memory_order_relaxed);
        }
        frameUpdates_.fetch_add(1, std::memory_order_relaxed);
        const auto wasReady = frameInputsReady_.exchange(
            true,
            std::memory_order_release);
        failedStage_.store(0, std::memory_order_relaxed);
        lastResult_.store(S_OK, std::memory_order_relaxed);
        if (!wasReady) {
            statusSerial_.fetch_add(1, std::memory_order_release);
        } else if (interiorChanged) {
            statusSerial_.fetch_add(1, std::memory_order_release);
        }
        result = S_OK;
        failedStage = 0;
        return true;
    }

    void ProfileRuntime::publishFrameFailure(
        const std::uint32_t stage,
        const HRESULT result) noexcept
    {
        const auto failures =
            frameFailures_.fetch_add(1, std::memory_order_relaxed) + 1;
        frameInputsReady_.store(false, std::memory_order_release);
        worldStateReady_.store(false, std::memory_order_release);
        renderingReady_.store(false, std::memory_order_release);
        failedStage_.store(stage, std::memory_order_relaxed);
        lastResult_.store(result, std::memory_order_relaxed);
        lastFrameFailureStage_.store(stage, std::memory_order_relaxed);
        lastFrameFailureResult_.store(result, std::memory_order_relaxed);
        if (failures == 1 || (failures & kGpuRetryMask) == 1) {
            statusSerial_.fetch_add(1, std::memory_order_release);
        }
    }

    void ProfileRuntime::publishRenderFailure(
        const std::uint32_t stage,
        const HRESULT result) noexcept
    {
        const auto failures =
            renderFailures_.fetch_add(1, std::memory_order_relaxed) + 1;
        renderingReady_.store(false, std::memory_order_release);
        failedStage_.store(stage, std::memory_order_relaxed);
        lastResult_.store(result, std::memory_order_relaxed);
        lastRenderFailureStage_.store(stage, std::memory_order_relaxed);
        lastRenderFailureResult_.store(result, std::memory_order_relaxed);
        if (failures == 1 || (failures & kGpuRetryMask) == 1) {
            statusSerial_.fetch_add(1, std::memory_order_release);
        }
    }

    bool ProfileRuntime::createDeviceObjects(
        ID3D11Device* device,
        HRESULT& result,
        std::uint32_t& failedStage) noexcept
    {
        // Device objects are rebuilt transactionally on the verified render
        // thread for each observed device generation. All file I/O, FX
        // compilation, and image decoding completed on the CPU worker.
        std::array<Microsoft::WRL::ComPtr<ID3DX11Effect>,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newEffects{};
        for (std::size_t index = 0; index < bytecode_.size(); ++index) {
            const auto& effectPreset = preset_.effects[index];
            if (!effectPreset.present || !effectPreset.enabled) {
                if (bytecode_[index]) {
                    result = E_UNEXPECTED;
                    failedStage = static_cast<std::uint32_t>(50 + index);
                    return false;
                }
                continue;
            }
            if (!bytecode_[index]) {
                result = E_POINTER;
                failedStage = static_cast<std::uint32_t>(50 + index);
                return false;
            }
            result = D3DX11CreateEffectFromMemory(
                bytecode_[index]->GetBufferPointer(),
                bytecode_[index]->GetBufferSize(),
                0,
                device,
                newEffects[index].GetAddressOf());
            if (FAILED(result) || !newEffects[index]) {
                failedStage = static_cast<std::uint32_t>(60 + index);
                return false;
            }
        }

        std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>
            newTextureViews(textureAssets_.size());
        std::vector<renderer::Effects11TextureResource> textureResources;
        textureResources.reserve(textureAssets_.size());
        ID3D11ShaderResourceView* paletteTexture = nullptr;
        for (std::size_t index = 0; index < textureAssets_.size(); ++index) {
            const auto& asset = textureAssets_[index];
            result = DirectX::CreateShaderResourceView(
                device,
                asset.image.GetImages(),
                asset.image.GetImageCount(),
                asset.image.GetMetadata(),
                newTextureViews[index].GetAddressOf());
            if (FAILED(result) || !newTextureViews[index]) {
                failedStage = static_cast<std::uint32_t>(80 + index);
                return false;
            }
            if (asset.palette) {
                paletteTexture = newTextureViews[index].Get();
            } else {
                textureResources.push_back({
                    .resourceName = asset.resourceName,
                    .view = newTextureViews[index].Get(),
                });
            }
        }

        auto* mainEffect =
            newEffects[static_cast<std::size_t>(EffectSlot::kEffect)].Get();
        auto* newParams01Variable = findVariable(
            mainEffect,
            "Params01");
        auto* newEnbParams01Variable = findVariable(
            mainEffect,
            "ENBParams01");
        if (!newParams01Variable || !newEnbParams01Variable) {
            result = E_INVALIDARG;
            failedStage = 91;
            return false;
        }

        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newScreenSizeVariables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newSourceSizeVariables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newDynamicScalingVariables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newAdaptiveQualityVariables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newNightDayFactorVariables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newInteriorFactorVariables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newTimeOfDay1Variables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newTimeOfDay2Variables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newTimerVariables{};
        std::array<
            ID3DX11EffectVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newWeatherVariables{};
        std::array<
            ID3DX11EffectShaderResourceVariable*,
            static_cast<std::size_t>(EffectSlot::kCount)>
            newAdaptationVariables{};
        for (std::size_t index = 0;
             index < newEffects.size();
             ++index) {
            if (!newEffects[index]) {
                continue;
            }
            newScreenSizeVariables[index] = findVariable(
                newEffects[index].Get(),
                "ScreenSize");
            newSourceSizeVariables[index] = findVariable(
                newEffects[index].Get(),
                "SourceSize");
            newDynamicScalingVariables[index] = findVariable(
                newEffects[index].Get(),
                "DynamicScaling");
            newAdaptiveQualityVariables[index] = findVariable(
                newEffects[index].Get(),
                "AdaptiveQuality");
            newNightDayFactorVariables[index] = findVariable(
                newEffects[index].Get(),
                "ENightDayFactor");
            newInteriorFactorVariables[index] = findVariable(
                newEffects[index].Get(),
                "EInteriorFactor");
            newTimeOfDay1Variables[index] = findVariable(
                newEffects[index].Get(),
                "TimeOfDay1");
            newTimeOfDay2Variables[index] = findVariable(
                newEffects[index].Get(),
                "TimeOfDay2");
            newTimerVariables[index] = findVariable(
                newEffects[index].Get(),
                "Timer");
            newWeatherVariables[index] = findVariable(
                newEffects[index].Get(),
                "Weather");
            newAdaptationVariables[index] = findShaderResourceVariable(
                newEffects[index].Get(),
                "TextureAdaptation");
        }
        auto* newAdaptationParametersVariable = findVariable(
            newEffects[static_cast<std::size_t>(
                EffectSlot::kAdaptation)].Get(),
            "AdaptationParameters");

        for (std::size_t index = 0;
             index < helperBytecode_.size();
             ++index) {
            if (!helperBytecode_[index]) {
                result = E_POINTER;
                failedStage = static_cast<std::uint32_t>(98 + index);
                return false;
            }
        }
        renderer::EffectsExecutor newExecutor;
        renderer::EffectsExecutorProgram program{};
        for (std::size_t index = 0; index < newEffects.size(); ++index) {
            program.effects[index] = newEffects[index].Get();
        }
        program.preset = &preset_;
        program.customTextures = textureResources;
        program.paletteTexture = paletteTexture;
        program.quadVertexShader = helperBytecode_[static_cast<std::size_t>(
            HelperShaderSlot::kQuadVertex)].Get();
        program.downsamplePixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kDownsamplePixel)].Get();
        program.depthExtractPixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kDepthExtractPixel)].Get();
        program.adaptationAveragePixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kAdaptationAveragePixel)].Get();
        program.gameTargetTransferPixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kGameTargetTransferPixel)].Get();
        program.rGameLutPixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kRGameLutPixel)].Get();
        program.ssaoNormalDepthPixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kSsaoNormalDepthPixel)].Get();
        program.ssaoEvaluatePixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kSsaoEvaluatePixel)].Get();
        program.ssaoFilterPixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kSsaoFilterPixel)].Get();
        program.contactShadowEvaluatePixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kContactShadowEvaluatePixel)].Get();
        program.skylightingEvaluatePixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kSkylightingEvaluatePixel)].Get();
        program.skylightingBlurPixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kSkylightingBlurPixel)].Get();
        program.lightingCompositePixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kLightingCompositePixel)].Get();
        program.reflectionTracePixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kReflectionTracePixel)].Get();
        program.reflectionCompositePixelShader = helperBytecode_[
            static_cast<std::size_t>(
                HelperShaderSlot::kReflectionCompositePixel)].Get();
        if (!newExecutor.initialize(
                device,
                program,
                result,
                failedStage)) {
            return false;
        }
        for (const auto& missing :
             newExecutor.missingTextureBindings()) {
            logging::warn(
                "Effects11 preset omitted a referenced texture: slot={}, variable='{}', resource='{}'; using a null shader resource for this preset asset.",
                static_cast<std::size_t>(missing.slot),
                missing.variableName,
                missing.resourceName);
        }

        effects_ = std::move(newEffects);
        customTextureViews_ = std::move(newTextureViews);
        params01Variable_ = newParams01Variable;
        enbParams01Variable_ = newEnbParams01Variable;
        screenSizeVariables_ = newScreenSizeVariables;
        sourceSizeVariables_ = newSourceSizeVariables;
        dynamicScalingVariables_ = newDynamicScalingVariables;
        adaptiveQualityVariables_ = newAdaptiveQualityVariables;
        nightDayFactorVariables_ = newNightDayFactorVariables;
        interiorFactorVariables_ = newInteriorFactorVariables;
        timeOfDay1Variables_ = newTimeOfDay1Variables;
        timeOfDay2Variables_ = newTimeOfDay2Variables;
        timerVariables_ = newTimerVariables;
        weatherVariables_ = newWeatherVariables;
        adaptationVariables_ = newAdaptationVariables;
        adaptationParametersVariable_ = newAdaptationParametersVariable;
        executor_ = std::move(newExecutor);
        contextAddress_.store(
            reinterpret_cast<std::uintptr_t>(executor_.context()),
            std::memory_order_relaxed);
        contextStateAddress_.store(
            reinterpret_cast<std::uintptr_t>(
                executor_.isolatedContextState()),
            std::memory_order_relaxed);
        selectedFeatureLevel_.store(
            static_cast<std::uint32_t>(
                executor_.selectedFeatureLevel()),
            std::memory_order_relaxed);
        result = S_OK;
        failedStage = 0;
        return true;
    }

    void ProfileRuntime::publishFailure(
        const ProfileRuntimeState state,
        const std::uint32_t stage,
        const HRESULT result,
        const char* detail) noexcept
    {
        diagnostic_.fill('\0');
        if (detail) {
            std::snprintf(
                diagnostic_.data(),
                diagnostic_.size(),
                "%s",
                detail);
        }
        failedStage_.store(stage, std::memory_order_relaxed);
        lastResult_.store(result, std::memory_order_relaxed);
        state_.store(state, std::memory_order_release);
        statusSerial_.fetch_add(1, std::memory_order_release);
    }

    bool ProfileRuntime::complexParallaxConfigured() const noexcept
    {
        return complexParallaxConfigured_.load(std::memory_order_acquire);
    }

    std::int32_t ProfileRuntime::complexParallaxQuality() const noexcept
    {
        return complexParallaxQuality_.load(std::memory_order_acquire);
    }

    bool ProfileRuntime::waterConfigured() const noexcept
    {
        return waterConfigured_.load(std::memory_order_acquire);
    }

    float ProfileRuntime::waterReflectionAmount() const noexcept
    {
        return waterReflectionAmount_.load(std::memory_order_acquire);
    }

    float ProfileRuntime::waterReflectionBlurring() const noexcept
    {
        return waterReflectionBlurring_.load(std::memory_order_acquire);
    }

    float ProfileRuntime::waterReflectionFlatness() const noexcept
    {
        return waterReflectionFlatness_.load(std::memory_order_acquire);
    }

    float ProfileRuntime::waterFresnelMultiplier() const noexcept
    {
        return waterFresnelMultiplier_.load(std::memory_order_acquire);
    }

    ProfileRuntimeSnapshot ProfileRuntime::snapshot() const noexcept
    {
        ProfileRuntimeSnapshot result{};
        result.state = state_.load(std::memory_order_acquire);
        result.failedStage = failedStage_.load(std::memory_order_relaxed);
        result.lastResult = lastResult_.load(std::memory_order_relaxed);
        result.gpuAttempts = gpuAttempts_.load(std::memory_order_relaxed);
        result.deviceGenerations =
            deviceGenerations_.load(std::memory_order_relaxed);
        result.frameUpdates =
            frameUpdates_.load(std::memory_order_relaxed);
        result.frameFailures =
            frameFailures_.load(std::memory_order_relaxed);
        result.adaptationRebinds =
            adaptationRebinds_.load(std::memory_order_relaxed);
        result.worldStateUpdates =
            worldStateUpdates_.load(std::memory_order_relaxed);
        result.interiorTransitions =
            interiorTransitions_.load(std::memory_order_relaxed);
        result.renderedFrames =
            renderedFrames_.load(std::memory_order_relaxed);
        result.renderFailures =
            renderFailures_.load(std::memory_order_relaxed);
        result.directAtlasFrames =
            directAtlasFrames_.load(std::memory_order_relaxed);
        result.fallbackCommitFrames =
            fallbackCommitFrames_.load(std::memory_order_relaxed);
        result.colorFilterRequests =
            colorFilterRequests_.load(std::memory_order_relaxed);
        result.colorFilterReplacements =
            colorFilterReplacements_.load(std::memory_order_relaxed);
        result.colorFilterFallbacks =
            colorFilterFallbacks_.load(std::memory_order_relaxed);
        result.drawSubmissions =
            drawSubmissions_.load(std::memory_order_relaxed);
        result.copySubmissions =
            copySubmissions_.load(std::memory_order_relaxed);
        result.rendererResourceGenerations =
            rendererResourceGenerations_.load(std::memory_order_relaxed);
        result.ssaoFrames = ssaoFrames_.load(std::memory_order_relaxed);
        result.ssaoEyeExecutions =
            ssaoEyeExecutions_.load(std::memory_order_relaxed);
        result.ssaoBypasses = ssaoBypasses_.load(std::memory_order_relaxed);
        result.ssaoFailures = ssaoFailures_.load(std::memory_order_relaxed);
        result.contactShadowFrames =
            contactShadowFrames_.load(std::memory_order_relaxed);
        result.contactShadowBypasses =
            contactShadowBypasses_.load(std::memory_order_relaxed);
        result.contactShadowFailures =
            contactShadowFailures_.load(std::memory_order_relaxed);
        result.skylightingFrames =
            skylightingFrames_.load(std::memory_order_relaxed);
        result.skylightingBypasses =
            skylightingBypasses_.load(std::memory_order_relaxed);
        result.skylightingFailures =
            skylightingFailures_.load(std::memory_order_relaxed);
        result.reflectionFrames =
            reflectionFrames_.load(std::memory_order_relaxed);
        result.reflectionBypasses =
            reflectionBypasses_.load(std::memory_order_relaxed);
        result.reflectionFailures =
            reflectionFailures_.load(std::memory_order_relaxed);
        result.device = deviceAddress_.load(std::memory_order_relaxed);
        result.context = contextAddress_.load(std::memory_order_relaxed);
        result.isolatedContextState =
            contextStateAddress_.load(std::memory_order_relaxed);
        result.adaptationTexture =
            adaptationTextureAddress_.load(std::memory_order_relaxed);
        result.adaptationView =
            adaptationViewAddress_.load(std::memory_order_relaxed);
        result.effectCount = effectCount_.load(std::memory_order_relaxed);
        result.textureCount = textureCount_.load(std::memory_order_relaxed);
        result.renderThreadId =
            renderThreadId_.load(std::memory_order_relaxed);
        result.eyeWidth = eyeWidth_.load(std::memory_order_relaxed);
        result.eyeHeight = eyeHeight_.load(std::memory_order_relaxed);
        result.adaptationTarget =
            adaptationTarget_.load(std::memory_order_relaxed);
        result.selectedFeatureLevel =
            selectedFeatureLevel_.load(std::memory_order_relaxed);
        result.ssaoDepthFormat =
            ssaoDepthFormat_.load(std::memory_order_relaxed);
        result.ssaoCameraStage =
            ssaoCameraStage_.load(std::memory_order_relaxed);
        result.contactShadowLightStage =
            contactShadowLightStage_.load(std::memory_order_relaxed);
        result.skylightingCaptureStage =
            skylightingCaptureStage_.load(std::memory_order_relaxed);
        result.skylightingCaptureId =
            skylightingCaptureId_.load(std::memory_order_relaxed);
        result.reflectionCaptureStage =
            reflectionCaptureStage_.load(std::memory_order_relaxed);
        result.reflectionCaptureId =
            reflectionCaptureId_.load(std::memory_order_relaxed);
        result.lastFrameFailureStage =
            lastFrameFailureStage_.load(std::memory_order_relaxed);
        result.lastFrameFailureResult =
            lastFrameFailureResult_.load(std::memory_order_relaxed);
        result.lastRenderFailureStage =
            lastRenderFailureStage_.load(std::memory_order_relaxed);
        result.lastRenderFailureResult =
            lastRenderFailureResult_.load(std::memory_order_relaxed);
        result.lastColorFilterFailureStage =
            lastColorFilterFailureStage_.load(std::memory_order_relaxed);
        result.lastColorFilterFailureResult =
            lastColorFilterFailureResult_.load(
                std::memory_order_relaxed);
        result.adaptationResourceIndex =
            adaptationResourceIndex_.load(std::memory_order_relaxed);
        result.gameHour = gameHour_.load(std::memory_order_relaxed);
        result.nightDayFactor =
            nightDayFactor_.load(std::memory_order_relaxed);
        result.interiorFactor =
            interiorFactor_.load(std::memory_order_relaxed);
        result.bloomAmount =
            bloomAmount_.load(std::memory_order_relaxed);
        result.contactShadowCascadeAgreement =
            contactShadowCascadeAgreement_.load(
                std::memory_order_relaxed);
        result.frameInputsReady =
            frameInputsReady_.load(std::memory_order_acquire);
        result.worldStateReady =
            worldStateReady_.load(std::memory_order_acquire);
        result.renderingReady =
            renderingReady_.load(std::memory_order_acquire);
        result.paletteIdentityFallback =
            paletteIdentityFallback_.load(std::memory_order_relaxed);
        result.ssaoConfigured = preset_.ssaoSsill.enabled;
        result.ssaoRuntimeEnabled =
            control::RuntimeControl::get().ssaoEnabled();
        result.contactShadowsConfigured = preset_.detailedShadow.enabled;
        result.contactShadowsRuntimeEnabled =
            control::RuntimeControl::get().detailedShadowsEnabled();
        result.skylightingConfigured = preset_.skylighting.enabled;
        result.skylightingRuntimeEnabled =
            control::RuntimeControl::get().skylightingEnabled();
        result.reflectionsConfigured = preset_.reflections.requested();
        result.reflectionsRuntimeEnabled =
            control::RuntimeControl::get().reflectionsEnabled();
        result.puddleReflectionsRuntimeEnabled =
            control::RuntimeControl::get().puddleReflectionsEnabled();
        if (ssaoSignalProbeState_.load(std::memory_order_acquire) != 0) {
            result.ssaoSignalProbe = ssaoSignalProbe_;
        }
        const auto outputTransferProbeState =
            outputTransferProbeState_.load(std::memory_order_acquire);
        result.outputTransferProbeAvailable =
            outputTransferProbeState != 0;
        result.outputTransferProbeSucceeded =
            outputTransferProbeState == 1;
        result.outputTransferProbeResult =
            outputTransferProbeResult_.load(std::memory_order_relaxed);
        if (result.outputTransferProbeSucceeded) {
            result.outputTransferSource = outputTransferSource_;
            result.outputTransferStock = outputTransferStock_;
            result.outputTransferCustom = outputTransferCustom_;
            result.outputTransferOriginalGenerated =
                outputTransferOriginalGenerated_;
            result.outputTransferOriginalPreStockDestination =
                outputTransferOriginalPreStockDestination_;
            result.outputTransferOriginalScratch4A =
                outputTransferOriginalScratch4A_;
            result.outputTransferAdaptation = outputTransferAdaptation_;
            result.outputTransferRejectedBlackCaptures =
                outputTransferRejectedBlackCaptures_;
        }
        result.diagnostic = diagnostic_;
        return result;
    }

    void ProfileRuntime::reportStatus() noexcept
    {
        const auto serial = statusSerial_.load(std::memory_order_acquire);
        const auto gpu = executor_.gpuProfileSnapshot();
        const auto reportGpu = [&]() noexcept {
            const auto stage = [&](const renderer::GpuProfileStage value)
                -> const renderer::GpuProfileStageSnapshot& {
                return gpu.stages[static_cast<std::size_t>(value)];
            };
            logging::info(
                "Effects11 GPU timings (one-in-60-frame asynchronous DONOTFLUSH averages, ms): total={:.4f}, input={:.4f}, depth={:.4f}, presetPreparation={:.4f} [prepass={:.4f}, downsample={:.4f}, bloom={:.4f}, lens={:.4f}, adaptation={:.4f}], ssao={:.4f}, contact={:.4f}, skylighting={:.4f}, lightingComposite={:.4f}, reflections={:.4f}, presetMain={:.4f}, output={:.4f}, colorFilter={:.4f}; submitted={}, resolved={}, dropped={}, disjoint={}, failures={}.",
                stage(renderer::GpuProfileStage::kEffectsTotal)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kInputTransport)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kDepthExtract)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kPresetPreparation)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kPresetPrePass)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kPresetDownsample)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kPresetBloom)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kPresetLens)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kPresetAdaptation)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kSsao)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kContactShadows)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kSkylighting)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kLightingComposite)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kReflections)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kPresetMain)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kOutputCommit)
                    .averageMilliseconds,
                stage(renderer::GpuProfileStage::kColorFilter)
                    .averageMilliseconds,
                gpu.submittedFrames,
                gpu.resolvedFrames,
                gpu.droppedFrames,
                gpu.disjointFrames,
                gpu.queryFailures);
            reportedGpuResolvedFrames_ = gpu.resolvedFrames;
        };
        if (serial == reportedSerial_) {
            if (gpu.resolvedFrames > reportedGpuResolvedFrames_) {
                reportGpu();
            }
            return;
        }

        const auto current = snapshot();
        if (current.paletteIdentityFallback &&
            !reportedPaletteIdentityFallback_) {
            logging::warn(
                "UsePaletteTexture is enabled, but the preset has no root enbpalette.bmp; Effects11 is using its identity palette.");
            reportedPaletteIdentityFallback_ = true;
        }
        if (current.state == ProfileRuntimeState::kGpuReady) {
            if (current.renderingReady) {
                logging::info(
                    "Effects11 stereo executor ready: device=0x{:X}, context=0x{:X}, contextState=0x{:X}, featureLevel=0x{:X}, deviceGenerations={}, resourceGenerations={}, thread={}, eye={}x{}, renderedFrames={}, renderFailures={}, directAtlasFrames={}, fallbackCommitFrames={}, ssaoConfigured={}, ssaoRuntimeEnabled={}, ssaoFrames={}, ssaoEyes={}, ssaoBypasses={}, ssaoFailures={}, ssaoCameraStage={}, ssaoDepthFormat={}, contactConfigured={}, contactRuntimeEnabled={}, contactFrames={}, contactBypasses={}, contactFailures={}, contactLightStage={}, contactCascadeAgreement={:.4f}, skylightingConfigured={}, skylightingRuntimeEnabled={}, skylightingFrames={}, skylightingBypasses={}, skylightingFailures={}, skylightingCaptureStage={}, skylightingCaptureId={}, colorFilterRequests={}, colorFilterReplacements={}, colorFilterFallbacks={}, lastColorFilterFailure={}/0x{:08X}, draws={}, copies={}, frameUpdates={}, frameFailures={}, lastFrameFailure={}/0x{:08X}, lastRenderFailure={}/0x{:08X}, adaptationTarget=0x{:X}, adaptationIndex={}, adaptationRebinds={}, worldUpdates={}, gameHour={:.3f}, nightDay={:.6f}, interior={:.0f}, bloom={:.3f}, interiorTransitions={}; each accepted pass completed both terminal eye images privately before committing both canonical atlas halves.",
                    current.device,
                    current.context,
                    current.isolatedContextState,
                    current.selectedFeatureLevel,
                    current.deviceGenerations,
                    current.rendererResourceGenerations,
                    current.renderThreadId,
                    current.eyeWidth,
                    current.eyeHeight,
                    current.renderedFrames,
                    current.renderFailures,
                    current.directAtlasFrames,
                    current.fallbackCommitFrames,
                    current.ssaoConfigured,
                    current.ssaoRuntimeEnabled,
                    current.ssaoFrames,
                    current.ssaoEyeExecutions,
                    current.ssaoBypasses,
                    current.ssaoFailures,
                    current.ssaoCameraStage,
                    current.ssaoDepthFormat,
                    current.contactShadowsConfigured,
                    current.contactShadowsRuntimeEnabled,
                    current.contactShadowFrames,
                    current.contactShadowBypasses,
                    current.contactShadowFailures,
                    current.contactShadowLightStage,
                    current.contactShadowCascadeAgreement,
                    current.skylightingConfigured,
                    current.skylightingRuntimeEnabled,
                    current.skylightingFrames,
                    current.skylightingBypasses,
                    current.skylightingFailures,
                    current.skylightingCaptureStage,
                    current.skylightingCaptureId,
                    current.colorFilterRequests,
                    current.colorFilterReplacements,
                    current.colorFilterFallbacks,
                    current.lastColorFilterFailureStage,
                    static_cast<std::uint32_t>(
                        current.lastColorFilterFailureResult),
                    current.drawSubmissions,
                    current.copySubmissions,
                    current.frameUpdates,
                    current.frameFailures,
                    current.lastFrameFailureStage,
                    static_cast<std::uint32_t>(
                        current.lastFrameFailureResult),
                    current.lastRenderFailureStage,
                    static_cast<std::uint32_t>(
                        current.lastRenderFailureResult),
                    current.adaptationTarget,
                    current.adaptationResourceIndex,
                    current.adaptationRebinds,
                    current.worldStateUpdates,
                    current.gameHour,
                    current.nightDayFactor,
                    current.interiorFactor,
                    current.bloomAmount,
                    current.interiorTransitions);
                logging::info(
                    "Effects11 stereo reflections: configured={}, reflectionsRuntimeEnabled={}, puddlesRuntimeEnabled={}, frames={}, bypasses={}, failures={}, captureStage={}, captureId={}; each eye ray-marches only its private depth/color surfaces and samples the matching half of the verified FO4VR material atlas.",
                    current.reflectionsConfigured,
                    current.reflectionsRuntimeEnabled,
                    current.puddleReflectionsRuntimeEnabled,
                    current.reflectionFrames,
                    current.reflectionBypasses,
                    current.reflectionFailures,
                    current.reflectionCaptureStage,
                    current.reflectionCaptureId);
                reportGpu();
            } else if (current.frameInputsReady &&
                       current.renderFailures != 0) {
                logging::warn(
                    "Effects11 frame inputs are valid, but stereo execution failed closed before the two-eye commit: stage={}, result=0x{:08X}, renderFailures={}, renderedFrames={}, lastFrameFailure={}/0x{:08X}; the stock destination for the failed frame was retained.",
                    current.failedStage,
                    static_cast<std::uint32_t>(current.lastResult),
                    current.renderFailures,
                    current.renderedFrames,
                    current.lastFrameFailureStage,
                    static_cast<std::uint32_t>(
                        current.lastFrameFailureResult));
            } else if (current.frameFailures != 0) {
                logging::warn(
                    "Effects11 current frame inputs failed closed before stereo execution: stage={}, result=0x{:08X}, failures={}, renderedFrames={}, lastRenderFailure={}/0x{:08X}; the stock destination for the failed frame was retained.",
                    current.failedStage,
                    static_cast<std::uint32_t>(current.lastResult),
                    current.frameFailures,
                    current.renderedFrames,
                    current.lastRenderFailureStage,
                    static_cast<std::uint32_t>(
                        current.lastRenderFailureResult));
            } else {
                logging::info(
                    "Effects11 runtime objects ready: device=0x{:X}, context=0x{:X}, contextState=0x{:X}, featureLevel=0x{:X}, deviceGenerations={}, effects={}, textures={}, GPU attempts={}; stereo execution awaits a verified raster HDR dispatch.",
                    current.device,
                    current.context,
                    current.isolatedContextState,
                    current.selectedFeatureLevel,
                    current.deviceGenerations,
                    current.effectCount,
                    current.textureCount,
                    current.gpuAttempts);
            }
        } else if (current.state == ProfileRuntimeState::kCpuReady) {
            if (current.failedStage != 0) {
                logging::warn(
                    "Effects11 CPU preparation is ready, but FO4VR device acquisition is pending retry: stage={}, result=0x{:08X}, GPU attempts={}; rendering remains stock.",
                    current.failedStage,
                    static_cast<std::uint32_t>(current.lastResult),
                    current.gpuAttempts);
            } else {
                logging::info(
                    "Effects11 CPU preparation ready; enabled FX11 stages, host shaders, and preset textures await the FO4VR device.");
            }
        } else if (current.state == ProfileRuntimeState::kCompiling) {
            logging::info(
                "Effects11 CPU preparation is running outside the render callback.");
        } else if (current.state == ProfileRuntimeState::kCpuFailed ||
                   current.state == ProfileRuntimeState::kGpuFailed) {
            logging::warn(
                "Effects11 runtime preparation failed: state={}, stage={}, result=0x{:08X}, detail='{}'; rendering remains stock.",
                profileRuntimeStateName(current.state),
                current.failedStage,
                static_cast<std::uint32_t>(current.lastResult),
                current.diagnostic.data());
        }
        if (current.ssaoSignalProbe.available &&
            !reportedSsaoSignalProbe_) {
            const auto& probe = current.ssaoSignalProbe;
            if (!probe.succeeded()) {
                logging::warn(
                    "SSAO signal probe failed without affecting stereo rendering: result=0x{:08X}.",
                    static_cast<std::uint32_t>(probe.result));
            } else {
                logging::info(
                    "SSAO signal probe (left-eye 8x8, EVENT/DONOTFLUSH): surfaces={}/{}, distance min/mean/max={:.6f}/{:.6f}/{:.6f}, rawVisibility={:.6f}/{:.6f}/{:.6f}, filteredVisibility={:.6f}/{:.6f}/{:.6f}, rawIndirectLuma={:.6f}/{:.6f}/{:.6f}, filteredIndirectLuma={:.6f}/{:.6f}/{:.6f}.",
                    probe.surfaceSamples,
                    probe.totalSamples,
                    probe.surfaceDistance.minimum,
                    probe.surfaceDistance.mean,
                    probe.surfaceDistance.maximum,
                    probe.rawVisibility.minimum,
                    probe.rawVisibility.mean,
                    probe.rawVisibility.maximum,
                    probe.filteredVisibility.minimum,
                    probe.filteredVisibility.mean,
                    probe.filteredVisibility.maximum,
                    probe.rawIndirectLuminance.minimum,
                    probe.rawIndirectLuminance.mean,
                    probe.rawIndirectLuminance.maximum,
                    probe.filteredIndirectLuminance.minimum,
                    probe.filteredIndirectLuminance.mean,
                    probe.filteredIndirectLuminance.maximum);
                if (probe.surfaceSamples == 0) {
                    logging::warn(
                        "SSAO signal classification: depth reconstruction produced no valid surface samples; the AO evaluator cannot generate a scene signal.");
                } else {
                    constexpr float visibilityNeutral = 0.999F;
                    constexpr float indirectNeutral = 1.0e-5F;
                    const auto rawNeutral =
                        probe.rawVisibility.minimum >= visibilityNeutral &&
                        probe.rawIndirectLuminance.maximum <=
                            indirectNeutral;
                    const auto filteredNeutral =
                        probe.filteredVisibility.minimum >=
                            visibilityNeutral &&
                        probe.filteredIndirectLuminance.maximum <=
                            indirectNeutral;
                    if (rawNeutral) {
                        logging::warn(
                            "SSAO signal classification: valid surfaces reached the evaluator, but its raw AO/IL output is neutral; sampling and horizon evaluation are the attenuation point.");
                    } else if (filteredNeutral) {
                        logging::warn(
                            "SSAO signal classification: the evaluator generated AO/IL, but filtering neutralized it before composition.");
                    } else {
                        logging::info(
                            "SSAO signal classification: non-neutral filtered AO/IL reached HDR composition; any remaining visual attenuation is downstream of the filter.");
                    }
                }
            }
            reportedSsaoSignalProbe_ = true;
        }
        if (current.outputTransferProbeAvailable &&
            !reportedOutputTransferProbe_) {
            if (!current.outputTransferProbeSucceeded) {
                logging::warn(
                    "Output transfer probe failed without affecting stereo rendering: result=0x{:08X}.",
                    static_cast<std::uint32_t>(
                        current.outputTransferProbeResult));
            } else {
                renderer::LinearRgb sourceMean{};
                renderer::LinearRgb stockMean{};
                constexpr std::size_t controlCount = 4;
                std::array<renderer::LinearRgb, controlCount> controlMeans{};
                std::array<double, controlCount> directSquaredErrors{};
                std::array<double, controlCount> pow22SquaredErrors{};
                std::uint32_t channelCount = 0;
                for (std::size_t index = 0;
                     index < renderer::kOutputTransferProbeSampleCount;
                     ++index) {
                    const auto source = renderer::decodeR11G11B10(
                        current.outputTransferSource[index]);
                    const auto stock = renderer::decodeR11G11B10(
                        current.outputTransferStock[index]);
                    const auto custom = renderer::decodeR11G11B10(
                        current.outputTransferCustom[index]);
                    const auto originalGenerated =
                        renderer::decodeR11G11B10(
                            current.outputTransferOriginalGenerated[index]);
                    const auto originalPreStockDestination =
                        renderer::decodeR11G11B10(
                            current.
                                outputTransferOriginalPreStockDestination[
                                    index]);
                    const auto originalScratch4A =
                        renderer::decodeR11G11B10(
                            current.outputTransferOriginalScratch4A[index]);
                    const std::array controls{
                        custom,
                        originalGenerated,
                        originalPreStockDestination,
                        originalScratch4A,
                    };
                    sourceMean.red += source.red;
                    sourceMean.green += source.green;
                    sourceMean.blue += source.blue;
                    stockMean.red += stock.red;
                    stockMean.green += stock.green;
                    stockMean.blue += stock.blue;
                    for (std::size_t control = 0;
                         control < controls.size();
                         ++control) {
                        controlMeans[control].red += controls[control].red;
                        controlMeans[control].green +=
                            controls[control].green;
                        controlMeans[control].blue += controls[control].blue;
                    }

                    const std::array stockChannels{
                        stock.red,
                        stock.green,
                        stock.blue,
                    };
                    for (std::size_t channel = 0;
                         channel < stockChannels.size();
                         ++channel) {
                        if (!std::isfinite(stockChannels[channel])) {
                            continue;
                        }
                        bool finite = true;
                        std::array<double, controlCount> values{};
                        for (std::size_t control = 0;
                             control < controls.size();
                             ++control) {
                            const std::array channels{
                                controls[control].red,
                                controls[control].green,
                                controls[control].blue,
                            };
                            values[control] = channels[channel];
                            finite = finite &&
                                std::isfinite(values[control]);
                        }
                        if (!finite) {
                            continue;
                        }
                        for (std::size_t control = 0;
                             control < controls.size();
                             ++control) {
                            const auto directDifference =
                                values[control] - stockChannels[channel];
                            const auto pow22Difference = std::pow(
                                std::max(values[control], 0.0),
                                2.2) - stockChannels[channel];
                            directSquaredErrors[control] +=
                                directDifference * directDifference;
                            pow22SquaredErrors[control] +=
                                pow22Difference * pow22Difference;
                        }
                        ++channelCount;
                    }
                }
                constexpr auto sampleCount = static_cast<float>(
                    renderer::kOutputTransferProbeSampleCount);
                sourceMean.red /= sampleCount;
                sourceMean.green /= sampleCount;
                sourceMean.blue /= sampleCount;
                stockMean.red /= sampleCount;
                stockMean.green /= sampleCount;
                stockMean.blue /= sampleCount;
                std::array<double, controlCount> directRmse{};
                std::array<double, controlCount> pow22Rmse{};
                for (std::size_t control = 0;
                     control < controlMeans.size();
                     ++control) {
                    controlMeans[control].red /= sampleCount;
                    controlMeans[control].green /= sampleCount;
                    controlMeans[control].blue /= sampleCount;
                    if (channelCount != 0) {
                        directRmse[control] = std::sqrt(
                            directSquaredErrors[control] / channelCount);
                        pow22Rmse[control] = std::sqrt(
                            pow22SquaredErrors[control] / channelCount);
                    }
                }
                const auto center =
                    renderer::kOutputTransferProbeSampleCount / 2;
                const auto centerSource = renderer::decodeR11G11B10(
                    current.outputTransferSource[center]);
                const auto centerStock = renderer::decodeR11G11B10(
                    current.outputTransferStock[center]);
                const auto centerCustom = renderer::decodeR11G11B10(
                    current.outputTransferCustom[center]);
                const auto centerOriginalGenerated =
                    renderer::decodeR11G11B10(
                        current.outputTransferOriginalGenerated[center]);
                const auto centerOriginalPreStockDestination =
                    renderer::decodeR11G11B10(
                        current.outputTransferOriginalPreStockDestination[
                            center]);
                const auto centerOriginalScratch4A =
                    renderer::decodeR11G11B10(
                        current.outputTransferOriginalScratch4A[center]);
                const auto adaptation = renderer::decodeR11G11B10(
                    current.outputTransferAdaptation);
                logging::info(
                    "Output transfer probe (left-eye 3x3, EVENT/DONOTFLUSH, rejectedStartupBlack={}): sourceMean=({:.6f},{:.6f},{:.6f}) luma={:.6f}; stockMean=({:.6f},{:.6f},{:.6f}) luma={:.6f}; customMean=({:.6f},{:.6f},{:.6f}) luma={:.6f}.",
                    current.outputTransferRejectedBlackCaptures,
                    sourceMean.red,
                    sourceMean.green,
                    sourceMean.blue,
                    renderer::linearLuminance(sourceMean),
                    stockMean.red,
                    stockMean.green,
                    stockMean.blue,
                    renderer::linearLuminance(stockMean),
                    controlMeans[0].red,
                    controlMeans[0].green,
                    controlMeans[0].blue,
                    renderer::linearLuminance(controlMeans[0]));
                logging::info(
                    "Vanilla control means: generatedBloom=({:.6f},{:.6f},{:.6f}) luma={:.6f}; preStockDestination=({:.6f},{:.6f},{:.6f}) luma={:.6f}; scratch4A=({:.6f},{:.6f},{:.6f}) luma={:.6f}.",
                    controlMeans[1].red,
                    controlMeans[1].green,
                    controlMeans[1].blue,
                    renderer::linearLuminance(controlMeans[1]),
                    controlMeans[2].red,
                    controlMeans[2].green,
                    controlMeans[2].blue,
                    renderer::linearLuminance(controlMeans[2]),
                    controlMeans[3].red,
                    controlMeans[3].green,
                    controlMeans[3].blue,
                    renderer::linearLuminance(controlMeans[3]));
                logging::info(
                    "Output transfer RMSE direct/pow2.2 versus stock: custom={:.6f}/{:.6f}; generatedBloomVanilla={:.6f}/{:.6f}; preStockDestinationVanilla={:.6f}/{:.6f}; scratch4AVanilla={:.6f}/{:.6f}; adaptation=({:.9f},{:.9f},{:.9f}).",
                    directRmse[0],
                    pow22Rmse[0],
                    directRmse[1],
                    pow22Rmse[1],
                    directRmse[2],
                    pow22Rmse[2],
                    directRmse[3],
                    pow22Rmse[3],
                    adaptation.red,
                    adaptation.green,
                    adaptation.blue);
                logging::info(
                    "Output transfer centers: source=({:.6f},{:.6f},{:.6f}), stock=({:.6f},{:.6f},{:.6f}), custom=({:.6f},{:.6f},{:.6f}), generatedBloomVanilla=({:.6f},{:.6f},{:.6f}), preStockDestinationVanilla=({:.6f},{:.6f},{:.6f}), scratch4AVanilla=({:.6f},{:.6f},{:.6f}).",
                    centerSource.red,
                    centerSource.green,
                    centerSource.blue,
                    centerStock.red,
                    centerStock.green,
                    centerStock.blue,
                    centerCustom.red,
                    centerCustom.green,
                    centerCustom.blue,
                    centerOriginalGenerated.red,
                    centerOriginalGenerated.green,
                    centerOriginalGenerated.blue,
                    centerOriginalPreStockDestination.red,
                    centerOriginalPreStockDestination.green,
                    centerOriginalPreStockDestination.blue,
                    centerOriginalScratch4A.red,
                    centerOriginalScratch4A.green,
                    centerOriginalScratch4A.blue);
            }
            reportedOutputTransferProbe_ = true;
        }
        reportedSerial_ = serial;
    }

    const char* profileRuntimeStateName(
        const ProfileRuntimeState state) noexcept
    {
        switch (state) {
        case ProfileRuntimeState::kPending:
            return "pending";
        case ProfileRuntimeState::kCompiling:
            return "compiling";
        case ProfileRuntimeState::kCpuReady:
            return "cpu_ready";
        case ProfileRuntimeState::kCpuFailed:
            return "cpu_failed";
        case ProfileRuntimeState::kGpuPreparing:
            return "gpu_preparing";
        case ProfileRuntimeState::kGpuReady:
            return "gpu_ready";
        case ProfileRuntimeState::kGpuFailed:
            return "gpu_failed";
        default:
            return "unknown";
        }
    }
}
