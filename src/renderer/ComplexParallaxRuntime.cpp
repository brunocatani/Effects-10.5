#include "PCH.h"

#include "renderer/ComplexParallaxRuntime.h"

#include "control/RuntimeControl.h"
#include "profile/ProfileRuntime.h"
#include "support/Logger.h"

#include "ComplexParallaxLandscapeBaseQuality0.h"
#include "ComplexParallaxLandscapeBaseQuality1.h"
#include "ComplexParallaxLandscapeBaseQuality2.h"
#include "ComplexParallaxLandscapeInstancedLodQuality0.h"
#include "ComplexParallaxLandscapeInstancedLodQuality1.h"
#include "ComplexParallaxLandscapeInstancedLodQuality2.h"
#include "ComplexParallaxLandscapeLodQuality0.h"
#include "ComplexParallaxLandscapeLodQuality1.h"
#include "ComplexParallaxLandscapeLodQuality2.h"
#include "ComplexParallaxMeshQuality0.h"
#include "ComplexParallaxMeshQuality1.h"
#include "ComplexParallaxMeshQuality2.h"
#include "ComplexParallaxMeshVertexColorQuality0.h"
#include "ComplexParallaxMeshVertexColorQuality1.h"
#include "ComplexParallaxMeshVertexColorQuality2.h"

namespace effects_10_5::renderer
{
    namespace
    {
        constexpr GUID kComplexParallaxShaderTag{
            0xD36F7534,
            0x188A,
            0x42DA,
            { 0x91, 0x53, 0xF1, 0xB7, 0x42, 0x92, 0xC0, 0x1D }
        };

        struct ReplacementBytecode final
        {
            const void* data{};
            std::size_t size{};
        };

        constexpr std::array<std::array<ReplacementBytecode,
            kComplexParallaxContractCount>, kComplexParallaxQualityCount>
            kReplacementBytecode{
                std::array{
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_base_quality_0,
                        sizeof(effects_10_5_complex_parallax_landscape_base_quality_0),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_lod_quality_0,
                        sizeof(effects_10_5_complex_parallax_landscape_lod_quality_0),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_instanced_lod_quality_0,
                        sizeof(effects_10_5_complex_parallax_landscape_instanced_lod_quality_0),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_mesh_quality_0,
                        sizeof(effects_10_5_complex_parallax_mesh_quality_0),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_mesh_vertex_color_quality_0,
                        sizeof(effects_10_5_complex_parallax_mesh_vertex_color_quality_0),
                    },
                },
                std::array{
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_base_quality_1,
                        sizeof(effects_10_5_complex_parallax_landscape_base_quality_1),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_lod_quality_1,
                        sizeof(effects_10_5_complex_parallax_landscape_lod_quality_1),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_instanced_lod_quality_1,
                        sizeof(effects_10_5_complex_parallax_landscape_instanced_lod_quality_1),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_mesh_quality_1,
                        sizeof(effects_10_5_complex_parallax_mesh_quality_1),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_mesh_vertex_color_quality_1,
                        sizeof(effects_10_5_complex_parallax_mesh_vertex_color_quality_1),
                    },
                },
                std::array{
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_base_quality_2,
                        sizeof(effects_10_5_complex_parallax_landscape_base_quality_2),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_lod_quality_2,
                        sizeof(effects_10_5_complex_parallax_landscape_lod_quality_2),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_landscape_instanced_lod_quality_2,
                        sizeof(effects_10_5_complex_parallax_landscape_instanced_lod_quality_2),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_mesh_quality_2,
                        sizeof(effects_10_5_complex_parallax_mesh_quality_2),
                    },
                    ReplacementBytecode{
                        effects_10_5_complex_parallax_mesh_vertex_color_quality_2,
                        sizeof(effects_10_5_complex_parallax_mesh_vertex_color_quality_2),
                    },
                },
            };
    }

    ScopedComplexParallaxDraw::ScopedComplexParallaxDraw(
        ComplexParallaxGpuProfiler::ScopedSpan span) noexcept :
        gpuSpan_(std::move(span))
    {}

    ScopedComplexParallaxDraw::ScopedComplexParallaxDraw(
        ScopedComplexParallaxDraw&& other) noexcept :
        gpuSpan_(std::move(other.gpuSpan_))
    {}

    ComplexParallaxRuntime& ComplexParallaxRuntime::get() noexcept
    {
        static auto* runtime = new ComplexParallaxRuntime();
        return *runtime;
    }

    bool ComplexParallaxRuntime::replacementsRequested() const noexcept
    {
        const auto& control = control::RuntimeControl::get();
        return control.effectsEnabled() &&
            control.complexParallaxEnabled();
    }

    void ComplexParallaxRuntime::resetDeviceResources(
        ID3D11Device* device) noexcept
    {
        gpuFrame_.reset();
        flushDrawTelemetry();
        for (auto& qualityViews : replacementShaderViews_) {
            for (auto& view : qualityViews) {
                view.store(nullptr, std::memory_order_release);
            }
        }
        replacementShaders_ = {};
        gpuProfiler_.reset();
        device_ = device;
        resourcesPrepared_ = false;
        requestedShader_.Reset();
        actualShader_ = nullptr;
        activeQuality_ = -1;
        requestedContract_.store(-1, std::memory_order_release);
        replacementActuallyBound_.store(false, std::memory_order_release);
    }

    void ComplexParallaxRuntime::prepareDeviceResources(
        ID3D11Device* device,
        const CreatePixelShaderFunction createPixelShader) noexcept
    {
        if (!device || !createPixelShader) {
            return;
        }
        std::scoped_lock lock(resourceMutex_);
        if (device_.Get() != device) {
            resetDeviceResources(device);
        }
        if (resourcesPrepared_) {
            return;
        }
        resourcesPrepared_ = true;
        static_cast<void>(gpuProfiler_.initialize(device));

        for (std::size_t quality = 0;
             quality < replacementShaders_.size();
             ++quality) {
            for (std::size_t contract = 0;
                 contract < replacementShaders_[quality].size();
                 ++contract) {
                const auto& bytecode =
                    kReplacementBytecode[quality][contract];
                if (FAILED(createPixelShader(
                        device,
                        bytecode.data,
                        bytecode.size,
                        nullptr,
                        replacementShaders_[quality][contract]
                            .GetAddressOf()))) {
                    replacementFailures_.fetch_add(
                        1,
                        std::memory_order_relaxed);
                    continue;
                }
                replacementShaderViews_[quality][contract].store(
                    replacementShaders_[quality][contract].Get(),
                    std::memory_order_release);
                replacementCreations_.fetch_add(
                    1,
                    std::memory_order_relaxed);
            }
        }
        statusSerial_.fetch_add(1, std::memory_order_relaxed);
    }

    std::int32_t ComplexParallaxRuntime::observeShaderCreated(
        ID3D11Device* device,
        const void* bytecode,
        const std::size_t bytecodeLength,
        ID3D11PixelShader* originalShader,
        const CreatePixelShaderFunction createPixelShader) noexcept
    {
        if (!device || !bytecode || !bytecodeLength || !originalShader) {
            return -1;
        }
        ComplexParallaxContract contract{};
        if (!matchesOriginalParallaxShader(
                std::span{
                    static_cast<const std::byte*>(bytecode),
                    bytecodeLength },
                contract)) {
            return -1;
        }

        exactShaderMatches_.fetch_add(1, std::memory_order_relaxed);
        prepareDeviceResources(device, createPixelShader);
        const auto contractIndex = static_cast<std::size_t>(contract);
        const auto allQualitiesReady = std::ranges::all_of(
            replacementShaderViews_,
            [contractIndex](const auto& qualityViews) noexcept {
                return qualityViews[contractIndex].load(
                    std::memory_order_acquire) != nullptr;
            });
        if (!allQualitiesReady) {
            replacementFailures_.fetch_add(1, std::memory_order_relaxed);
            return -1;
        }
        const auto marker = static_cast<std::uint32_t>(contractIndex + 1);
        if (FAILED(originalShader->SetPrivateData(
                kComplexParallaxShaderTag,
                sizeof(marker),
                &marker))) {
            replacementFailures_.fetch_add(1, std::memory_order_relaxed);
            return -1;
        }
        statusSerial_.fetch_add(1, std::memory_order_relaxed);
        return static_cast<std::int32_t>(contractIndex);
    }

    ID3D11PixelShader* ComplexParallaxRuntime::selectShader(
        ID3D11DeviceContext* context,
        ID3D11PixelShader* requestedShader,
        const UINT classInstanceCount,
        const std::int32_t classifiedContract) noexcept
    {
        if (!context || !requestedShader || classInstanceCount != 0) {
            if (requestedContract_.load(std::memory_order_acquire) >= 0) {
                requestedShader_.Reset();
                requestedContract_.store(-1, std::memory_order_release);
                replacementActuallyBound_.store(
                    false, std::memory_order_release);
                actualShader_ = nullptr;
                activeQuality_ = -1;
            }
            return requestedShader;
        }

        auto contract = classifiedContract;
        if (contract == kUnclassifiedParallaxContract) {
            std::uint32_t marker{};
            UINT markerSize = sizeof(marker);
            if (SUCCEEDED(requestedShader->GetPrivateData(
                    kComplexParallaxShaderTag,
                    &markerSize,
                    &marker)) &&
                markerSize == sizeof(marker) && marker != 0 &&
                marker <= kComplexParallaxContractCount) {
                contract = static_cast<std::int32_t>(marker - 1);
            } else {
                contract = -1;
            }
        }
        if (contract < 0 ||
            static_cast<std::size_t>(contract) >=
                kComplexParallaxContractCount) {
            if (requestedContract_.load(std::memory_order_acquire) >= 0) {
                requestedShader_.Reset();
                requestedContract_.store(-1, std::memory_order_release);
                replacementActuallyBound_.store(
                    false, std::memory_order_release);
                actualShader_ = nullptr;
                activeQuality_ = -1;
            }
            return requestedShader;
        }
        requestedShader_ = requestedShader;
        requestedContract_.store(contract, std::memory_order_release);
        actualShader_ = requestedShader;
        activeQuality_ = -1;
        replacementActuallyBound_.store(false, std::memory_order_release);
        if (!replacementsRequested()) {
            vanillaBinds_.fetch_add(1, std::memory_order_relaxed);
            return requestedShader;
        }
        const auto quality = std::clamp(
            profile::ProfileRuntime::get().complexParallaxQuality(),
            0,
            static_cast<std::int32_t>(kComplexParallaxQualityCount - 1));
        auto* replacement = replacementShaderViews_[
            static_cast<std::size_t>(quality)][
            static_cast<std::size_t>(contract)].load(
            std::memory_order_acquire);
        if (!replacement) {
            return requestedShader;
        }
        actualShader_ = replacement;
        activeQuality_ = quality;
        replacementActuallyBound_.store(true, std::memory_order_release);
        replacementBinds_.fetch_add(1, std::memory_order_relaxed);
        statusSerial_.fetch_add(1, std::memory_order_relaxed);
        return replacement;
    }

    ScopedComplexParallaxDraw ComplexParallaxRuntime::beginDraw(
        ID3D11DeviceContext* context,
        const SetPixelShaderFunction setPixelShader) noexcept
    {
        const auto contract = requestedContract_.load(
            std::memory_order_acquire);
        if (!context || !setPixelShader || contract < 0 ||
            static_cast<std::size_t>(contract) >=
                kComplexParallaxContractCount ||
            !requestedShader_) {
            return {};
        }

        const auto quality = std::clamp(
            profile::ProfileRuntime::get().complexParallaxQuality(),
            0,
            static_cast<std::int32_t>(kComplexParallaxQualityCount - 1));
        auto* replacement = replacementShaderViews_[
            static_cast<std::size_t>(quality)][
            static_cast<std::size_t>(contract)].load(
            std::memory_order_acquire);
        const auto active = replacementsRequested() && replacement;
        auto* desired = active ? replacement : requestedShader_.Get();
        if (actualShader_ != desired ||
            (active && activeQuality_ != quality)) {
            setPixelShader(context, desired, nullptr, 0);
            actualShader_ = desired;
            activeQuality_ = active ? quality : -1;
            replacementActuallyBound_.store(active, std::memory_order_release);
            if (active) {
                replacementBinds_.fetch_add(1, std::memory_order_relaxed);
            } else {
                vanillaBinds_.fetch_add(1, std::memory_order_relaxed);
            }
            statusSerial_.fetch_add(1, std::memory_order_relaxed);
        }
        if (!active || !replacementActuallyBound_.load(
                std::memory_order_acquire)) {
            return {};
        }

        if (!gpuFrame_) {
            gpuFrame_.emplace(&gpuProfiler_, context);
        }
        ++pendingParallaxDraws_;
        return ScopedComplexParallaxDraw(
            gpuProfiler_.scopedSpan(
                context,
                GpuProfileStage::kComplexParallax));
    }

    void ComplexParallaxRuntime::finishFrame() noexcept
    {
        gpuFrame_.reset();
        flushDrawTelemetry();
    }

    void ComplexParallaxRuntime::flushDrawTelemetry() noexcept
    {
        if (pendingParallaxDraws_ == 0) {
            return;
        }
        parallaxDraws_.fetch_add(
            pendingParallaxDraws_,
            std::memory_order_relaxed);
        pendingParallaxDraws_ = 0;
        statusSerial_.fetch_add(1, std::memory_order_relaxed);
    }

    void ComplexParallaxRuntime::suspend(
        ID3D11DeviceContext* context,
        const SetPixelShaderFunction setPixelShader) noexcept
    {
        finishFrame();
        if (context && setPixelShader && requestedShader_ &&
            replacementActuallyBound_.load(std::memory_order_acquire)) {
            auto* originalShader = requestedShader_.Get();
            setPixelShader(context, originalShader, nullptr, 0);
            vanillaBinds_.fetch_add(1, std::memory_order_relaxed);
            statusSerial_.fetch_add(1, std::memory_order_relaxed);
        }

        requestedShader_.Reset();
        actualShader_ = nullptr;
        activeQuality_ = -1;
        requestedContract_.store(-1, std::memory_order_release);
        replacementActuallyBound_.store(false, std::memory_order_release);
    }

    ComplexParallaxRuntimeSnapshot ComplexParallaxRuntime::snapshot()
        const noexcept
    {
        std::uint32_t readyContracts{};
        std::uint32_t readyVariants{};
        for (std::size_t contract = 0;
             contract < kComplexParallaxContractCount;
             ++contract) {
            bool contractReady = true;
            for (std::size_t quality = 0;
                 quality < kComplexParallaxQualityCount;
                 ++quality) {
                const auto ready = replacementShaderViews_[quality][contract]
                    .load(std::memory_order_acquire) != nullptr;
                readyVariants += ready ? 1U : 0U;
                contractReady = contractReady && ready;
            }
            readyContracts += contractReady ? 1U : 0U;
        }
        return {
            .exactShaderMatches =
                exactShaderMatches_.load(std::memory_order_relaxed),
            .replacementCreations =
                replacementCreations_.load(std::memory_order_relaxed),
            .replacementFailures =
                replacementFailures_.load(std::memory_order_relaxed),
            .replacementBinds =
                replacementBinds_.load(std::memory_order_relaxed),
            .vanillaBinds = vanillaBinds_.load(std::memory_order_relaxed),
            .parallaxDraws = parallaxDraws_.load(std::memory_order_relaxed),
            .readyContracts = readyContracts,
            .readyVariants = readyVariants,
            .gpuProfile = gpuProfiler_.snapshot(),
            .presetEnabled =
                profile::ProfileRuntime::get().complexParallaxConfigured(),
            .runtimeEnabled =
                control::RuntimeControl::get().complexParallaxEnabled(),
        };
    }

    void ComplexParallaxRuntime::reportStatus() noexcept
    {
        const auto serial = statusSerial_.load(std::memory_order_relaxed);
        if (serial == reportedSerial_) {
            return;
        }
        reportedSerial_ = serial;
        const auto current = snapshot();
        const auto parallaxStage = current.gpuProfile.stages[
            static_cast<std::size_t>(GpuProfileStage::kComplexParallax)];
        logging::info(
            "Complex parallax: presetEnabled={} (informational), runtimeEnabled={}, readyContracts={}/{}, readyVariants={}/{}, exactShaderMatches={}, replacementCreations={}, replacementFailures={}, replacementBinds={}, vanillaBinds={}, parallaxDraws={}, sampledGpuAverageMs={:.4f}, sampledGpuLatestMs={:.4f}, gpuSamples={}, gpuDropped={}.",
            current.presetEnabled,
            current.runtimeEnabled,
            current.readyContracts,
            kComplexParallaxContractCount,
            current.readyVariants,
            kComplexParallaxContractCount * kComplexParallaxQualityCount,
            current.exactShaderMatches,
            current.replacementCreations,
            current.replacementFailures,
            current.replacementBinds,
            current.vanillaBinds,
            current.parallaxDraws,
            parallaxStage.averageMilliseconds,
            parallaxStage.latestMilliseconds,
            parallaxStage.samples,
            current.gpuProfile.droppedFrames);
    }
}
