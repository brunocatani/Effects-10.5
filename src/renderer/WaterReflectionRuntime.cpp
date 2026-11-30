#include "PCH.h"

#include "renderer/WaterReflectionRuntime.h"

#include "control/RuntimeControl.h"
#include "native_visuals/SslrWorldRadiance.h"
#include "profile/ProfileRuntime.h"
#include "renderer/WaterShaderTransformer.h"
#include "support/Logger.h"

#include "WaterReflectionBlendTemplate.h"
#include "WaterReflectionFarSampleTemplate.h"
#include "WaterReflectionSampleTemplate.h"

#include <algorithm>
#include <array>
#include <span>
#include <utility>
#include <vector>

namespace effects_10_5::renderer
{
    namespace
    {
        using Microsoft::WRL::ComPtr;

        constexpr GUID kWaterSurfaceContractTag{
            0x4f3fe860,
            0xeae5,
            0x45b8,
            { 0x83, 0xa4, 0x91, 0xc3, 0x69, 0x0d, 0x82, 0x61 }
        };
        constexpr std::uint32_t kSettingsBufferSlot = 13U;
        constexpr std::uint32_t kWorldRadianceSlot = 3U;
        constexpr std::uint32_t kWorldSamplerSlot = 3U;

        struct alignas(16) WaterReflectionSettings final
        {
            float reflectionAmount{};
            float cubemapLod{};
            float fresnelMultiplier{};
            float reflectionFlatness{};
        };
        static_assert(sizeof(WaterReflectionSettings) == 16U);

        [[nodiscard]] constexpr std::size_t contractIndex(
            const WaterSurfaceContract contract) noexcept
        {
            return static_cast<std::size_t>(contract);
        }

        [[nodiscard]] WaterReflectionSettings presetSettings() noexcept
        {
            const auto& profile = profile::ProfileRuntime::get();
            return {
                .reflectionAmount = std::clamp(
                    profile.waterReflectionAmount(), 0.0F, 8.0F),
                .cubemapLod = std::clamp(
                    profile.waterReflectionBlurring() * 4.0F,
                    0.0F,
                    8.0F),
                .fresnelMultiplier = std::clamp(
                    profile.waterFresnelMultiplier(), 0.0F, 8.0F),
                .reflectionFlatness = std::clamp(
                    profile.waterReflectionFlatness(), 0.0F, 1.0F),
            };
        }

        [[nodiscard]] bool isCubeView(
            ID3D11ShaderResourceView* view) noexcept
        {
            if (!view) {
                return false;
            }
            D3D11_SHADER_RESOURCE_VIEW_DESC description{};
            view->GetDesc(&description);
            return description.ViewDimension ==
                D3D11_SRV_DIMENSION_TEXTURECUBE;
        }

        void tagWaterShader(
            ID3D11PixelShader* shader,
            const WaterSurfaceContract contract) noexcept
        {
            if (!shader || contract == WaterSurfaceContract::kNone ||
                contract == WaterSurfaceContract::kCount) {
                return;
            }
            const auto encoded = static_cast<std::uint32_t>(contract) + 1U;
            (void)shader->SetPrivateData(
                kWaterSurfaceContractTag,
                sizeof(encoded),
                &encoded);
        }

        [[nodiscard]] WaterSurfaceContract taggedWaterContract(
            ID3D11PixelShader* shader) noexcept
        {
            if (!shader) {
                return WaterSurfaceContract::kNone;
            }
            std::uint32_t encoded{};
            UINT size = sizeof(encoded);
            if (FAILED(shader->GetPrivateData(
                    kWaterSurfaceContractTag,
                    &size,
                    &encoded)) ||
                size != sizeof(encoded) || encoded == 0U ||
                encoded > kWaterSurfaceContractCount) {
                return WaterSurfaceContract::kNone;
            }
            return static_cast<WaterSurfaceContract>(encoded - 1U);
        }

    }

    ScopedWaterReflectionDraw::ScopedWaterReflectionDraw(
        ID3D11DeviceContext* context,
        ComPtr<ID3D11Buffer> previousBuffer,
        ComPtr<ID3D11ShaderResourceView> previousWorldRadiance,
        ComPtr<ID3D11SamplerState> previousWorldSampler) noexcept :
        context_(context),
        previousBuffer_(std::move(previousBuffer)),
        previousWorldRadiance_(std::move(previousWorldRadiance)),
        previousWorldSampler_(std::move(previousWorldSampler))
    {}

    ScopedWaterReflectionDraw::~ScopedWaterReflectionDraw() noexcept
    {
        if (!context_) {
            return;
        }
        auto* buffer = previousBuffer_.Get();
        auto* world = previousWorldRadiance_.Get();
        auto* worldSampler = previousWorldSampler_.Get();
        context_->PSSetConstantBuffers(kSettingsBufferSlot, 1, &buffer);
        context_->PSSetShaderResources(kWorldRadianceSlot, 1, &world);
        context_->PSSetSamplers(kWorldSamplerSlot, 1, &worldSampler);
    }

    ScopedWaterReflectionDraw::ScopedWaterReflectionDraw(
        ScopedWaterReflectionDraw&& other) noexcept :
        context_(std::exchange(other.context_, nullptr)),
        previousBuffer_(std::move(other.previousBuffer_)),
        previousWorldRadiance_(std::move(other.previousWorldRadiance_)),
        previousWorldSampler_(std::move(other.previousWorldSampler_))
    {}

    WaterReflectionRuntime& WaterReflectionRuntime::get() noexcept
    {
        static auto* runtime = new WaterReflectionRuntime();
        return *runtime;
    }

    bool WaterReflectionRuntime::replacementRequested() const noexcept
    {
        const auto& runtimeControl = control::RuntimeControl::get();
        return runtimeControl.effectsEnabled() &&
            runtimeControl.reflectionsEnabled() &&
            profile::ProfileRuntime::get().waterConfigured();
    }

    bool WaterReflectionRuntime::worldFallbackRequested() const noexcept
    {
        return replacementRequested() &&
            control::RuntimeControl::get().waterWorldReflectionsEnabled();
    }

    void WaterReflectionRuntime::resetDeviceResources(
        ID3D11Device* device) noexcept
    {
        for (std::size_t index = 0;
             index < kWaterSurfaceContractCount;
             ++index) {
            replacementShaderViews_[index].store(
                nullptr,
                std::memory_order_release);
            replacementShaders_[index].Reset();
        }
        settingsBuffer_.Reset();
        clampSampler_.Reset();
        device_ = device;
        requestedShader_.Reset();
        actualShader_ = nullptr;
        requestedContract_ = WaterSurfaceContract::kNone;
        selectionActive_.store(false, std::memory_order_release);
        replacementBound_.store(false, std::memory_order_release);
    }

    bool WaterReflectionRuntime::createDrawResources(
        ID3D11Device* device) noexcept
    {
        if (!device) {
            return false;
        }
        if (!settingsBuffer_) {
            const auto settings = presetSettings();
            D3D11_BUFFER_DESC bufferDescription{};
            bufferDescription.ByteWidth = sizeof(settings);
            bufferDescription.Usage = D3D11_USAGE_IMMUTABLE;
            bufferDescription.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            D3D11_SUBRESOURCE_DATA bufferData{};
            bufferData.pSysMem = &settings;
            if (FAILED(device->CreateBuffer(
                    &bufferDescription,
                    &bufferData,
                    settingsBuffer_.ReleaseAndGetAddressOf()))) {
                return false;
            }
        }
        if (!clampSampler_) {
            D3D11_SAMPLER_DESC description{};
            description.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            description.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
            description.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
            description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            description.MaxAnisotropy = 1;
            description.ComparisonFunc = D3D11_COMPARISON_NEVER;
            description.MinLOD = 0.0F;
            description.MaxLOD = D3D11_FLOAT32_MAX;
            if (FAILED(device->CreateSamplerState(
                    &description,
                    clampSampler_.ReleaseAndGetAddressOf()))) {
                return false;
            }
        }
        return true;
    }

    void WaterReflectionRuntime::observeShaderCreated(
        ID3D11Device* device,
        const void* bytecode,
        const std::size_t bytecodeLength,
        ID3D11PixelShader* originalShader,
        HRESULT(STDMETHODCALLTYPE* const createPixelShader)(
            ID3D11Device*,
            const void*,
            SIZE_T,
            ID3D11ClassLinkage*,
            ID3D11PixelShader**)) noexcept
    {
        if (!device || !bytecode || bytecodeLength == 0 || !originalShader ||
            !createPixelShader) {
            return;
        }

        const auto original = std::span{
            static_cast<const std::byte*>(bytecode),
            bytecodeLength };
        WaterShaderTransformFailure transformFailure{};
        std::vector<std::byte> transformed;
        auto contract = WaterSurfaceContract::kClose;
        auto transformedOk = transformWaterReflectionShader(
            original,
            std::as_bytes(std::span{
                effects_10_5_water_reflection_sample_template }),
            std::as_bytes(std::span{
                effects_10_5_water_reflection_blend_template }),
            transformed,
            transformFailure);
        if (!transformedOk && transformFailure ==
                WaterShaderTransformFailure::kInvalidOriginalIdentity) {
            contract = WaterSurfaceContract::kFar;
            transformedOk = transformFarWaterReflectionShader(
                original,
                std::as_bytes(std::span{
                    effects_10_5_far_water_reflection_sample_template }),
                std::as_bytes(std::span{
                    effects_10_5_water_reflection_blend_template }),
                transformed,
                transformFailure);
        }
        if (!transformedOk) {
            if (transformFailure !=
                WaterShaderTransformFailure::kInvalidOriginalIdentity) {
                transformFailures_.fetch_add(1, std::memory_order_relaxed);
                lastTransformFailure_.store(
                    static_cast<std::uint32_t>(transformFailure),
                    std::memory_order_relaxed);
                statusSerial_.fetch_add(1, std::memory_order_relaxed);
            }
            return;
        }

        const auto index = contractIndex(contract);
        tagWaterShader(originalShader, contract);
        exactShaderMatches_[index].fetch_add(1, std::memory_order_relaxed);
        std::scoped_lock lock(resourceMutex_);
        if (device_.Get() != device) {
            resetDeviceResources(device);
        }
        if (replacementShaderViews_[index].load(
                std::memory_order_acquire)) {
            statusSerial_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        ComPtr<ID3D11PixelShader> replacement;
        if (!createDrawResources(device) ||
            FAILED(createPixelShader(
                device,
                transformed.data(),
                transformed.size(),
                nullptr,
                replacement.ReleaseAndGetAddressOf())) ||
            !replacement) {
            transformFailures_.fetch_add(1, std::memory_order_relaxed);
            lastTransformFailure_.store(
                static_cast<std::uint32_t>(
                    WaterShaderTransformFailure::kBuildFailed),
                std::memory_order_relaxed);
            statusSerial_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        tagWaterShader(replacement.Get(), contract);
        replacementShaders_[index] = replacement;
        replacementShaderViews_[index].store(
            replacement.Get(),
            std::memory_order_release);
        replacementCreations_[index].fetch_add(
            1,
            std::memory_order_relaxed);
        statusSerial_.fetch_add(1, std::memory_order_relaxed);
    }

    ID3D11PixelShader* WaterReflectionRuntime::selectShader(
        ID3D11DeviceContext* context,
        ID3D11PixelShader* requestedShader,
        const UINT classInstanceCount,
        const std::uint32_t descriptor) noexcept
    {
        (void)descriptor;
        const auto contract = taggedWaterContract(requestedShader);
        if (!context || !requestedShader || classInstanceCount != 0 ||
            contract == WaterSurfaceContract::kNone) {
            requestedShader_.Reset();
            actualShader_ = nullptr;
            requestedContract_ = WaterSurfaceContract::kNone;
            selectionActive_.store(false, std::memory_order_release);
            replacementBound_.store(false, std::memory_order_release);
            return requestedShader;
        }

        const auto index = contractIndex(contract);
        requestedShader_ = requestedShader;
        requestedContract_ = contract;
        selectionActive_.store(true, std::memory_order_release);
        auto* replacement = replacementShaderViews_[index].load(
            std::memory_order_acquire);
        const auto farWater = contract == WaterSurfaceContract::kFar;
        const auto farWorldReady = !farWater ||
            (worldFallbackRequested() &&
             native_visuals::sslrWorldRadianceReady() && isCubeView(
                native_visuals::sslrWorldRadianceView()));
        const auto active = replacementRequested() && replacement &&
            settingsBuffer_ && clampSampler_ && farWorldReady;
        actualShader_ = active ? replacement : requestedShader;
        replacementBound_.store(active, std::memory_order_release);
        if (active) {
            replacementBinds_[index].fetch_add(
                1,
                std::memory_order_relaxed);
        } else {
            vanillaBinds_.fetch_add(1, std::memory_order_relaxed);
        }
        statusSerial_.fetch_add(1, std::memory_order_relaxed);
        return actualShader_;
    }

    ScopedWaterReflectionDraw WaterReflectionRuntime::beginDraw(
        ID3D11DeviceContext* context,
        void(STDMETHODCALLTYPE* const setPixelShader)(
            ID3D11DeviceContext*,
            ID3D11PixelShader*,
            ID3D11ClassInstance* const*,
            UINT)) noexcept
    {
        if (!context || !setPixelShader || !requestedShader_ ||
            requestedContract_ == WaterSurfaceContract::kNone) {
            return {};
        }

        const auto index = contractIndex(requestedContract_);
        auto* replacement = replacementShaderViews_[index].load(
            std::memory_order_acquire);
        auto active = replacementRequested() && replacement &&
            settingsBuffer_ && clampSampler_;
        const auto farWater = requestedContract_ ==
            WaterSurfaceContract::kFar;

        const auto worldRequested = worldFallbackRequested();
        auto* worldView = worldRequested &&
                native_visuals::sslrWorldRadianceReady() ?
            native_visuals::sslrWorldRadianceView() : nullptr;
        const auto worldReady = isCubeView(worldView);
        if (worldRequested && !worldReady) {
            worldView = nullptr;
            worldResourceFallbacks_.fetch_add(
                1,
                std::memory_order_relaxed);
        }
        if (farWater && !worldReady) {
            if (worldRequested) {
                farWorldFallbacks_.fetch_add(
                    1,
                    std::memory_order_relaxed);
            }
            active = false;
        }

        auto* desired = active ? replacement : requestedShader_.Get();
        if (actualShader_ != desired ||
            replacementBound_.load(std::memory_order_acquire) != active) {
            setPixelShader(context, desired, nullptr, 0);
            actualShader_ = desired;
            replacementBound_.store(active, std::memory_order_release);
            if (active) {
                replacementBinds_[index].fetch_add(
                    1,
                    std::memory_order_relaxed);
            } else {
                vanillaBinds_.fetch_add(1, std::memory_order_relaxed);
            }
        }
        if (!active) {
            statusSerial_.fetch_add(1, std::memory_order_relaxed);
            return {};
        }

        ComPtr<ID3D11Buffer> previousBuffer;
        ComPtr<ID3D11ShaderResourceView> previousWorldRadiance;
        ComPtr<ID3D11SamplerState> previousWorldSampler;
        ID3D11Buffer* rawBuffer{};
        ID3D11ShaderResourceView* rawWorld{};
        ID3D11SamplerState* rawWorldSampler{};
        context->PSGetConstantBuffers(
            kSettingsBufferSlot,
            1,
            &rawBuffer);
        context->PSGetShaderResources(
            kWorldRadianceSlot,
            1,
            &rawWorld);
        context->PSGetSamplers(
            kWorldSamplerSlot,
            1,
            &rawWorldSampler);
        previousBuffer.Attach(rawBuffer);
        previousWorldRadiance.Attach(rawWorld);
        previousWorldSampler.Attach(rawWorldSampler);

        auto* settings = settingsBuffer_.Get();
        auto* sampler = clampSampler_.Get();
        context->PSSetConstantBuffers(
            kSettingsBufferSlot,
            1,
            &settings);
        context->PSSetShaderResources(
            kWorldRadianceSlot,
            1,
            &worldView);
        context->PSSetSamplers(
            kWorldSamplerSlot,
            1,
            &sampler);
        reflectionDraws_[index].fetch_add(1, std::memory_order_relaxed);
        statusSerial_.fetch_add(1, std::memory_order_relaxed);
        return ScopedWaterReflectionDraw(
            context,
            std::move(previousBuffer),
            std::move(previousWorldRadiance),
            std::move(previousWorldSampler));
    }

    void WaterReflectionRuntime::suspend(
        ID3D11DeviceContext* context,
        void(STDMETHODCALLTYPE* const setPixelShader)(
            ID3D11DeviceContext*,
            ID3D11PixelShader*,
            ID3D11ClassInstance* const*,
            UINT)) noexcept
    {
        if (context && setPixelShader && requestedShader_ &&
            replacementBound_.load(std::memory_order_acquire)) {
            setPixelShader(context, requestedShader_.Get(), nullptr, 0);
            vanillaBinds_.fetch_add(1, std::memory_order_relaxed);
            statusSerial_.fetch_add(1, std::memory_order_relaxed);
        }
        requestedShader_.Reset();
        actualShader_ = nullptr;
        requestedContract_ = WaterSurfaceContract::kNone;
        selectionActive_.store(false, std::memory_order_release);
        replacementBound_.store(false, std::memory_order_release);
    }

    bool WaterReflectionRuntime::selectionActive() const noexcept
    {
        return selectionActive_.load(std::memory_order_acquire);
    }

    WaterReflectionRuntimeSnapshot WaterReflectionRuntime::snapshot()
        const noexcept
    {
        WaterReflectionRuntimeSnapshot result{};
        for (std::size_t index = 0;
             index < kWaterSurfaceContractCount;
             ++index) {
            result.exactShaderMatches[index] =
                exactShaderMatches_[index].load(std::memory_order_relaxed);
            result.replacementCreations[index] =
                replacementCreations_[index].load(
                    std::memory_order_relaxed);
            result.replacementBinds[index] =
                replacementBinds_[index].load(std::memory_order_relaxed);
            result.reflectionDraws[index] =
                reflectionDraws_[index].load(std::memory_order_relaxed);
            result.replacementReady[index] =
                replacementShaderViews_[index].load(
                    std::memory_order_acquire) != nullptr;
        }
        result.transformFailures =
            transformFailures_.load(std::memory_order_relaxed);
        result.vanillaBinds = vanillaBinds_.load(std::memory_order_relaxed);
        result.farWorldFallbacks =
            farWorldFallbacks_.load(std::memory_order_relaxed);
        result.worldResourceFallbacks =
            worldResourceFallbacks_.load(std::memory_order_relaxed);
        result.lastTransformFailure =
            lastTransformFailure_.load(std::memory_order_relaxed);
        result.presetConfigured =
            profile::ProfileRuntime::get().waterConfigured();
        result.runtimeEnabled = replacementRequested();
        result.worldFallbackEnabled = worldFallbackRequested();
        return result;
    }

    void WaterReflectionRuntime::reportStatus() noexcept
    {
        const auto serial = statusSerial_.load(std::memory_order_relaxed);
        if (serial == reportedSerial_) {
            return;
        }
        reportedSerial_ = serial;
        const auto current = snapshot();
        constexpr auto closeIndex =
            contractIndex(WaterSurfaceContract::kClose);
        constexpr auto farIndex =
            contractIndex(WaterSurfaceContract::kFar);
        logging::info(
            "Water reflections: configured={}, runtimeEnabled={}, worldFallbackEnabled={}, close=[ready={},matches={},creations={},binds={},draws={}], far=[ready={},matches={},creations={},binds={},draws={},worldFallbacks={}], transformFailures={}, lastTransformFailure={}, vanillaBinds={}, worldResourceFallbacks={}, preset=[amount={:.3f},blur={:.3f},flatness={:.3f},fresnel={:.3f}].",
            current.presetConfigured,
            current.runtimeEnabled,
            current.worldFallbackEnabled,
            current.replacementReady[closeIndex],
            current.exactShaderMatches[closeIndex],
            current.replacementCreations[closeIndex],
            current.replacementBinds[closeIndex],
            current.reflectionDraws[closeIndex],
            current.replacementReady[farIndex],
            current.exactShaderMatches[farIndex],
            current.replacementCreations[farIndex],
            current.replacementBinds[farIndex],
            current.reflectionDraws[farIndex],
            current.farWorldFallbacks,
            current.transformFailures,
            current.lastTransformFailure,
            current.vanillaBinds,
            current.worldResourceFallbacks,
            profile::ProfileRuntime::get().waterReflectionAmount(),
            profile::ProfileRuntime::get().waterReflectionBlurring(),
            profile::ProfileRuntime::get().waterReflectionFlatness(),
            profile::ProfileRuntime::get().waterFresnelMultiplier());
    }
}
