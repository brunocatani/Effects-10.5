#include "PCH.h"

#include "renderer/RGameLutHook.h"

#include "control/RuntimeControl.h"
#include "profile/ProfileRuntime.h"
#include "native_visuals/FocusShadowResourceFix.h"
#include "native_visuals/NativeShaderFixes.h"
#include "native_visuals/SslrRuntime.h"
#include "native_visuals/SslrWorldRadiance.h"
#include "native_visuals/NativeVisualController.h"
#include "native_visuals/WorldFrustumFix.h"
#include "renderer/DFLightCapture.h"
#include "renderer/ComplexParallaxRuntime.h"
#include "renderer/RGameLutModel.h"
#include "renderer/RuntimeActivity.h"
#include "renderer/WaterReflectionRuntime.h"
#include "renderer/WaterShaderProbe.h"
#include "support/Logger.h"

#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <array>
#include <cstring>
#include <limits>

namespace effects_10_5::renderer
{
    namespace
    {
        using D3D11CreateDeviceAndSwapChainFunction = HRESULT(WINAPI*)(
            IDXGIAdapter*,
            D3D_DRIVER_TYPE,
            HMODULE,
            UINT,
            const D3D_FEATURE_LEVEL*,
            UINT,
            UINT,
            const DXGI_SWAP_CHAIN_DESC*,
            IDXGISwapChain**,
            ID3D11Device**,
            D3D_FEATURE_LEVEL*,
            ID3D11DeviceContext**);
        using CreatePixelShaderFunction = HRESULT(STDMETHODCALLTYPE*)(
            ID3D11Device*,
            const void*,
            SIZE_T,
            ID3D11ClassLinkage*,
            ID3D11PixelShader**);
        using CreateVertexShaderFunction = HRESULT(STDMETHODCALLTYPE*)(
            ID3D11Device*,
            const void*,
            SIZE_T,
            ID3D11ClassLinkage*,
            ID3D11VertexShader**);
        using CreateComputeShaderFunction = HRESULT(STDMETHODCALLTYPE*)(
            ID3D11Device*,
            const void*,
            SIZE_T,
            ID3D11ClassLinkage*,
            ID3D11ComputeShader**);
        using PSSetShaderFunction = void(STDMETHODCALLTYPE*)(
            ID3D11DeviceContext*,
            ID3D11PixelShader*,
            ID3D11ClassInstance* const*,
            UINT);
        using VSSetShaderFunction = void(STDMETHODCALLTYPE*)(
            ID3D11DeviceContext*,
            ID3D11VertexShader*,
            ID3D11ClassInstance* const*,
            UINT);
        using DrawIndexedFunction = void(STDMETHODCALLTYPE*)(
            ID3D11DeviceContext*,
            UINT,
            UINT,
            INT);
        using DrawFunction = void(STDMETHODCALLTYPE*)(
            ID3D11DeviceContext*,
            UINT,
            UINT);
        using DrawIndexedInstancedFunction = void(STDMETHODCALLTYPE*)(
            ID3D11DeviceContext*,
            UINT,
            UINT,
            UINT,
            INT,
            UINT);
        using DrawInstancedFunction = void(STDMETHODCALLTYPE*)(
            ID3D11DeviceContext*,
            UINT,
            UINT,
            UINT,
            UINT);

        constexpr std::size_t kCreateVertexShaderVtableIndex = 12;
        constexpr std::size_t kCreatePixelShaderVtableIndex = 15;
        constexpr std::size_t kCreateComputeShaderVtableIndex = 18;
        constexpr std::size_t kPSSetShaderVtableIndex = 9;
        constexpr std::size_t kVSSetShaderVtableIndex = 11;
        constexpr std::size_t kDrawIndexedVtableIndex = 12;
        constexpr std::size_t kDrawVtableIndex = 13;
        constexpr std::size_t kDrawIndexedInstancedVtableIndex = 20;
        constexpr std::size_t kDrawInstancedVtableIndex = 21;
        constexpr std::uint32_t kRGameLutTagValue = 0x52474C55U;
        constexpr GUID kRGameLutShaderTag{
            0x6C57DBA1,
            0xA6E4,
            0x45D1,
            { 0xB5, 0x92, 0x73, 0x15, 0xA9, 0x64, 0xD8, 0x21 }
        };

        constexpr std::uint32_t kShaderClassRGameLut = 1U << 0U;
        constexpr std::uint32_t kShaderClassDFLight = 1U << 1U;
        constexpr std::uint32_t kShaderClassParallaxShift = 2U;
        constexpr std::uint32_t kShaderClassParallaxMask = 7U <<
            kShaderClassParallaxShift;
        constexpr std::uint32_t kShaderClassWater = 1U << 5U;
        constexpr std::uint32_t kShaderClassWaterDescriptorShift = 6U;
        constexpr std::uint32_t kShaderClassWaterDescriptorBits = 19U;
        constexpr std::uint32_t kShaderClassWaterDescriptorMask =
            ((1U << kShaderClassWaterDescriptorBits) - 1U) <<
            kShaderClassWaterDescriptorShift;
        constexpr std::uint32_t kShaderClassFocusShadow = 1U << 25U;

        struct ShaderClassification final
        {
            std::uint32_t value{};
            bool found{};

            [[nodiscard]] bool rGameLut() const noexcept
            {
                return (value & kShaderClassRGameLut) != 0;
            }

            [[nodiscard]] bool dflight() const noexcept
            {
                return (value & kShaderClassDFLight) != 0;
            }

            [[nodiscard]] bool water() const noexcept
            {
                return (value & kShaderClassWater) != 0;
            }

            [[nodiscard]] std::uint32_t waterDescriptor() const noexcept
            {
                const auto encoded =
                    (value & kShaderClassWaterDescriptorMask) >>
                    kShaderClassWaterDescriptorShift;
                return encoded == 0 ?
                    WaterShaderProbe::kUnknownDescriptor : encoded - 1U;
            }

            [[nodiscard]] std::int32_t parallaxContract() const noexcept
            {
                const auto encoded = (value & kShaderClassParallaxMask) >>
                    kShaderClassParallaxShift;
                return encoded == 0 ? -1 :
                    static_cast<std::int32_t>(encoded - 1U);
            }

            [[nodiscard]] bool focusShadow() const noexcept
            {
                return (value & kShaderClassFocusShadow) != 0;
            }
        };

        class ShaderClassificationCache final
        {
        public:
            void record(
                ID3D11PixelShader* shader,
                const std::uint32_t classification) noexcept
            {
                const auto address = reinterpret_cast<std::uintptr_t>(shader);
                if (!address) {
                    return;
                }
                auto index = hash(address);
                for (std::size_t probe = 0; probe < kCapacity; ++probe) {
                    auto& entry = entries_[index];
                    auto observed = entry.shader.load(
                        std::memory_order_acquire);
                    if (observed == address) {
                        entry.classification.store(
                            classification,
                            std::memory_order_release);
                        return;
                    }
                    if (observed == 0) {
                        if (entry.shader.compare_exchange_strong(
                                observed,
                                kReserved,
                                std::memory_order_acq_rel,
                                std::memory_order_acquire)) {
                            entry.classification.store(
                                classification,
                                std::memory_order_relaxed);
                            entry.shader.store(
                                address,
                                std::memory_order_release);
                            return;
                        }
                        if (observed == address) {
                            entry.classification.store(
                                classification,
                                std::memory_order_release);
                            return;
                        }
                    }
                    index = (index + 1U) & (kCapacity - 1U);
                }
            }

            [[nodiscard]] ShaderClassification lookup(
                ID3D11PixelShader* shader) const noexcept
            {
                const auto address = reinterpret_cast<std::uintptr_t>(shader);
                if (!address) {
                    return { .found = true };
                }
                auto index = hash(address);
                for (std::size_t probe = 0; probe < kCapacity; ++probe) {
                    const auto& entry = entries_[index];
                    const auto observed = entry.shader.load(
                        std::memory_order_acquire);
                    if (observed == address) {
                        return {
                            .value = entry.classification.load(
                                std::memory_order_acquire),
                            .found = true,
                        };
                    }
                    if (observed == 0) {
                        return {};
                    }
                    index = (index + 1U) & (kCapacity - 1U);
                }
                return {};
            }

        private:
            struct alignas(16) Entry final
            {
                std::atomic<std::uintptr_t> shader{};
                std::atomic<std::uint32_t> classification{};
            };

            static constexpr std::size_t kCapacity = 8192;
            static constexpr std::uintptr_t kReserved = 1;
            static_assert((kCapacity & (kCapacity - 1U)) == 0);

            [[nodiscard]] static std::size_t hash(
                const std::uintptr_t address) noexcept
            {
                auto value = address >> 4U;
                value ^= value >> 17U;
                value *= static_cast<std::uintptr_t>(
                    0x9E3779B97F4A7C15ULL);
                return static_cast<std::size_t>(value) & (kCapacity - 1U);
            }

            std::array<Entry, kCapacity> entries_{};
        };

        struct DetourPatchIdentity final
        {
            const std::byte* patchAddress{};
            const void* destination{};
        };

        D3D11CreateDeviceAndSwapChainFunction
            originalCreateDeviceAndSwapChain{};
        CreateVertexShaderFunction originalCreateVertexShader{};
        CreatePixelShaderFunction originalCreatePixelShader{};
        CreateComputeShaderFunction originalCreateComputeShader{};
        VSSetShaderFunction originalVSSetShader{};
        PSSetShaderFunction originalPSSetShader{};
        DrawIndexedFunction originalDrawIndexed{};
        DrawFunction originalDraw{};
        DrawIndexedInstancedFunction originalDrawIndexedInstanced{};
        DrawInstancedFunction originalDrawInstanced{};
        void** deviceCreationImportCell{};
        void* createVertexShaderTarget{};
        void* createPixelShaderTarget{};
        void* createComputeShaderTarget{};
        void* vertexShaderBindTarget{};
        void* pixelShaderBindTarget{};
        void* drawIndexedTarget{};
        void* drawTarget{};
        void* drawIndexedInstancedTarget{};
        void* drawInstancedTarget{};
        DetourPatchIdentity createVertexShaderPatch{};
        DetourPatchIdentity createPixelShaderPatch{};
        DetourPatchIdentity createComputeShaderPatch{};
        DetourPatchIdentity vertexShaderBindPatch{};
        DetourPatchIdentity pixelShaderBindPatch{};
        DetourPatchIdentity drawIndexedPatch{};
        DetourPatchIdentity drawPatch{};
        DetourPatchIdentity drawIndexedInstancedPatch{};
        DetourPatchIdentity drawInstancedPatch{};
        std::atomic<ID3D11DeviceContext*> capturedImmediateContext{};
        std::atomic_bool deviceCreationImportInstalled{};
        std::atomic_bool deviceCaptured{};
        std::atomic_bool methodHooksActive{};
        thread_local bool activeSslrRaytrace{};
        thread_local bool activeFixedSslrRaytrace{};
        std::atomic_bool rGameLutShaderBound{};
        std::atomic_bool rGameLutDrawPending{};
        std::atomic_uint64_t deviceCreationCalls{};
        std::atomic_uint64_t shaderCreationCalls{};
        std::atomic_uint64_t nativeSaoReplacementAttempts{};
        std::atomic_uint64_t nativeSaoReplacements{};
        std::atomic_uint64_t nativeSaoFallbacks{};
        std::atomic_uint64_t shaderMatches{};
        std::atomic_uint64_t shaderTagFailures{};
        std::atomic_uint64_t shaderBindCalls{};
        std::uint64_t pendingShaderBindCalls{};
        std::atomic_uint64_t shaderClassificationHits{};
        std::atomic_uint64_t shaderClassificationMisses{};
        std::uint64_t pendingShaderClassificationHits{};
        std::uint64_t pendingShaderClassificationMisses{};
        std::atomic_uint64_t targetShaderBinds{};
        std::atomic_uint64_t targetDraws{};
        std::atomic_uint64_t targetDrawIndexedCalls{};
        std::atomic_uint64_t targetDrawCalls{};
        std::atomic_uint64_t targetDrawIndexedInstancedCalls{};
        std::atomic_uint64_t targetDrawInstancedCalls{};
        std::atomic_uint64_t resourceCaptureFailures{};
        std::atomic_uint64_t replacementAttempts{};
        std::atomic_uint64_t replacementBypasses{};
        std::atomic_uint64_t replacements{};
        std::atomic_uint64_t replacementFallbacks{};
        std::atomic_uint64_t hookOwnershipFailures{};
        std::atomic_uint32_t lastMatchedShaderKey{};
        std::atomic_uint32_t lastCaptureFailureStage{};
        std::atomic_uint32_t lastSourceViewDimension{};
        std::atomic_uint32_t lastDestinationViewDimension{};
        std::atomic_uint32_t lastSourceWidth{};
        std::atomic_uint32_t lastSourceHeight{};
        std::atomic_uint32_t lastDestinationWidth{};
        std::atomic_uint32_t lastDestinationHeight{};
        std::atomic_uint64_t lastReportSerial{};
        std::atomic_bool firstStatusReported{};
        ShaderClassificationCache shaderClassifications;
        // These shadows are owned by the immediate-context render thread.
        // They prevent redundant cross-thread publication on the thousands of
        // non-target PSSetShader calls issued by each frame.
        bool immediateRGameLutBound{};
        bool immediateDFLightBound{};
        bool immediateWaterBound{};
        bool immediateFocusShadowBound{};
        std::uint32_t immediateWaterDescriptor{
            WaterShaderProbe::kUnknownDescriptor };
        bool immediateParallaxBound{};
        thread_local bool insideRGameLutReplacement{};

        void flushShaderBindTelemetry() noexcept
        {
            if (pendingShaderBindCalls == 0) {
                return;
            }
            shaderBindCalls.fetch_add(
                pendingShaderBindCalls,
                std::memory_order_relaxed);
            pendingShaderBindCalls = 0;
            shaderClassificationHits.fetch_add(
                pendingShaderClassificationHits,
                std::memory_order_relaxed);
            shaderClassificationMisses.fetch_add(
                pendingShaderClassificationMisses,
                std::memory_order_relaxed);
            pendingShaderClassificationHits = 0;
            pendingShaderClassificationMisses = 0;
        }

        class ReplacementScope final
        {
        public:
            ReplacementScope() noexcept :
                previous_(insideRGameLutReplacement)
            {
                insideRGameLutReplacement = true;
            }

            ~ReplacementScope() noexcept
            {
                insideRGameLutReplacement = previous_;
            }

            ReplacementScope(const ReplacementScope&) = delete;
            ReplacementScope& operator=(const ReplacementScope&) = delete;

        private:
            bool previous_{};
        };

        [[nodiscard]] bool isExecutableAddress(
            const void* address) noexcept
        {
            if (!address) {
                return false;
            }
            MEMORY_BASIC_INFORMATION information{};
            if (VirtualQuery(address, &information, sizeof(information)) !=
                sizeof(information) || information.State != MEM_COMMIT ||
                (information.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
                return false;
            }
            constexpr DWORD executableProtection =
                PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                PAGE_EXECUTE_WRITECOPY;
            return (information.Protect & executableProtection) != 0;
        }

        [[nodiscard]] bool isReadableRange(
            const void* address,
            const std::size_t size) noexcept
        {
            if (!address || size == 0) {
                return false;
            }
            MEMORY_BASIC_INFORMATION information{};
            if (VirtualQuery(address, &information, sizeof(information)) !=
                    sizeof(information) ||
                information.State != MEM_COMMIT ||
                (information.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
                return false;
            }
            const auto begin = reinterpret_cast<std::uintptr_t>(address);
            const auto regionBegin =
                reinterpret_cast<std::uintptr_t>(information.BaseAddress);
            if (begin < regionBegin || size > UINTPTR_MAX - begin ||
                information.RegionSize > UINTPTR_MAX - regionBegin) {
                return false;
            }
            return begin + size <= regionBegin + information.RegionSize;
        }

        [[nodiscard]] HMODULE moduleForAddress(
            const void* address) noexcept
        {
            HMODULE module{};
            if (!address ||
                !GetModuleHandleExW(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(address),
                    &module)) {
                return nullptr;
            }
            return module;
        }

        [[nodiscard]] bool addressBelongsToModule(
            const void* address,
            const HMODULE expectedModule) noexcept
        {
            return expectedModule &&
                moduleForAddress(address) == expectedModule;
        }

        [[nodiscard]] bool patchPointer(
            void** target,
            void* expected,
            void* replacement) noexcept
        {
            if (!target || !expected || !replacement || *target != expected) {
                return false;
            }
            DWORD oldProtection{};
            if (!VirtualProtect(
                    target,
                    sizeof(*target),
                    PAGE_READWRITE,
                    &oldProtection)) {
                return false;
            }
            const auto observed = InterlockedCompareExchangePointer(
                target,
                replacement,
                expected);
            auto installed = observed == expected;
            DWORD ignoredProtection{};
            auto restored = VirtualProtect(
                target,
                sizeof(*target),
                oldProtection,
                &ignoredProtection);
            if (installed && restored == FALSE) {
                (void)InterlockedCompareExchangePointer(
                    target,
                    expected,
                    replacement);
                installed = false;
                restored = VirtualProtect(
                    target,
                    sizeof(*target),
                    oldProtection,
                    &ignoredProtection);
            }
            FlushInstructionCache(GetCurrentProcess(), target, sizeof(*target));
            return installed && restored != FALSE;
        }

        [[nodiscard]] bool addRelativeDisplacement(
            const std::uintptr_t nextInstruction,
            const std::int32_t displacement,
            std::uintptr_t& destination) noexcept
        {
            if (displacement >= 0) {
                const auto positive = static_cast<std::uintptr_t>(displacement);
                if (positive >
                    std::numeric_limits<std::uintptr_t>::max() -
                        nextInstruction) {
                    return false;
                }
                destination = nextInstruction + positive;
                return true;
            }
            const auto magnitude = static_cast<std::uintptr_t>(
                -static_cast<std::int64_t>(displacement));
            if (magnitude > nextInstruction) {
                return false;
            }
            destination = nextInstruction - magnitude;
            return true;
        }

        [[nodiscard]] bool captureMinHookPatchIdentity(
            const void* target,
            DetourPatchIdentity& identity) noexcept
        {
            identity = {};
            if (!isReadableRange(target, 5)) {
                return false;
            }
            auto* entry = static_cast<const std::byte*>(target);
            const std::byte* patch = entry;
            if (entry[0] == std::byte{ 0xEB }) {
                std::int8_t displacement{};
                std::memcpy(
                    &displacement,
                    entry + 1,
                    sizeof(displacement));
                const auto entryAddress =
                    reinterpret_cast<std::uintptr_t>(entry);
                if (displacement != -7 || entryAddress < 5) {
                    return false;
                }
                patch = reinterpret_cast<const std::byte*>(entryAddress - 5);
                if (!isReadableRange(patch, 5)) {
                    return false;
                }
            }
            if (patch[0] != std::byte{ 0xE9 }) {
                return false;
            }
            std::int32_t displacement{};
            std::memcpy(
                &displacement,
                patch + 1,
                sizeof(displacement));
            const auto patchAddress =
                reinterpret_cast<std::uintptr_t>(patch);
            std::uintptr_t destinationAddress{};
            if (patchAddress >
                    std::numeric_limits<std::uintptr_t>::max() - 5 ||
                !addRelativeDisplacement(
                    patchAddress + 5,
                    displacement,
                    destinationAddress)) {
                return false;
            }
            const auto* destination =
                reinterpret_cast<const void*>(destinationAddress);
            if (!isExecutableAddress(destination)) {
                return false;
            }
            identity = {
                .patchAddress = patch,
                .destination = destination,
            };
            return true;
        }

        [[nodiscard]] bool detourPatchOwned(
            const void* target,
            const DetourPatchIdentity& expected) noexcept
        {
            DetourPatchIdentity current{};
            return expected.patchAddress && expected.destination &&
                captureMinHookPatchIdentity(target, current) &&
                current.patchAddress == expected.patchAddress &&
                current.destination == expected.destination;
        }

        [[nodiscard]] void** findMainModuleImport(
            const char* importedModule,
            const char* importedFunction) noexcept
        {
            auto* image = reinterpret_cast<std::byte*>(
                GetModuleHandleW(nullptr));
            if (!image || !isReadableRange(image, sizeof(IMAGE_DOS_HEADER))) {
                return nullptr;
            }
            const auto* dos =
                reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) {
                return nullptr;
            }
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
                image + dos->e_lfanew);
            if (!isReadableRange(nt, sizeof(*nt)) ||
                nt->Signature != IMAGE_NT_SIGNATURE ||
                nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
                return nullptr;
            }
            const auto& imports = nt->OptionalHeader.DataDirectory[
                IMAGE_DIRECTORY_ENTRY_IMPORT];
            if (!imports.VirtualAddress || !imports.Size) {
                return nullptr;
            }
            auto* descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
                image + imports.VirtualAddress);
            const auto descriptorCount =
                imports.Size / sizeof(IMAGE_IMPORT_DESCRIPTOR);
            for (std::size_t descriptorIndex = 0;
                 descriptorIndex < descriptorCount && descriptor->Name;
                 ++descriptorIndex, ++descriptor) {
                const auto* moduleName = reinterpret_cast<const char*>(
                    image + descriptor->Name);
                if (_stricmp(moduleName, importedModule) != 0 ||
                    !descriptor->OriginalFirstThunk ||
                    !descriptor->FirstThunk) {
                    continue;
                }
                auto* nameThunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(
                    image + descriptor->OriginalFirstThunk);
                auto* addressThunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(
                    image + descriptor->FirstThunk);
                for (; nameThunk->u1.AddressOfData;
                     ++nameThunk, ++addressThunk) {
                    if (IMAGE_SNAP_BY_ORDINAL64(nameThunk->u1.Ordinal)) {
                        continue;
                    }
                    const auto* imported =
                        reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(
                            image + nameThunk->u1.AddressOfData);
                    if (std::strcmp(
                            reinterpret_cast<const char*>(imported->Name),
                            importedFunction) == 0) {
                        return reinterpret_cast<void**>(
                            &addressThunk->u1.Function);
                    }
                }
            }
            return nullptr;
        }

        [[nodiscard]] bool isTaggedRGameLutShader(
            ID3D11PixelShader* shader) noexcept
        {
            if (!shader) {
                return false;
            }
            std::uint32_t marker{};
            UINT markerSize = sizeof(marker);
            return SUCCEEDED(shader->GetPrivateData(
                       kRGameLutShaderTag,
                       &markerSize,
                       &marker)) &&
                markerSize == sizeof(marker) && marker == kRGameLutTagValue;
        }

        [[nodiscard]] bool captureColorFilterTextures(
            ID3D11DeviceContext* context,
            Microsoft::WRL::ComPtr<ID3D11Texture2D>& sourceTexture,
            Microsoft::WRL::ComPtr<ID3D11Texture2D>& destinationTexture)
            noexcept
        {
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sourceView;
            auto* sourceSlot = sourceView.GetAddressOf();
            context->PSGetShaderResources(0, 1, sourceSlot);
            Microsoft::WRL::ComPtr<ID3D11RenderTargetView> destinationView;
            auto* destinationSlot = destinationView.GetAddressOf();
            context->OMGetRenderTargets(1, destinationSlot, nullptr);
            if (!sourceView) {
                lastCaptureFailureStage.store(1, std::memory_order_relaxed);
                return false;
            }
            if (!destinationView) {
                lastCaptureFailureStage.store(2, std::memory_order_relaxed);
                return false;
            }

            D3D11_SHADER_RESOURCE_VIEW_DESC sourceViewDescription{};
            sourceView->GetDesc(&sourceViewDescription);
            D3D11_RENDER_TARGET_VIEW_DESC destinationViewDescription{};
            destinationView->GetDesc(&destinationViewDescription);
            lastSourceViewDimension.store(
                static_cast<std::uint32_t>(
                    sourceViewDescription.ViewDimension),
                std::memory_order_relaxed);
            lastDestinationViewDimension.store(
                static_cast<std::uint32_t>(
                    destinationViewDescription.ViewDimension),
                std::memory_order_relaxed);
            if (sourceViewDescription.ViewDimension !=
                    D3D11_SRV_DIMENSION_TEXTURE2D ||
                sourceViewDescription.Texture2D.MostDetailedMip != 0 ||
                destinationViewDescription.ViewDimension !=
                    D3D11_RTV_DIMENSION_TEXTURE2D ||
                destinationViewDescription.Texture2D.MipSlice != 0) {
                lastCaptureFailureStage.store(3, std::memory_order_relaxed);
                return false;
            }

            Microsoft::WRL::ComPtr<ID3D11Resource> sourceResource;
            Microsoft::WRL::ComPtr<ID3D11Resource> destinationResource;
            sourceView->GetResource(sourceResource.GetAddressOf());
            destinationView->GetResource(destinationResource.GetAddressOf());
            if (!sourceResource || !destinationResource ||
                FAILED(sourceResource.As(&sourceTexture)) ||
                FAILED(destinationResource.As(&destinationTexture)) ||
                !sourceTexture || !destinationTexture ||
                sourceTexture.Get() == destinationTexture.Get()) {
                lastCaptureFailureStage.store(4, std::memory_order_relaxed);
                return false;
            }

            D3D11_TEXTURE2D_DESC sourceDescription{};
            D3D11_TEXTURE2D_DESC destinationDescription{};
            sourceTexture->GetDesc(&sourceDescription);
            destinationTexture->GetDesc(&destinationDescription);
            lastSourceWidth.store(
                sourceDescription.Width,
                std::memory_order_relaxed);
            lastSourceHeight.store(
                sourceDescription.Height,
                std::memory_order_relaxed);
            lastDestinationWidth.store(
                destinationDescription.Width,
                std::memory_order_relaxed);
            lastDestinationHeight.store(
                destinationDescription.Height,
                std::memory_order_relaxed);
            lastCaptureFailureStage.store(0, std::memory_order_relaxed);
            return true;
        }

        HRESULT STDMETHODCALLTYPE hookCreateVertexShader(
            ID3D11Device* device,
            const void* bytecode,
            const SIZE_T bytecodeLength,
            ID3D11ClassLinkage* classLinkage,
            ID3D11VertexShader** shader) noexcept
        {
            const auto original = originalCreateVertexShader;
            if (!original) {
                return E_UNEXPECTED;
            }
            HRESULT result{};
            if (native_visuals::SslrRuntime::get().createVertexVariant(
                    device,
                    bytecode,
                    static_cast<std::size_t>(bytecodeLength),
                    classLinkage,
                    shader,
                    original,
                    result)) {
                return result;
            }
            return original(
                device,
                bytecode,
                bytecodeLength,
                classLinkage,
                shader);
        }

        HRESULT STDMETHODCALLTYPE hookCreatePixelShader(
            ID3D11Device* device,
            const void* bytecode,
            const SIZE_T bytecodeLength,
            ID3D11ClassLinkage* classLinkage,
            ID3D11PixelShader** shader) noexcept
        {
            shaderCreationCalls.fetch_add(1, std::memory_order_relaxed);
            const auto original = originalCreatePixelShader;
            if (!original) {
                return E_UNEXPECTED;
            }
            HRESULT sslrResult{};
            if (native_visuals::SslrRuntime::get().createPixelVariant(
                    device,
                    bytecode,
                    static_cast<std::size_t>(bytecodeLength),
                    classLinkage,
                    shader,
                    original,
                    sslrResult)) {
                return sslrResult;
            }
            auto result = original(
                device,
                bytecode,
                bytecodeLength,
                classLinkage,
                shader);
            if (!methodHooksActive.load(std::memory_order_acquire) ||
                FAILED(result) || !bytecode || bytecodeLength == 0 ||
                !shader || !*shader) {
                return result;
            }

            const auto dflight = DFLightCapture::get().observeShaderCreated(
                bytecode,
                static_cast<std::size_t>(bytecodeLength),
                *shader);
            const auto parallaxContract =
                ComplexParallaxRuntime::get().observeShaderCreated(
                device,
                bytecode,
                static_cast<std::size_t>(bytecodeLength),
                *shader,
                original);
            std::uint32_t waterDescriptor{
                WaterShaderProbe::kUnknownDescriptor };
            const auto water = WaterShaderProbe::get().observeShaderCreated(
                bytecode,
                static_cast<std::size_t>(bytecodeLength),
                waterDescriptor);
            WaterReflectionRuntime::get().observeShaderCreated(
                device,
                bytecode,
                static_cast<std::size_t>(bytecodeLength),
                *shader,
                original);

            const auto key = calculateEnbShaderKey(
                std::span{
                    static_cast<const std::byte*>(bytecode),
                    static_cast<std::size_t>(bytecodeLength) });
            auto rGameLut = false;
            if (isRGameLutShaderKey(key)) {
                shaderMatches.fetch_add(1, std::memory_order_relaxed);
                lastMatchedShaderKey.store(key, std::memory_order_relaxed);
                if (FAILED((*shader)->SetPrivateData(
                        kRGameLutShaderTag,
                        sizeof(kRGameLutTagValue),
                        &kRGameLutTagValue))) {
                    shaderTagFailures.fetch_add(1, std::memory_order_relaxed);
                } else {
                    rGameLut = true;
                }
            }
            auto classification = rGameLut ? kShaderClassRGameLut : 0U;
            classification |= dflight ? kShaderClassDFLight : 0U;
            classification |= water ? kShaderClassWater : 0U;
            classification |=
                native_visuals::isStockFocusShadowPixelShader(
                    bytecode,
                    static_cast<std::size_t>(bytecodeLength)) ?
                kShaderClassFocusShadow : 0U;
            if (waterDescriptor != WaterShaderProbe::kUnknownDescriptor) {
                constexpr auto kMaximumEncodedWaterDescriptor =
                    (1U << kShaderClassWaterDescriptorBits) - 1U;
                const auto encoded = waterDescriptor + 1U;
                if (encoded <= kMaximumEncodedWaterDescriptor) {
                    classification |= encoded <<
                        kShaderClassWaterDescriptorShift;
                }
            }
            if (parallaxContract >= 0) {
                classification |=
                    (static_cast<std::uint32_t>(parallaxContract) + 1U) <<
                    kShaderClassParallaxShift;
            }
            shaderClassifications.record(*shader, classification);
            return result;
        }

        HRESULT STDMETHODCALLTYPE hookCreateComputeShader(
            ID3D11Device* device,
            const void* bytecode,
            const SIZE_T bytecodeLength,
            ID3D11ClassLinkage* classLinkage,
            ID3D11ComputeShader** shader) noexcept
        {
            const auto original = originalCreateComputeShader;
            if (!original) {
                return E_UNEXPECTED;
            }
            const auto selection = native_visuals::selectNativeComputeShader(
                bytecode,
                static_cast<std::size_t>(bytecodeLength));
            if (selection.targeted()) {
                nativeSaoReplacementAttempts.fetch_add(
                    1, std::memory_order_relaxed);
            }
            auto result = original(
                device,
                selection.replacementReady ? selection.data : bytecode,
                selection.replacementReady ? selection.size : bytecodeLength,
                classLinkage,
                shader);
            if (FAILED(result) && selection.replacementReady) {
                nativeSaoFallbacks.fetch_add(1, std::memory_order_relaxed);
                result = original(
                    device,
                    bytecode,
                    bytecodeLength,
                    classLinkage,
                    shader);
            } else if (SUCCEEDED(result) && selection.replacementReady) {
                nativeSaoReplacements.fetch_add(1, std::memory_order_relaxed);
            } else if (selection.targeted()) {
                nativeSaoFallbacks.fetch_add(1, std::memory_order_relaxed);
            }
            return result;
        }

        [[nodiscard]] RuntimeActivitySnapshot synchronizeRuntimeActivity(
            ID3D11DeviceContext* context,
            RuntimeActivitySnapshot activity) noexcept
        {
            if (activity.transitions == 0 ||
                !methodHooksActive.load(std::memory_order_acquire) ||
                insideRGameLutReplacement ||
                context != capturedImmediateContext.load(
                               std::memory_order_acquire)) {
                return activity;
            }

            const auto transitions = consumeRuntimeActivityTransitions();
            if ((transitions & kRuntimeActivityEffects) != 0) {
                immediateRGameLutBound = false;
                rGameLutShaderBound.store(false, std::memory_order_release);
                rGameLutDrawPending.store(false, std::memory_order_release);
            }
            if ((transitions &
                    (kRuntimeActivityEffects | kRuntimeActivityDFLight)) !=
                0) {
                immediateDFLightBound = false;
                (void)DFLightCapture::get().observeShaderBound(nullptr);
            }
            if ((transitions & kRuntimeActivityEffects) != 0) {
                immediateWaterBound = false;
                immediateFocusShadowBound = false;
                immediateWaterDescriptor =
                    WaterShaderProbe::kUnknownDescriptor;
                WaterShaderProbe::get().observeShaderClassification(false);
                WaterReflectionRuntime::get().suspend(
                    context,
                    originalPSSetShader);
            }
            if ((transitions & (kRuntimeActivityEffects |
                                   kRuntimeActivityComplexParallax)) != 0) {
                immediateParallaxBound = false;
                ComplexParallaxRuntime::get().suspend(
                    context,
                    originalPSSetShader);
            }
            return runtimeActivitySnapshot();
        }

        void STDMETHODCALLTYPE hookVSSetShader(
            ID3D11DeviceContext* context,
            ID3D11VertexShader* shader,
            ID3D11ClassInstance* const* classInstances,
            const UINT classInstanceCount) noexcept
        {
            const auto original = originalVSSetShader;
            if (!original) {
                return;
            }
            original(
                context,
                native_visuals::SslrRuntime::get().selectVertexShader(shader),
                classInstances,
                classInstanceCount);
        }

        void STDMETHODCALLTYPE hookPSSetShader(
            ID3D11DeviceContext* context,
            ID3D11PixelShader* shader,
            ID3D11ClassInstance* const* classInstances,
            const UINT classInstanceCount) noexcept
        {
            const auto original = originalPSSetShader;
            if (!original) {
                return;
            }
            const auto sslrSelection =
                native_visuals::SslrRuntime::get().selectPixelShader(shader);
            auto* selectedShader = sslrSelection.shader;
            activeSslrRaytrace = sslrSelection.raytrace;
            activeFixedSslrRaytrace = sslrSelection.fixedRaytrace;
            auto activity = runtimeActivitySnapshot();
            if (!activity.allows(kRuntimeActivityEffects) &&
                activity.transitions == 0) {
                original(
                    context,
                    selectedShader,
                    classInstances,
                    classInstanceCount);
                return;
            }
            if (methodHooksActive.load(std::memory_order_acquire) &&
                !insideRGameLutReplacement &&
                context == capturedImmediateContext.load(
                               std::memory_order_acquire)) {
                activity = synchronizeRuntimeActivity(context, activity);
                if (activity.allows(kRuntimeActivityEffects)) {
                    ++pendingShaderBindCalls;
                    const auto classification =
                        shaderClassifications.lookup(shader);
                    if (classification.found) {
                        ++pendingShaderClassificationHits;
                    } else {
                        ++pendingShaderClassificationMisses;
                    }
                    if (activity.allows(kRuntimeActivityDFLight)) {
                        if (classification.found) {
                            const auto target = classification.dflight();
                            if (target != immediateDFLightBound) {
                                DFLightCapture::get().
                                    observeShaderClassification(target);
                                immediateDFLightBound = target;
                            }
                        } else {
                            immediateDFLightBound = DFLightCapture::get().
                                observeShaderBound(shader);
                        }
                    }
                    immediateFocusShadowBound = classification.found &&
                        classification.focusShadow();
                    if (classification.found) {
                        const auto waterTarget = classification.water();
                        const auto waterDescriptor =
                            classification.waterDescriptor();
                        if (waterTarget != immediateWaterBound ||
                            (waterTarget && waterDescriptor !=
                                    immediateWaterDescriptor)) {
                            WaterShaderProbe::get().
                                observeShaderClassification(
                                    waterTarget,
                                    waterDescriptor);
                            immediateWaterBound = waterTarget;
                            immediateWaterDescriptor = waterTarget ?
                                waterDescriptor :
                                WaterShaderProbe::kUnknownDescriptor;
                        }
                    }
                    if (activity.allows(
                            kRuntimeActivityComplexParallax)) {
                        const auto contract = classification.found ?
                            classification.parallaxContract() :
                            kUnclassifiedParallaxContract;
                        const auto target = contract >= 0;
                        if (!classification.found || target ||
                            immediateParallaxBound) {
                            selectedShader = ComplexParallaxRuntime::get().
                                selectShader(
                                    context,
                                    selectedShader,
                                    classInstanceCount,
                                    contract);
                        }
                        immediateParallaxBound = classification.found ?
                            target : true;
                    }
                    const auto waterDescriptor = classification.found ?
                        classification.waterDescriptor() :
                        WaterShaderProbe::kUnknownDescriptor;
                    if ((classification.found && classification.water()) ||
                        WaterReflectionRuntime::get().selectionActive()) {
                        selectedShader = WaterReflectionRuntime::get().
                            selectShader(
                                context,
                                selectedShader,
                                classInstanceCount,
                                waterDescriptor);
                    }
                    const auto target = classification.found ?
                        classification.rGameLut() :
                        isTaggedRGameLutShader(shader);
                    if (target != immediateRGameLutBound) {
                        immediateRGameLutBound = target;
                        rGameLutShaderBound.store(
                            target,
                            std::memory_order_release);
                        rGameLutDrawPending.store(
                            target,
                            std::memory_order_release);
                    } else if (target) {
                        rGameLutDrawPending.store(
                            true,
                            std::memory_order_release);
                    }
                    if (target) {
                        targetShaderBinds.fetch_add(
                            1,
                            std::memory_order_relaxed);
                    }
                }
            }
            original(
                context,
                selectedShader,
                classInstances,
                classInstanceCount);
        }

        enum class TargetDrawFamily : std::uint8_t
        {
            kDrawIndexed,
            kDraw,
            kDrawIndexedInstanced,
            kDrawInstanced
        };

        struct TargetDrawCapture final
        {
            Microsoft::WRL::ComPtr<ID3D11Texture2D> sourceTexture;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> destinationTexture;
            bool selected{};
            bool resourcesReady{};
        };

        [[nodiscard]] TargetDrawCapture beginTargetDraw(
            ID3D11DeviceContext* context,
            const TargetDrawFamily family,
            const RuntimeActivitySnapshot activity) noexcept
        {
            TargetDrawCapture capture{};
            if (methodHooksActive.load(std::memory_order_acquire) &&
                !insideRGameLutReplacement &&
                context == capturedImmediateContext.load(
                               std::memory_order_acquire) &&
                activity.allows(kRuntimeActivityDFLight)) {
                DFLightCapture::get().captureBoundState(context);
            }
            if (!methodHooksActive.load(std::memory_order_acquire) ||
                insideRGameLutReplacement ||
                context != capturedImmediateContext.load(
                               std::memory_order_acquire) ||
                !rGameLutShaderBound.load(std::memory_order_acquire) ||
                !rGameLutDrawPending.exchange(
                    false,
                    std::memory_order_acq_rel)) {
                return capture;
            }

            capture.selected = true;
            targetDraws.fetch_add(1, std::memory_order_relaxed);
            switch (family) {
            case TargetDrawFamily::kDrawIndexed:
                targetDrawIndexedCalls.fetch_add(
                    1,
                    std::memory_order_relaxed);
                break;
            case TargetDrawFamily::kDraw:
                targetDrawCalls.fetch_add(1, std::memory_order_relaxed);
                break;
            case TargetDrawFamily::kDrawIndexedInstanced:
                targetDrawIndexedInstancedCalls.fetch_add(
                    1,
                    std::memory_order_relaxed);
                break;
            case TargetDrawFamily::kDrawInstanced:
                targetDrawInstancedCalls.fetch_add(
                    1,
                    std::memory_order_relaxed);
                break;
            }
            capture.resourcesReady = captureColorFilterTextures(
                context,
                capture.sourceTexture,
                capture.destinationTexture);
            return capture;
        }

        void completeTargetDraw(const TargetDrawCapture& capture) noexcept
        {
            if (!capture.selected) {
                return;
            }
            flushShaderBindTelemetry();
            ComplexParallaxRuntime::get().finishFrame();
            if (!capture.resourcesReady) {
                resourceCaptureFailures.fetch_add(
                    1,
                    std::memory_order_relaxed);
                return;
            }

            replacementAttempts.fetch_add(1, std::memory_order_relaxed);
            const ReplacementScope replacementScope;
            switch (profile::ProfileRuntime::get().replaceColorFilter(
                capture.sourceTexture.Get(),
                capture.destinationTexture.Get())) {
            case profile::ColorFilterReplacementResult::kBypassed:
                replacementBypasses.fetch_add(1, std::memory_order_relaxed);
                break;
            case profile::ColorFilterReplacementResult::kReplaced:
                replacements.fetch_add(1, std::memory_order_relaxed);
                break;
            case profile::ColorFilterReplacementResult::kFallback:
                replacementFallbacks.fetch_add(
                    1,
                    std::memory_order_relaxed);
                break;
            }
        }

        [[nodiscard]] ScopedComplexParallaxDraw beginComplexParallaxDraw(
            ID3D11DeviceContext* context,
            const RuntimeActivitySnapshot activity) noexcept
        {
            if (!methodHooksActive.load(std::memory_order_acquire) ||
                insideRGameLutReplacement ||
                !activity.allows(kRuntimeActivityComplexParallax) ||
                context != capturedImmediateContext.load(
                               std::memory_order_acquire)) {
                return {};
            }
            return ComplexParallaxRuntime::get().beginDraw(
                context,
                originalPSSetShader);
        }

        [[nodiscard]] ScopedWaterReflectionDraw beginWaterReflectionDraw(
            ID3D11DeviceContext* context,
            const RuntimeActivitySnapshot activity) noexcept
        {
            if (!methodHooksActive.load(std::memory_order_acquire) ||
                insideRGameLutReplacement ||
                !activity.allows(kRuntimeActivityEffects) ||
                context != capturedImmediateContext.load(
                               std::memory_order_acquire)) {
                return {};
            }
            return WaterReflectionRuntime::get().beginDraw(
                context,
                originalPSSetShader);
        }

        [[nodiscard]] native_visuals::ScopedFocusShadowMapBinding
            beginFocusShadowDraw(ID3D11DeviceContext* context) noexcept
        {
            const auto enabled = context &&
                control::RuntimeControl::get().focusShadowsEnabled();
            if (enabled) {
                ID3D11DepthStencilView* depthTarget{};
                context->OMGetRenderTargets(0, nullptr, &depthTarget);
                native_visuals::observeExactFocusShadowMapTarget(
                    depthTarget);
                if (depthTarget) {
                    depthTarget->Release();
                }
            }
            return native_visuals::ScopedFocusShadowMapBinding(
                context,
                enabled && immediateFocusShadowBound);
        }

        void STDMETHODCALLTYPE hookDrawIndexed(
            ID3D11DeviceContext* context,
            const UINT indexCount,
            const UINT startIndexLocation,
            const INT baseVertexLocation) noexcept
        {
            const auto original = originalDrawIndexed;
            if (!original) {
                return;
            }
            auto activity = synchronizeRuntimeActivity(
                context,
                runtimeActivitySnapshot());
            if (!activity.allows(kRuntimeActivityEffects)) {
                original(
                    context,
                    indexCount,
                    startIndexLocation,
                    baseVertexLocation);
                return;
            }
            WaterShaderProbe::get().captureBoundState(
                context,
                WaterDrawFamily::kDrawIndexed,
                indexCount,
                1);
            const auto capture = beginTargetDraw(
                context,
                TargetDrawFamily::kDrawIndexed,
                activity);
            {
                native_visuals::ScopedSslrWorldRadianceDraw sslrWorld(
                    context,
                    activeSslrRaytrace,
                    activeFixedSslrRaytrace);
                auto parallaxDraw = beginComplexParallaxDraw(
                    context,
                    activity);
                auto waterDraw = beginWaterReflectionDraw(context, activity);
                auto focusShadowDraw = beginFocusShadowDraw(context);
                original(
                    context,
                    indexCount,
                    startIndexLocation,
                    baseVertexLocation);
                sslrWorld.finish();
            }
            completeTargetDraw(capture);
        }

        void STDMETHODCALLTYPE hookDraw(
            ID3D11DeviceContext* context,
            const UINT vertexCount,
            const UINT startVertexLocation) noexcept
        {
            const auto original = originalDraw;
            if (!original) {
                return;
            }
            auto activity = synchronizeRuntimeActivity(
                context,
                runtimeActivitySnapshot());
            if (!activity.allows(kRuntimeActivityEffects)) {
                original(context, vertexCount, startVertexLocation);
                return;
            }
            WaterShaderProbe::get().captureBoundState(
                context,
                WaterDrawFamily::kDraw,
                vertexCount,
                1);
            const auto capture = beginTargetDraw(
                context,
                TargetDrawFamily::kDraw,
                activity);
            {
                native_visuals::ScopedSslrWorldRadianceDraw sslrWorld(
                    context,
                    activeSslrRaytrace,
                    activeFixedSslrRaytrace);
                auto parallaxDraw = beginComplexParallaxDraw(
                    context,
                    activity);
                auto waterDraw = beginWaterReflectionDraw(context, activity);
                auto focusShadowDraw = beginFocusShadowDraw(context);
                original(context, vertexCount, startVertexLocation);
                sslrWorld.finish();
            }
            completeTargetDraw(capture);
        }

        void STDMETHODCALLTYPE hookDrawIndexedInstanced(
            ID3D11DeviceContext* context,
            const UINT indexCountPerInstance,
            const UINT instanceCount,
            const UINT startIndexLocation,
            const INT baseVertexLocation,
            const UINT startInstanceLocation) noexcept
        {
            const auto original = originalDrawIndexedInstanced;
            if (!original) {
                return;
            }
            auto activity = synchronizeRuntimeActivity(
                context,
                runtimeActivitySnapshot());
            if (!activity.allows(kRuntimeActivityEffects)) {
                original(
                    context,
                    indexCountPerInstance,
                    instanceCount,
                    startIndexLocation,
                    baseVertexLocation,
                    startInstanceLocation);
                return;
            }
            WaterShaderProbe::get().captureBoundState(
                context,
                WaterDrawFamily::kDrawIndexedInstanced,
                indexCountPerInstance,
                instanceCount);
            const auto capture = beginTargetDraw(
                context,
                TargetDrawFamily::kDrawIndexedInstanced,
                activity);
            {
                native_visuals::ScopedSslrWorldRadianceDraw sslrWorld(
                    context,
                    activeSslrRaytrace,
                    activeFixedSslrRaytrace);
                auto parallaxDraw = beginComplexParallaxDraw(
                    context,
                    activity);
                auto waterDraw = beginWaterReflectionDraw(context, activity);
                auto focusShadowDraw = beginFocusShadowDraw(context);
                original(
                    context,
                    indexCountPerInstance,
                    instanceCount,
                    startIndexLocation,
                    baseVertexLocation,
                    startInstanceLocation);
                sslrWorld.finish();
            }
            completeTargetDraw(capture);
        }

        void STDMETHODCALLTYPE hookDrawInstanced(
            ID3D11DeviceContext* context,
            const UINT vertexCountPerInstance,
            const UINT instanceCount,
            const UINT startVertexLocation,
            const UINT startInstanceLocation) noexcept
        {
            const auto original = originalDrawInstanced;
            if (!original) {
                return;
            }
            auto activity = synchronizeRuntimeActivity(
                context,
                runtimeActivitySnapshot());
            if (!activity.allows(kRuntimeActivityEffects)) {
                original(
                    context,
                    vertexCountPerInstance,
                    instanceCount,
                    startVertexLocation,
                    startInstanceLocation);
                return;
            }
            WaterShaderProbe::get().captureBoundState(
                context,
                WaterDrawFamily::kDrawInstanced,
                vertexCountPerInstance,
                instanceCount);
            const auto capture = beginTargetDraw(
                context,
                TargetDrawFamily::kDrawInstanced,
                activity);
            {
                native_visuals::ScopedSslrWorldRadianceDraw sslrWorld(
                    context,
                    activeSslrRaytrace,
                    activeFixedSslrRaytrace);
                auto parallaxDraw = beginComplexParallaxDraw(
                    context,
                    activity);
                auto waterDraw = beginWaterReflectionDraw(context, activity);
                auto focusShadowDraw = beginFocusShadowDraw(context);
                original(
                    context,
                    vertexCountPerInstance,
                    instanceCount,
                    startVertexLocation,
                    startInstanceLocation);
                sslrWorld.finish();
            }
            completeTargetDraw(capture);
        }

        [[nodiscard]] bool disableHook(void* target) noexcept
        {
            if (!target) {
                return true;
            }
            const auto status = MH_DisableHook(target);
            return status == MH_OK || status == MH_ERROR_DISABLED ||
                status == MH_ERROR_NOT_CREATED;
        }

        void rollbackMethodHooks(
            const bool createVertexCreated,
            const bool createCreated,
            const bool computeCreated,
            const bool vertexBindCreated,
            const bool bindCreated,
            const bool drawIndexedCreated,
            const bool drawCreated,
            const bool drawIndexedInstancedCreated,
            const bool drawInstancedCreated) noexcept
        {
            methodHooksActive.store(false, std::memory_order_release);
            rGameLutShaderBound.store(false, std::memory_order_release);
            rGameLutDrawPending.store(false, std::memory_order_release);
            immediateWaterBound = false;
            immediateFocusShadowBound = false;
            immediateWaterDescriptor =
                WaterShaderProbe::kUnknownDescriptor;
            WaterShaderProbe::get().observeShaderClassification(false);
            const auto disabled = (!createVertexCreated ||
                                      disableHook(createVertexShaderTarget)) &&
                (!createCreated ||
                                      disableHook(createPixelShaderTarget)) &&
                (!computeCreated || disableHook(createComputeShaderTarget)) &&
                (!vertexBindCreated || disableHook(vertexShaderBindTarget)) &&
                (!bindCreated || disableHook(pixelShaderBindTarget)) &&
                (!drawIndexedCreated || disableHook(drawIndexedTarget)) &&
                (!drawCreated || disableHook(drawTarget)) &&
                (!drawIndexedInstancedCreated ||
                 disableHook(drawIndexedInstancedTarget)) &&
                (!drawInstancedCreated || disableHook(drawInstancedTarget));
            if (!disabled) {
                logging::critical(
                    "RGameLUT D3D11 detour rollback could not prove all hooks disabled; resident callbacks remain strict pass-through.");
                return;
            }
            if (createVertexCreated) {
                (void)MH_RemoveHook(createVertexShaderTarget);
            }
            if (createCreated) {
                (void)MH_RemoveHook(createPixelShaderTarget);
            }
            if (computeCreated) {
                (void)MH_RemoveHook(createComputeShaderTarget);
            }
            if (vertexBindCreated) {
                (void)MH_RemoveHook(vertexShaderBindTarget);
            }
            if (bindCreated) {
                (void)MH_RemoveHook(pixelShaderBindTarget);
            }
            if (drawIndexedCreated) {
                (void)MH_RemoveHook(drawIndexedTarget);
            }
            if (drawCreated) {
                (void)MH_RemoveHook(drawTarget);
            }
            if (drawIndexedInstancedCreated) {
                (void)MH_RemoveHook(drawIndexedInstancedTarget);
            }
            if (drawInstancedCreated) {
                (void)MH_RemoveHook(drawInstancedTarget);
            }
            originalCreateVertexShader = nullptr;
            originalCreatePixelShader = nullptr;
            originalCreateComputeShader = nullptr;
            originalVSSetShader = nullptr;
            originalPSSetShader = nullptr;
            originalDrawIndexed = nullptr;
            originalDraw = nullptr;
            originalDrawIndexedInstanced = nullptr;
            originalDrawInstanced = nullptr;
            createVertexShaderTarget = nullptr;
            createPixelShaderTarget = nullptr;
            createComputeShaderTarget = nullptr;
            vertexShaderBindTarget = nullptr;
            pixelShaderBindTarget = nullptr;
            drawIndexedTarget = nullptr;
            drawTarget = nullptr;
            drawIndexedInstancedTarget = nullptr;
            drawInstancedTarget = nullptr;
            createVertexShaderPatch = {};
            createPixelShaderPatch = {};
            createComputeShaderPatch = {};
            vertexShaderBindPatch = {};
            pixelShaderBindPatch = {};
            drawIndexedPatch = {};
            drawPatch = {};
            drawIndexedInstancedPatch = {};
            drawInstancedPatch = {};
        }

        [[nodiscard]] bool createMethodHook(
            void* target,
            void* replacement,
            void*& trampoline) noexcept
        {
            const auto status = MH_CreateHook(
                target,
                replacement,
                &trampoline);
            return status == MH_OK && isExecutableAddress(trampoline);
        }

        [[nodiscard]] bool installDeviceMethodHooks(
            ID3D11Device* device,
            ID3D11DeviceContext* immediateContext) noexcept
        {
            if (!device || !immediateContext) {
                return false;
            }
            auto** deviceVtable = *reinterpret_cast<void***>(device);
            auto** contextVtable =
                *reinterpret_cast<void***>(immediateContext);
            if (!isReadableRange(
                    deviceVtable,
                    (kCreateComputeShaderVtableIndex + 1) * sizeof(void*)) ||
                !isReadableRange(
                    contextVtable,
                    (kDrawInstancedVtableIndex + 1) * sizeof(void*))) {
                logging::critical(
                    "RGameLUT D3D11 method tables failed the readable-range gate.");
                return false;
            }

            createVertexShaderTarget =
                deviceVtable[kCreateVertexShaderVtableIndex];
            createPixelShaderTarget =
                deviceVtable[kCreatePixelShaderVtableIndex];
            createComputeShaderTarget =
                deviceVtable[kCreateComputeShaderVtableIndex];
            vertexShaderBindTarget = contextVtable[kVSSetShaderVtableIndex];
            pixelShaderBindTarget = contextVtable[kPSSetShaderVtableIndex];
            drawIndexedTarget = contextVtable[kDrawIndexedVtableIndex];
            drawTarget = contextVtable[kDrawVtableIndex];
            drawIndexedInstancedTarget =
                contextVtable[kDrawIndexedInstancedVtableIndex];
            drawInstancedTarget = contextVtable[kDrawInstancedVtableIndex];
            const auto d3d11 = GetModuleHandleW(L"d3d11.dll");
            const std::array targets{
                createVertexShaderTarget,
                createPixelShaderTarget,
                createComputeShaderTarget,
                vertexShaderBindTarget,
                pixelShaderBindTarget,
                drawIndexedTarget,
                drawTarget,
                drawIndexedInstancedTarget,
                drawInstancedTarget,
            };
            for (const auto* target : targets) {
                if (!isExecutableAddress(target) ||
                    !addressBelongsToModule(target, d3d11)) {
                    logging::critical(
                        "RGameLUT D3D11 method identity gate failed for target={}.",
                        target);
                    return false;
                }
            }

            const auto initializeStatus = MH_Initialize();
            if (initializeStatus != MH_OK &&
                initializeStatus != MH_ERROR_ALREADY_INITIALIZED) {
                logging::critical(
                    "RGameLUT MinHook initialization failed: {} ({}).",
                    MH_StatusToString(initializeStatus),
                    static_cast<int>(initializeStatus));
                return false;
            }

            bool createVertexCreated{};
            bool createCreated{};
            bool computeCreated{};
            bool vertexBindCreated{};
            bool bindCreated{};
            bool drawIndexedCreated{};
            bool drawCreated{};
            bool drawIndexedInstancedCreated{};
            bool drawInstancedCreated{};
            void* trampoline{};
            if (!createMethodHook(
                    createVertexShaderTarget,
                    reinterpret_cast<void*>(&hookCreateVertexShader),
                    trampoline)) {
                rollbackMethodHooks(
                    false,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false);
                return false;
            }
            createVertexCreated = true;
            originalCreateVertexShader =
                reinterpret_cast<CreateVertexShaderFunction>(trampoline);

            trampoline = nullptr;
            if (!createMethodHook(
                    createPixelShaderTarget,
                    reinterpret_cast<void*>(&hookCreatePixelShader),
                    trampoline)) {
                rollbackMethodHooks(
                    createVertexCreated,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false);
                return false;
            }
            createCreated = true;
            originalCreatePixelShader =
                reinterpret_cast<CreatePixelShaderFunction>(trampoline);

            trampoline = nullptr;
            if (!createMethodHook(
                    createComputeShaderTarget,
                    reinterpret_cast<void*>(&hookCreateComputeShader),
                    trampoline)) {
                rollbackMethodHooks(
                    createVertexCreated,
                    createCreated,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false);
                return false;
            }
            computeCreated = true;
            originalCreateComputeShader =
                reinterpret_cast<CreateComputeShaderFunction>(trampoline);

            trampoline = nullptr;
            if (!createMethodHook(
                    vertexShaderBindTarget,
                    reinterpret_cast<void*>(&hookVSSetShader),
                    trampoline)) {
                rollbackMethodHooks(
                    createVertexCreated,
                    createCreated,
                    computeCreated,
                    false,
                    false,
                    false,
                    false,
                    false,
                    false);
                return false;
            }
            vertexBindCreated = true;
            originalVSSetShader =
                reinterpret_cast<VSSetShaderFunction>(trampoline);

            trampoline = nullptr;
            if (!createMethodHook(
                    pixelShaderBindTarget,
                    reinterpret_cast<void*>(&hookPSSetShader),
                    trampoline)) {
                rollbackMethodHooks(
                    createVertexCreated,
                    createCreated,
                    computeCreated,
                    vertexBindCreated,
                    false,
                    false,
                    false,
                    false,
                    false);
                return false;
            }
            bindCreated = true;
            originalPSSetShader =
                reinterpret_cast<PSSetShaderFunction>(trampoline);

            trampoline = nullptr;
            if (!createMethodHook(
                    drawIndexedTarget,
                    reinterpret_cast<void*>(&hookDrawIndexed),
                    trampoline)) {
                rollbackMethodHooks(
                    createVertexCreated,
                    createCreated,
                    computeCreated,
                    vertexBindCreated,
                    bindCreated,
                    false,
                    false,
                    false,
                    false);
                return false;
            }
            drawIndexedCreated = true;
            originalDrawIndexed =
                reinterpret_cast<DrawIndexedFunction>(trampoline);

            trampoline = nullptr;
            if (!createMethodHook(
                    drawTarget,
                    reinterpret_cast<void*>(&hookDraw),
                    trampoline)) {
                rollbackMethodHooks(
                    createVertexCreated,
                    createCreated,
                    computeCreated,
                    vertexBindCreated,
                    bindCreated,
                    drawIndexedCreated,
                    false,
                    false,
                    false);
                return false;
            }
            drawCreated = true;
            originalDraw = reinterpret_cast<DrawFunction>(trampoline);

            trampoline = nullptr;
            if (!createMethodHook(
                    drawIndexedInstancedTarget,
                    reinterpret_cast<void*>(&hookDrawIndexedInstanced),
                    trampoline)) {
                rollbackMethodHooks(
                    createVertexCreated,
                    createCreated,
                    computeCreated,
                    vertexBindCreated,
                    bindCreated,
                    drawIndexedCreated,
                    drawCreated,
                    false,
                    false);
                return false;
            }
            drawIndexedInstancedCreated = true;
            originalDrawIndexedInstanced =
                reinterpret_cast<DrawIndexedInstancedFunction>(trampoline);

            trampoline = nullptr;
            if (!createMethodHook(
                    drawInstancedTarget,
                    reinterpret_cast<void*>(&hookDrawInstanced),
                    trampoline)) {
                rollbackMethodHooks(
                    createVertexCreated,
                    createCreated,
                    computeCreated,
                    vertexBindCreated,
                    bindCreated,
                    drawIndexedCreated,
                    drawCreated,
                    drawIndexedInstancedCreated,
                    false);
                return false;
            }
            drawInstancedCreated = true;
            originalDrawInstanced =
                reinterpret_cast<DrawInstancedFunction>(trampoline);

            const std::array createdTargets{
                createVertexShaderTarget,
                createPixelShaderTarget,
                createComputeShaderTarget,
                vertexShaderBindTarget,
                pixelShaderBindTarget,
                drawIndexedTarget,
                drawTarget,
                drawIndexedInstancedTarget,
                drawInstancedTarget,
            };
            for (const auto* target : createdTargets) {
                const auto status = MH_QueueEnableHook(
                    const_cast<void*>(target));
                if (status != MH_OK) {
                    logging::critical(
                        "RGameLUT D3D11 detour queue failed: {} ({}).",
                        MH_StatusToString(status),
                        static_cast<int>(status));
                    rollbackMethodHooks(
                        createVertexCreated,
                        createCreated,
                        computeCreated,
                        vertexBindCreated,
                        bindCreated,
                        drawIndexedCreated,
                        drawCreated,
                        drawIndexedInstancedCreated,
                        drawInstancedCreated);
                    return false;
                }
            }
            const auto applyStatus = MH_ApplyQueued();
            if (applyStatus != MH_OK ||
                !captureMinHookPatchIdentity(
                    createVertexShaderTarget,
                    createVertexShaderPatch) ||
                !captureMinHookPatchIdentity(
                    createPixelShaderTarget,
                    createPixelShaderPatch) ||
                !captureMinHookPatchIdentity(
                    createComputeShaderTarget,
                    createComputeShaderPatch) ||
                !captureMinHookPatchIdentity(
                    vertexShaderBindTarget,
                    vertexShaderBindPatch) ||
                !captureMinHookPatchIdentity(
                    pixelShaderBindTarget,
                    pixelShaderBindPatch) ||
                !captureMinHookPatchIdentity(
                    drawIndexedTarget,
                    drawIndexedPatch) ||
                !captureMinHookPatchIdentity(drawTarget, drawPatch) ||
                !captureMinHookPatchIdentity(
                    drawIndexedInstancedTarget,
                    drawIndexedInstancedPatch) ||
                !captureMinHookPatchIdentity(
                    drawInstancedTarget,
                    drawInstancedPatch)) {
                logging::critical(
                    "RGameLUT D3D11 detour activation/identity validation failed: {} ({}).",
                    MH_StatusToString(applyStatus),
                    static_cast<int>(applyStatus));
                rollbackMethodHooks(
                    createVertexCreated,
                    createCreated,
                    computeCreated,
                    vertexBindCreated,
                    bindCreated,
                    drawIndexedCreated,
                    drawCreated,
                    drawIndexedInstancedCreated,
                    drawInstancedCreated);
                return false;
            }

            capturedImmediateContext.store(
                immediateContext,
                std::memory_order_release);
            immediateRGameLutBound = false;
            immediateDFLightBound = false;
            immediateParallaxBound = false;
            rGameLutShaderBound.store(false, std::memory_order_release);
            rGameLutDrawPending.store(false, std::memory_order_release);
            methodHooksActive.store(true, std::memory_order_release);
            if (!native_visuals::installWorldFrustumFix()) {
                logging::critical(
                    "Verified main-world frustum extension failed closed; camera projection remains stock.");
            }
            if (!native_visuals::SslrRuntime::get().initializeWorldRadiance(
                    device,
                    immediateContext)) {
                logging::critical(
                    "Native SSLR world-radiance fallback initialization failed closed; corrected current-eye SSLR remains available.");
            }
            logging::info(
                "Installed validated D3D11 method detours: CreateVertexShader={}, CreatePixelShader={}, CreateComputeShader={}, VSSetShader={}, PSSetShader={}, DrawIndexed={}, Draw={}, DrawIndexedInstanced={}, DrawInstanced={}.",
                createVertexShaderTarget,
                createPixelShaderTarget,
                createComputeShaderTarget,
                vertexShaderBindTarget,
                pixelShaderBindTarget,
                drawIndexedTarget,
                drawTarget,
                drawIndexedInstancedTarget,
                drawInstancedTarget);
            return true;
        }

        HRESULT WINAPI hookCreateDeviceAndSwapChain(
            IDXGIAdapter* adapter,
            const D3D_DRIVER_TYPE driverType,
            HMODULE software,
            const UINT flags,
            const D3D_FEATURE_LEVEL* featureLevels,
            const UINT featureLevelCount,
            const UINT sdkVersion,
            const DXGI_SWAP_CHAIN_DESC* swapChainDescription,
            IDXGISwapChain** swapChain,
            ID3D11Device** device,
            D3D_FEATURE_LEVEL* selectedFeatureLevel,
            ID3D11DeviceContext** immediateContext) noexcept
        {
            deviceCreationCalls.fetch_add(1, std::memory_order_relaxed);
            const auto original = originalCreateDeviceAndSwapChain;
            if (!original) {
                return E_UNEXPECTED;
            }
            const auto result = original(
                adapter,
                driverType,
                software,
                flags,
                featureLevels,
                featureLevelCount,
                sdkVersion,
                swapChainDescription,
                swapChain,
                device,
                selectedFeatureLevel,
                immediateContext);
            if (FAILED(result) || !device || !*device ||
                !immediateContext || !*immediateContext) {
                return result;
            }

            auto expected = false;
            if (!deviceCaptured.compare_exchange_strong(
                    expected,
                    true,
                    std::memory_order_acq_rel)) {
                return result;
            }
            if (!installDeviceMethodHooks(*device, *immediateContext)) {
                logging::critical(
                    "D3D11 device was captured, but the verified RGameLUT method hooks failed closed; native color filtering remains active.");
                return result;
            }
            logging::info(
                "RGameLUT shader interception activated on Fallout4VR's first D3D11 immediate context.");
            return result;
        }
    }

    RGameLutHookResult installEarlyRGameLutHook() noexcept
    {
        if (deviceCreationImportInstalled.load(std::memory_order_acquire)) {
            return {
                .verdict = RGameLutHookVerdict::kAlreadyInstalled,
                .importCell = reinterpret_cast<std::uintptr_t>(
                    deviceCreationImportCell),
            };
        }

        auto** import = findMainModuleImport(
            "d3d11.dll",
            "D3D11CreateDeviceAndSwapChain");
        if (!import) {
            return {
                .verdict = RGameLutHookVerdict::kImportNotFound,
            };
        }
        const auto d3d11 = GetModuleHandleW(L"d3d11.dll");
        const auto exported = d3d11 ? GetProcAddress(
            d3d11,
            "D3D11CreateDeviceAndSwapChain") : nullptr;
        if (!exported || *import != exported ||
            !isExecutableAddress(exported) ||
            !addressBelongsToModule(exported, d3d11)) {
            return {
                .verdict = RGameLutHookVerdict::kImportIdentityMismatch,
                .importCell = reinterpret_cast<std::uintptr_t>(import),
            };
        }

        originalCreateDeviceAndSwapChain =
            reinterpret_cast<D3D11CreateDeviceAndSwapChainFunction>(exported);
        if (!patchPointer(
                import,
                exported,
                reinterpret_cast<void*>(&hookCreateDeviceAndSwapChain))) {
            originalCreateDeviceAndSwapChain = nullptr;
            return {
                .verdict = RGameLutHookVerdict::kImportPatchFailed,
                .importCell = reinterpret_cast<std::uintptr_t>(import),
            };
        }
        deviceCreationImportCell = import;
        deviceCreationImportInstalled.store(true, std::memory_order_release);
        logging::info(
            "Installed exact Fallout4VR D3D11CreateDeviceAndSwapChain import hook for ENB RGameLUT interception.");
        return {
            .verdict = RGameLutHookVerdict::kReady,
            .importCell = reinterpret_cast<std::uintptr_t>(import),
        };
    }

    void reportRGameLutHookStatus() noexcept
    {
        native_visuals::SslrRuntime::get().reportStatus();
        ComplexParallaxRuntime::get().reportStatus();
        WaterReflectionRuntime::get().reportStatus();
        WaterShaderProbe::get().reportStatus();
        const auto wasActive =
            methodHooksActive.load(std::memory_order_acquire);
        if (wasActive &&
            (!detourPatchOwned(
                 createVertexShaderTarget,
                 createVertexShaderPatch) ||
             !detourPatchOwned(
                 createPixelShaderTarget,
                 createPixelShaderPatch) ||
             !detourPatchOwned(
                 createComputeShaderTarget,
                 createComputeShaderPatch) ||
             !detourPatchOwned(
                 vertexShaderBindTarget,
                 vertexShaderBindPatch) ||
             !detourPatchOwned(
                 pixelShaderBindTarget,
                 pixelShaderBindPatch) ||
             !detourPatchOwned(drawIndexedTarget, drawIndexedPatch) ||
             !detourPatchOwned(drawTarget, drawPatch) ||
             !detourPatchOwned(
                 drawIndexedInstancedTarget,
                 drawIndexedInstancedPatch) ||
             !detourPatchOwned(
                 drawInstancedTarget,
                 drawInstancedPatch))) {
            methodHooksActive.store(false, std::memory_order_release);
            rGameLutShaderBound.store(false, std::memory_order_release);
            rGameLutDrawPending.store(false, std::memory_order_release);
            immediateWaterBound = false;
            immediateFocusShadowBound = false;
            immediateWaterDescriptor =
                WaterShaderProbe::kUnknownDescriptor;
            WaterShaderProbe::get().observeShaderClassification(false);
            hookOwnershipFailures.fetch_add(1, std::memory_order_relaxed);
            logging::critical(
                "RGameLUT D3D11 method-hook ownership changed; all resident callbacks are now strict pass-through.");
        }

        const auto serial = deviceCreationCalls.load(std::memory_order_relaxed) +
            shaderCreationCalls.load(std::memory_order_relaxed) +
            shaderBindCalls.load(std::memory_order_relaxed) +
            targetDraws.load(std::memory_order_relaxed) +
            hookOwnershipFailures.load(std::memory_order_relaxed);
        const auto previous = lastReportSerial.exchange(
            serial,
            std::memory_order_relaxed);
        const auto alreadyReported = firstStatusReported.exchange(
            true,
            std::memory_order_relaxed);
        if (alreadyReported && serial == previous) {
            return;
        }
        logging::info(
            "RGameLUT hook: active={}, deviceCreates={}, shaderCreates={}, matches={}, tagFailures={}, shaderBinds={}, classificationHits={}, classificationMisses={}, targetBinds={}, targetDraws={}, drawIndexed={}, draw={}, drawIndexedInstanced={}, drawInstanced={}, captureFailures={}, captureStage={}, sourceViewDimension={}, destinationViewDimension={}, attempts={}, bypasses={}, replacements={}, fallbacks={}, ownershipFailures={}, lastKey=0x{:08X}, source={}x{}, destination={}x{}.",
            methodHooksActive.load(std::memory_order_acquire),
            deviceCreationCalls.load(std::memory_order_relaxed),
            shaderCreationCalls.load(std::memory_order_relaxed),
            shaderMatches.load(std::memory_order_relaxed),
            shaderTagFailures.load(std::memory_order_relaxed),
            shaderBindCalls.load(std::memory_order_relaxed),
            shaderClassificationHits.load(std::memory_order_relaxed),
            shaderClassificationMisses.load(std::memory_order_relaxed),
            targetShaderBinds.load(std::memory_order_relaxed),
            targetDraws.load(std::memory_order_relaxed),
            targetDrawIndexedCalls.load(std::memory_order_relaxed),
            targetDrawCalls.load(std::memory_order_relaxed),
            targetDrawIndexedInstancedCalls.load(
                std::memory_order_relaxed),
            targetDrawInstancedCalls.load(std::memory_order_relaxed),
            resourceCaptureFailures.load(std::memory_order_relaxed),
            lastCaptureFailureStage.load(std::memory_order_relaxed),
            lastSourceViewDimension.load(std::memory_order_relaxed),
            lastDestinationViewDimension.load(std::memory_order_relaxed),
            replacementAttempts.load(std::memory_order_relaxed),
            replacementBypasses.load(std::memory_order_relaxed),
            replacements.load(std::memory_order_relaxed),
            replacementFallbacks.load(std::memory_order_relaxed),
            hookOwnershipFailures.load(std::memory_order_relaxed),
            lastMatchedShaderKey.load(std::memory_order_relaxed),
            lastSourceWidth.load(std::memory_order_relaxed),
            lastSourceHeight.load(std::memory_order_relaxed),
            lastDestinationWidth.load(std::memory_order_relaxed),
            lastDestinationHeight.load(std::memory_order_relaxed));
        const auto focus =
            native_visuals::focusShadowResourceFixSnapshot();
        logging::info(
            "Native visual ports: SAO attempts={}, replacements={}, fallbacks={}; focusShadow targets={}, views={}, createFailures={}, bindAttempts={}, binds={}, unavailable={}, restored={}.",
            nativeSaoReplacementAttempts.load(std::memory_order_relaxed),
            nativeSaoReplacements.load(std::memory_order_relaxed),
            nativeSaoFallbacks.load(std::memory_order_relaxed),
            focus.exactTargetsObserved,
            focus.viewsCreated,
            focus.createFailures,
            focus.bindingAttempts,
            focus.bindingsApplied,
            focus.bindingsUnavailable,
            focus.bindingsRestored);
        const auto nativePolicy =
            native_visuals::nativeVisualControllerSnapshot();
        const auto frustum = native_visuals::worldFrustumFixSnapshot();
        logging::info(
            "Native visual state: contract={}, monitor={}, applications={}, screenSpacePolicyApplies={}, nativePropertyRefreshes={}, screenSpaceEffectSyncPending={}, nativePropertyRefreshPending={}; worldFrustum hook={}, enabled={}, mainCalls={}, extendedCalls={}, rejectedInputs={}.",
            nativePolicy.contractValid,
            nativePolicy.monitorStarted,
            nativePolicy.policyApplications,
            nativePolicy.screenSpacePolicyApplies,
            nativePolicy.nativePropertyRefreshes,
            nativePolicy.screenSpaceEffectSyncPending,
            nativePolicy.nativePropertyRefreshPending,
            frustum.hookInstalled,
            frustum.enabled,
            frustum.mainCameraCalls,
            frustum.extendedCalls,
            frustum.rejectedInputs);
    }

    const char* rGameLutHookVerdictName(
        const RGameLutHookVerdict verdict) noexcept
    {
        switch (verdict) {
        case RGameLutHookVerdict::kReady:
            return "ready";
        case RGameLutHookVerdict::kAlreadyInstalled:
            return "already_installed";
        case RGameLutHookVerdict::kImportNotFound:
            return "import_not_found";
        case RGameLutHookVerdict::kImportIdentityMismatch:
            return "import_identity_mismatch";
        case RGameLutHookVerdict::kImportPatchFailed:
            return "import_patch_failed";
        }
        return "unknown";
    }
}
