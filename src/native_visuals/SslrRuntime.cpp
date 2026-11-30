#include "PCH.h"

#include "native_visuals/SslrRuntime.h"

#include "control/RuntimeControl.h"
#include "native_visuals/ReflectionCompositePatch.h"
#include "native_visuals/SslrWorldRadiance.h"
#include "support/Logger.h"

#include "NativeSslrBlurHVS.h"
#include "NativeSslrPrepassPS.h"
#include "NativeSslrRaytracePS.h"

#include <array>
#include <cstring>
#include <ranges>
#include <span>
#include <vector>

namespace effects_10_5::native_visuals
{
    namespace
    {
        enum class SslrShaderKind : std::uint8_t
        {
            kNone,
            kHorizontalBlurVertex,
            kPrepassPixel,
            kRaytracePixel,
            kReflectionCompositePixel,
        };

        struct ShaderIdentity final
        {
            std::size_t size{};
            std::uint64_t hash{};
            std::array<std::uint32_t, 4> checksum{};
        };

        constexpr ShaderIdentity kHorizontalBlurVertexIdentity{
            800U,
            0x45D4CB8E6B37F5E7ULL,
            {
                0xA6CDD478U,
                0xADC1E0F8U,
                0xF45AC193U,
                0xC6BAEB00U,
            },
        };
        constexpr ShaderIdentity kPrepassPixelIdentity{
            3080U,
            0xBB9FDCC3817DC31CULL,
            {
                0xACB92B5FU,
                0xCC72D1AFU,
                0x2E08AF26U,
                0x715E3A04U,
            },
        };
        constexpr ShaderIdentity kRaytracePixelIdentity{
            68624U,
            0xE4DB1ED97A719E55ULL,
            {
                0x6DF2B232U,
                0x8530B38CU,
                0x3A519509U,
                0xAEEE0713U,
            },
        };
        constexpr std::array kReflectionCompositeIdentities{
            ShaderIdentity{
                9348U,
                0x59FAED17411F08C7ULL,
                {
                    0xAFC6ED93U,
                    0xD2B2CB41U,
                    0x992E9690U,
                    0x25CE4F5AU,
                },
            },
            ShaderIdentity{
                9564U,
                0x0903D20AD75EBB0EULL,
                {
                    0xBA70684DU,
                    0xE798547DU,
                    0x5F19B329U,
                    0x78F9CD7DU,
                },
            },
            ShaderIdentity{
                11100U,
                0x81247323F5EF60D3ULL,
                {
                    0x919483EBU,
                    0x92EE08ABU,
                    0x905948FCU,
                    0xC5BE5B94U,
                },
            },
            ShaderIdentity{
                11316U,
                0x29D9E8483ACB1988ULL,
                {
                    0x7BDA24FCU,
                    0x6003ADBDU,
                    0x9EFC21E2U,
                    0x9F2EAD45U,
                },
            },
        };

        [[nodiscard]] std::uint64_t fnv1a(
            const void* data,
            const std::size_t size) noexcept
        {
            constexpr std::uint64_t kOffset = 14695981039346656037ULL;
            constexpr std::uint64_t kPrime = 1099511628211ULL;
            auto hash = kOffset;
            const auto* bytes = static_cast<const std::uint8_t*>(data);
            for (std::size_t index = 0; index < size; ++index) {
                hash ^= bytes[index];
                hash *= kPrime;
            }
            return hash;
        }

        [[nodiscard]] bool matches(
            const void* bytecode,
            const std::size_t bytecodeLength,
            const ShaderIdentity& identity) noexcept
        {
            if (!bytecode || bytecodeLength != identity.size ||
                bytecodeLength < 20U ||
                std::memcmp(bytecode, "DXBC", 4U) != 0) {
                return false;
            }
            std::array<std::uint32_t, 4> checksum{};
            std::memcpy(
                checksum.data(),
                static_cast<const std::byte*>(bytecode) + 4U,
                sizeof(checksum));
            return checksum == identity.checksum &&
                fnv1a(bytecode, bytecodeLength) == identity.hash;
        }

        template <class Shader, std::size_t Capacity>
        class ShaderVariantRegistry final
        {
        public:
            struct Selection final
            {
                Shader* shader{};
                SslrShaderKind kind{ SslrShaderKind::kNone };
                bool targeted{};
                bool fixed{};
            };

            [[nodiscard]] bool publish(
                Shader* engineShader,
                Shader* fixedShader,
                Shader* stockShader,
                const SslrShaderKind kind) noexcept
            {
                if (!engineShader || !fixedShader || !stockShader ||
                    kind == SslrShaderKind::kNone) {
                    return false;
                }
                auto* const busy = reinterpret_cast<Shader*>(
                    std::uintptr_t{ 1U });
                for (auto& entry : entries_) {
                    auto* expected = static_cast<Shader*>(nullptr);
                    if (!entry.key.compare_exchange_strong(
                            expected,
                            busy,
                            std::memory_order_acq_rel,
                            std::memory_order_acquire)) {
                        if (expected == engineShader) {
                            return false;
                        }
                        continue;
                    }
                    fixedShader->AddRef();
                    stockShader->AddRef();
                    entry.fixed = fixedShader;
                    entry.stock = stockShader;
                    entry.kind = kind;
                    entry.key.store(engineShader, std::memory_order_release);
                    return true;
                }
                return false;
            }

            [[nodiscard]] Selection select(
                Shader* engineShader,
                const bool useFixed) const noexcept
            {
                if (!engineShader) {
                    return {};
                }
                for (const auto& entry : entries_) {
                    if (entry.key.load(std::memory_order_acquire) ==
                        engineShader) {
                        return {
                            .shader = useFixed ? entry.fixed : entry.stock,
                            .kind = entry.kind,
                            .targeted = true,
                            .fixed = useFixed,
                        };
                    }
                }
                return { .shader = engineShader };
            }

        private:
            struct Entry final
            {
                std::atomic<Shader*> key{};
                Shader* fixed{};
                Shader* stock{};
                SslrShaderKind kind{ SslrShaderKind::kNone };
            };

            std::array<Entry, Capacity> entries_{};
        };

        ShaderVariantRegistry<ID3D11VertexShader, 16> vertexVariants;
        ShaderVariantRegistry<ID3D11PixelShader, 32> pixelVariants;

        struct ReplacementBytecode final
        {
            const void* data{};
            std::size_t size{};
            SslrShaderKind kind{ SslrShaderKind::kNone };
        };

        [[nodiscard]] ReplacementBytecode selectVertexBytecode(
            const void* bytecode,
            const std::size_t bytecodeLength) noexcept
        {
            if (matches(
                    bytecode,
                    bytecodeLength,
                    kHorizontalBlurVertexIdentity)) {
                return {
                    effects_10_5_native_sslr_blur_h_vs,
                    sizeof(effects_10_5_native_sslr_blur_h_vs),
                    SslrShaderKind::kHorizontalBlurVertex,
                };
            }
            return {};
        }

        [[nodiscard]] ReplacementBytecode selectPixelBytecode(
            const void* bytecode,
            const std::size_t bytecodeLength,
            std::vector<std::byte>& patchStorage) noexcept
        {
            patchStorage.clear();
            if (matches(bytecode, bytecodeLength, kPrepassPixelIdentity)) {
                return {
                    effects_10_5_native_sslr_prepass_ps,
                    sizeof(effects_10_5_native_sslr_prepass_ps),
                    SslrShaderKind::kPrepassPixel,
                };
            }
            if (matches(bytecode, bytecodeLength, kRaytracePixelIdentity)) {
                return {
                    effects_10_5_native_sslr_raytrace_ps,
                    sizeof(effects_10_5_native_sslr_raytrace_ps),
                    SslrShaderKind::kRaytracePixel,
                };
            }
            for (const auto& identity : kReflectionCompositeIdentities) {
                if (!matches(bytecode, bytecodeLength, identity)) {
                    continue;
                }
                const auto stock = std::span<const std::byte>{
                    static_cast<const std::byte*>(bytecode),
                    bytecodeLength,
                };
                if (patchStockReflectionCompositeSurfaceAnchoredCubemap(
                        stock,
                        patchStorage)) {
                    return {
                        patchStorage.data(),
                        patchStorage.size(),
                        SslrShaderKind::kReflectionCompositePixel,
                    };
                }
                return {
                    nullptr,
                    0,
                    SslrShaderKind::kReflectionCompositePixel,
                };
            }
            return {};
        }
    }

    SslrRuntime& SslrRuntime::get() noexcept
    {
        static auto* runtime = new SslrRuntime();
        return *runtime;
    }

    bool SslrRuntime::stableScreenSpaceReflectionsEnabled() noexcept
    {
        const auto& control = control::RuntimeControl::get();
        return control.effectsEnabled() && control.reflectionsEnabled() &&
            control.stableScreenSpaceReflectionsEnabled();
    }

    bool SslrRuntime::surfaceAnchoredCubemapsEnabled() noexcept
    {
        const auto& control = control::RuntimeControl::get();
        return control.effectsEnabled() && control.reflectionsEnabled() &&
            control.surfaceAnchoredCubemapsEnabled();
    }

    bool SslrRuntime::createVertexVariant(
        ID3D11Device* device,
        const void* bytecode,
        const std::size_t bytecodeLength,
        ID3D11ClassLinkage* linkage,
        ID3D11VertexShader** shader,
        const CreateVertexShader create,
        HRESULT& result) noexcept
    {
        const auto replacement = selectVertexBytecode(
            bytecode,
            bytecodeLength);
        if (replacement.kind == SslrShaderKind::kNone) {
            return false;
        }
        vertexAttempts_.fetch_add(1U, std::memory_order_relaxed);
        statusSerial_.fetch_add(1U, std::memory_order_relaxed);
        result = create(
            device,
            replacement.data,
            replacement.size,
            linkage,
            shader);
        if (SUCCEEDED(result) && shader && *shader) {
            ID3D11VertexShader* stock{};
            const auto stockResult = create(
                device,
                bytecode,
                bytecodeLength,
                linkage,
                &stock);
            const auto published = SUCCEEDED(stockResult) && stock &&
                vertexVariants.publish(*shader, *shader, stock, replacement.kind);
            if (published) {
                vertexReplacements_.fetch_add(1U, std::memory_order_relaxed);
                stock->Release();
                return true;
            }
            if (stock) {
                stock->Release();
            }
            (*shader)->Release();
            *shader = nullptr;
        }

        vertexFallbacks_.fetch_add(1U, std::memory_order_relaxed);
        result = create(
            device,
            bytecode,
            bytecodeLength,
            linkage,
            shader);
        return true;
    }

    bool SslrRuntime::createPixelVariant(
        ID3D11Device* device,
        const void* bytecode,
        const std::size_t bytecodeLength,
        ID3D11ClassLinkage* linkage,
        ID3D11PixelShader** shader,
        const CreatePixelShader create,
        HRESULT& result) noexcept
    {
        std::vector<std::byte> patchStorage;
        const auto replacement = selectPixelBytecode(
            bytecode,
            bytecodeLength,
            patchStorage);
        if (replacement.kind == SslrShaderKind::kNone) {
            return false;
        }
        const auto reflectionComposite = replacement.kind ==
            SslrShaderKind::kReflectionCompositePixel;
        pixelAttempts_.fetch_add(1U, std::memory_order_relaxed);
        if (reflectionComposite) {
            compositeAttempts_.fetch_add(1U, std::memory_order_relaxed);
        }
        statusSerial_.fetch_add(1U, std::memory_order_relaxed);
        result = replacement.data && replacement.size ?
            create(
                device,
                replacement.data,
                replacement.size,
                linkage,
                shader) : E_FAIL;
        if (SUCCEEDED(result) && shader && *shader) {
            ID3D11PixelShader* stock{};
            const auto stockResult = create(
                device,
                bytecode,
                bytecodeLength,
                linkage,
                &stock);
            const auto published = SUCCEEDED(stockResult) && stock &&
                pixelVariants.publish(*shader, *shader, stock, replacement.kind);
            if (published) {
                pixelReplacements_.fetch_add(1U, std::memory_order_relaxed);
                if (reflectionComposite) {
                    compositeReplacements_.fetch_add(
                        1U, std::memory_order_relaxed);
                }
                stock->Release();
                return true;
            }
            if (stock) {
                stock->Release();
            }
            (*shader)->Release();
            *shader = nullptr;
        }

        pixelFallbacks_.fetch_add(1U, std::memory_order_relaxed);
        if (reflectionComposite) {
            compositeFallbacks_.fetch_add(1U, std::memory_order_relaxed);
        }
        result = create(
            device,
            bytecode,
            bytecodeLength,
            linkage,
            shader);
        return true;
    }

    ID3D11VertexShader* SslrRuntime::selectVertexShader(
        ID3D11VertexShader* shader) noexcept
    {
        const auto selection = vertexVariants.select(
            shader,
            stableScreenSpaceReflectionsEnabled());
        if (selection.targeted) {
            (selection.fixed ? fixedVertexBinds_ : stockVertexBinds_).
                fetch_add(1U, std::memory_order_relaxed);
            statusSerial_.fetch_add(1U, std::memory_order_relaxed);
        }
        return selection.shader;
    }

    SslrPixelSelection SslrRuntime::selectPixelShader(
        ID3D11PixelShader* shader) noexcept
    {
        const auto preliminary = pixelVariants.select(shader, false);
        const auto useFixed = preliminary.kind ==
                SslrShaderKind::kReflectionCompositePixel ?
            surfaceAnchoredCubemapsEnabled() :
            stableScreenSpaceReflectionsEnabled();
        const auto selection = pixelVariants.select(shader, useFixed);
        if (selection.targeted) {
            (selection.fixed ? fixedPixelBinds_ : stockPixelBinds_).
                fetch_add(1U, std::memory_order_relaxed);
            if (selection.kind ==
                SslrShaderKind::kReflectionCompositePixel) {
                (selection.fixed ? fixedCompositeBinds_ :
                                   stockCompositeBinds_).
                    fetch_add(1U, std::memory_order_relaxed);
            }
            statusSerial_.fetch_add(1U, std::memory_order_relaxed);
        }
        return {
            .shader = selection.shader,
            .fixedRaytrace = selection.targeted && selection.fixed &&
                selection.kind == SslrShaderKind::kRaytracePixel,
            .raytrace = selection.targeted &&
                selection.kind == SslrShaderKind::kRaytracePixel,
        };
    }

    bool SslrRuntime::initializeWorldRadiance(
        ID3D11Device* device,
        ID3D11DeviceContext* context) noexcept
    {
        return initializeSslrWorldRadiance(device, context);
    }

    SslrRuntimeSnapshot SslrRuntime::snapshot() const noexcept
    {
        return {
            .vertexAttempts = vertexAttempts_.load(std::memory_order_relaxed),
            .vertexReplacements =
                vertexReplacements_.load(std::memory_order_relaxed),
            .vertexFallbacks =
                vertexFallbacks_.load(std::memory_order_relaxed),
            .pixelAttempts = pixelAttempts_.load(std::memory_order_relaxed),
            .pixelReplacements =
                pixelReplacements_.load(std::memory_order_relaxed),
            .pixelFallbacks =
                pixelFallbacks_.load(std::memory_order_relaxed),
            .fixedVertexBinds =
                fixedVertexBinds_.load(std::memory_order_relaxed),
            .stockVertexBinds =
                stockVertexBinds_.load(std::memory_order_relaxed),
            .fixedPixelBinds =
                fixedPixelBinds_.load(std::memory_order_relaxed),
            .stockPixelBinds =
                stockPixelBinds_.load(std::memory_order_relaxed),
            .compositeAttempts =
                compositeAttempts_.load(std::memory_order_relaxed),
            .compositeReplacements =
                compositeReplacements_.load(std::memory_order_relaxed),
            .compositeFallbacks =
                compositeFallbacks_.load(std::memory_order_relaxed),
            .fixedCompositeBinds =
                fixedCompositeBinds_.load(std::memory_order_relaxed),
            .stockCompositeBinds =
                stockCompositeBinds_.load(std::memory_order_relaxed),
            .stableScreenSpaceReflectionsEnabled =
                stableScreenSpaceReflectionsEnabled(),
            .surfaceAnchoredCubemapsEnabled =
                surfaceAnchoredCubemapsEnabled(),
        };
    }

    void SslrRuntime::reportStatus() noexcept
    {
        const auto serial = statusSerial_.load(std::memory_order_relaxed);
        if (serial == reportedSerial_) {
            return;
        }
        reportedSerial_ = serial;
        const auto state = snapshot();
        logging::info(
            "Stable reflection suite: screenSpaceReflections={}, surfaceAnchoredCubemaps={}, VS[attempts={},fixed={},fallbacks={},fixedBinds={},stockBinds={}], PS[attempts={},fixed={},fallbacks={},fixedBinds={},stockBinds={}], cubemapComposite[attempts={},fixed={},fallbacks={},fixedBinds={},stockBinds={}], worldFallback=128x128x6.",
            state.stableScreenSpaceReflectionsEnabled,
            state.surfaceAnchoredCubemapsEnabled,
            state.vertexAttempts,
            state.vertexReplacements,
            state.vertexFallbacks,
            state.fixedVertexBinds,
            state.stockVertexBinds,
            state.pixelAttempts,
            state.pixelReplacements,
            state.pixelFallbacks,
            state.fixedPixelBinds,
            state.stockPixelBinds,
            state.compositeAttempts,
            state.compositeReplacements,
            state.compositeFallbacks,
            state.fixedCompositeBinds,
            state.stockCompositeBinds);
    }
}
