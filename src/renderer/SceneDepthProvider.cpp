#include "PCH.h"

#include "renderer/SceneDepthProvider.h"

#include "support/Logger.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace effects_10_5::renderer
{
    namespace
    {
        // Fallout4VR.exe 1.2.72.0, unpacked image SHA-256
        // 95ABB321DD5F8E9536665D8EA0A8DC550B8A5C7878516F3A1727569844B0BBF6.
        // Raw FO4VR disassembly and an independent on-disk byte read prove
        // that this call commits the pending D3D11 graphics state. Capturing
        // OM state after the original call exposes the color RTV and its
        // paired scene DSV without changing Bethesda's render state.
        constexpr std::uintptr_t kCommitGraphicsStateRva = 0x1D9B5D0;
        constexpr std::uintptr_t kCaptureCallsiteRva = 0x1D8E84A;
        constexpr std::size_t kCallsitePrefixSize = 4;
        constexpr std::array<std::uint8_t, 5> kOriginalCaptureCall{
            0xE8, 0x81, 0xCD, 0x00, 0x00
        };
        constexpr std::array<std::uint8_t, 19>
            kCommitGraphicsStatePrologue{
                0x88, 0x54, 0x24, 0x10,
                0x88, 0x4C, 0x24, 0x08,
                0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57,
                0x48, 0x83, 0xEC, 0x50
            };
        constexpr std::array<std::uint8_t, 13> kCaptureBoundary{
            0x33, 0xD2, 0x33, 0xC9,
            0xE8, 0x81, 0xCD, 0x00, 0x00,
            0x80, 0x7B, 0x2A, 0x00
        };

        using CommitGraphicsState = void (*)(std::uint8_t, std::uint8_t);
        using Microsoft::WRL::ComPtr;

        template <std::size_t Size>
        [[nodiscard]] bool readProcessBytes(
            const std::uintptr_t address,
            std::array<std::uint8_t, Size>& output) noexcept
        {
            SIZE_T bytesRead{};
            return address != 0 &&
                ReadProcessMemory(
                    GetCurrentProcess(),
                    reinterpret_cast<const void*>(address),
                    output.data(),
                    output.size(),
                    &bytesRead) != FALSE &&
                bytesRead == output.size();
        }

        template <std::size_t Size>
        [[nodiscard]] bool matchesProcessBytes(
            const std::uintptr_t address,
            const std::array<std::uint8_t, Size>& expected) noexcept
        {
            std::array<std::uint8_t, Size> observed{};
            return readProcessBytes(address, observed) &&
                observed == expected;
        }

        [[nodiscard]] bool callTargets(
            const std::uintptr_t callsite,
            const std::uintptr_t expectedTarget) noexcept
        {
            std::array<std::uint8_t, 5> instruction{};
            if (!readProcessBytes(callsite, instruction) ||
                instruction[0] != 0xE8) {
                return false;
            }
            std::int32_t displacement{};
            std::memcpy(
                &displacement,
                instruction.data() + 1,
                sizeof(displacement));
            const auto target = static_cast<std::uintptr_t>(
                static_cast<std::intptr_t>(callsite + instruction.size()) +
                displacement);
            return target == expectedTarget;
        }

        [[nodiscard]] bool replaceOwnedCall(
            const std::uintptr_t address,
            const std::array<std::uint8_t, 5>& owned,
            const std::array<std::uint8_t, 5>& replacement) noexcept
        {
            if (!matchesProcessBytes(address, owned)) {
                return matchesProcessBytes(address, replacement);
            }
            DWORD oldProtection{};
            auto* destination = reinterpret_cast<void*>(address);
            if (VirtualProtect(
                    destination,
                    replacement.size(),
                    PAGE_EXECUTE_READWRITE,
                    &oldProtection) == FALSE) {
                return false;
            }
            std::memcpy(
                destination,
                replacement.data(),
                replacement.size());
            const auto flushed = FlushInstructionCache(
                GetCurrentProcess(),
                destination,
                replacement.size()) != FALSE;
            DWORD ignored{};
            const auto protectionRestored = VirtualProtect(
                destination,
                replacement.size(),
                oldProtection,
                &ignored) != FALSE;
            return flushed && protectionRestored &&
                matchesProcessBytes(address, replacement);
        }

        struct ExecutableCallPatch final
        {
            std::uintptr_t callsite{};
            std::array<std::uint8_t, 5> installed{};
            bool escaped{};

            void begin(const std::uintptr_t address) noexcept
            {
                callsite = address;
                installed = {};
                escaped = true;
            }

            [[nodiscard]] bool capture() noexcept
            {
                if (!readProcessBytes(callsite, installed) ||
                    installed == kOriginalCaptureCall ||
                    installed[0] != 0xE8) {
                    return false;
                }
                return true;
            }

            [[nodiscard]] bool rollback() noexcept
            {
                if (!escaped) {
                    return true;
                }
                if (installed == std::array<std::uint8_t, 5>{}) {
                    if (!readProcessBytes(callsite, installed)) {
                        return false;
                    }
                }
                const auto restored = replaceOwnedCall(
                    callsite,
                    installed,
                    kOriginalCaptureCall);
                if (matchesProcessBytes(
                        callsite,
                        kOriginalCaptureCall)) {
                    escaped = false;
                    installed = {};
                }
                return restored;
            }
        };

        struct LiveCapture final
        {
            ComPtr<IUnknown> colorIdentity;
            ComPtr<ID3D11Texture2D> depthTexture;
            D3D11_TEXTURE2D_DESC depthDescription{};
            DXGI_FORMAT shaderResourceFormat{ DXGI_FORMAT_UNKNOWN };
            std::uint64_t epoch{};
        };

        struct ProviderState final
        {
            std::mutex lifecycleMutex;
            std::mutex contextMutex;
            std::mutex targetsMutex;
            std::mutex captureMutex;
            std::atomic_bool installed{};
            std::atomic_bool captureRequired{};
            std::atomic_bool qualified{};
            std::atomic<std::uint64_t> frameEpoch{ 1 };
            std::atomic<std::uint64_t> capturedEpoch{};
            std::atomic<std::uint64_t> hookInvocations{};
            std::atomic<std::uint64_t> matchingCaptures{};
            std::uintptr_t callsite{};
            std::uintptr_t target{};
            CommitGraphicsState original{};
            ExecutableCallPatch patch;
            ComPtr<ID3D11DeviceContext> context;
            std::array<ComPtr<IUnknown>, 3> submittedTargets{};
            LiveCapture live;
        };

        [[nodiscard]] ProviderState& state() noexcept
        {
            static auto* value = new ProviderState();
            return *value;
        }

        [[nodiscard]] ComPtr<IUnknown> identity(IUnknown* value) noexcept
        {
            ComPtr<IUnknown> result;
            if (value) {
                (void)value->QueryInterface(
                    IID_PPV_ARGS(result.GetAddressOf()));
            }
            return result;
        }

        [[nodiscard]] bool knownSubmittedTarget(IUnknown* value) noexcept
        {
            if (!value) {
                return false;
            }
            auto& provider = state();
            std::scoped_lock lock(provider.targetsMutex);
            return std::ranges::any_of(
                provider.submittedTargets,
                [value](const auto& candidate) {
                    return candidate.Get() == value;
                });
        }

        [[nodiscard]] DXGI_FORMAT shaderResourceFormat(
            const DXGI_FORMAT textureFormat,
            const DXGI_FORMAT viewFormat) noexcept
        {
            if (textureFormat == DXGI_FORMAT_R16_TYPELESS &&
                viewFormat == DXGI_FORMAT_D16_UNORM) {
                return DXGI_FORMAT_R16_UNORM;
            }
            if (textureFormat == DXGI_FORMAT_R24G8_TYPELESS &&
                viewFormat == DXGI_FORMAT_D24_UNORM_S8_UINT) {
                return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
            }
            if (textureFormat == DXGI_FORMAT_R32_TYPELESS &&
                viewFormat == DXGI_FORMAT_D32_FLOAT) {
                return DXGI_FORMAT_R32_FLOAT;
            }
            if (textureFormat == DXGI_FORMAT_R32G8X24_TYPELESS &&
                viewFormat == DXGI_FORMAT_D32_FLOAT_S8X24_UINT) {
                return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
            }
            return DXGI_FORMAT_UNKNOWN;
        }

        void captureBoundDepth() noexcept
        {
            auto& provider = state();
            if (!provider.captureRequired.load(std::memory_order_acquire)) {
                return;
            }
            const auto epoch = provider.frameEpoch.load(
                std::memory_order_acquire);
            if (provider.capturedEpoch.load(std::memory_order_acquire) ==
                epoch) {
                return;
            }

            ComPtr<ID3D11DeviceContext> context;
            {
                std::scoped_lock lock(provider.contextMutex);
                context = provider.context;
            }
            if (!context) {
                return;
            }

            ComPtr<ID3D11RenderTargetView> colorView;
            ComPtr<ID3D11DepthStencilView> depthView;
            context->OMGetRenderTargets(
                1,
                colorView.GetAddressOf(),
                depthView.GetAddressOf());
            if (!colorView || !depthView) {
                return;
            }

            ComPtr<ID3D11Resource> colorResource;
            ComPtr<ID3D11Texture2D> colorTexture;
            colorView->GetResource(colorResource.GetAddressOf());
            if (!colorResource || FAILED(colorResource.As(&colorTexture)) ||
                !colorTexture) {
                return;
            }
            const auto colorIdentity = identity(colorTexture.Get());
            if (!knownSubmittedTarget(colorIdentity.Get())) {
                return;
            }

            ComPtr<ID3D11Resource> depthResource;
            ComPtr<ID3D11Texture2D> depthTexture;
            depthView->GetResource(depthResource.GetAddressOf());
            if (!depthResource || FAILED(depthResource.As(&depthTexture)) ||
                !depthTexture) {
                return;
            }

            D3D11_TEXTURE2D_DESC colorDescription{};
            D3D11_TEXTURE2D_DESC depthDescription{};
            D3D11_DEPTH_STENCIL_VIEW_DESC viewDescription{};
            colorTexture->GetDesc(&colorDescription);
            depthTexture->GetDesc(&depthDescription);
            depthView->GetDesc(&viewDescription);
            const auto srvFormat = shaderResourceFormat(
                depthDescription.Format,
                viewDescription.Format);
            if (viewDescription.ViewDimension !=
                    D3D11_DSV_DIMENSION_TEXTURE2D ||
                viewDescription.Texture2D.MipSlice != 0 ||
                depthDescription.MipLevels == 0 ||
                depthDescription.ArraySize != 1 ||
                depthDescription.SampleDesc.Count != 1 ||
                colorDescription.SampleDesc.Count != 1 ||
                depthDescription.Width != colorDescription.Width ||
                depthDescription.Height != colorDescription.Height ||
                srvFormat == DXGI_FORMAT_UNKNOWN) {
                return;
            }

            {
                std::scoped_lock lock(provider.captureMutex);
                if (!provider.captureRequired.load(
                        std::memory_order_acquire) ||
                    provider.frameEpoch.load(std::memory_order_acquire) !=
                        epoch) {
                    return;
                }
                provider.live = {
                    .colorIdentity = colorIdentity,
                    .depthTexture = depthTexture,
                    .depthDescription = depthDescription,
                    .shaderResourceFormat = srvFormat,
                    .epoch = epoch,
                };
            }
            provider.capturedEpoch.store(epoch, std::memory_order_release);
            provider.matchingCaptures.fetch_add(
                1,
                std::memory_order_relaxed);
            if (!provider.qualified.exchange(
                    true,
                    std::memory_order_acq_rel)) {
                logging::info(
                    "Qualified FO4VR scene depth for Effects11: {}x{}, resource format={}, SRV format={}, bind=0x{:X}.",
                    depthDescription.Width,
                    depthDescription.Height,
                    static_cast<std::uint32_t>(depthDescription.Format),
                    static_cast<std::uint32_t>(srvFormat),
                    depthDescription.BindFlags);
            }
        }

        void hookCommitGraphicsState(
            const std::uint8_t firstMode,
            const std::uint8_t secondMode) noexcept
        {
            auto& provider = state();
            if (provider.original) {
                provider.original(firstMode, secondMode);
            }
            if (!provider.captureRequired.load(std::memory_order_acquire)) {
                return;
            }
            provider.hookInvocations.fetch_add(
                1,
                std::memory_order_relaxed);
            try {
                captureBoundDepth();
            } catch (const std::exception& error) {
                logging::warn(
                    "Effects11 depth capture rejected an exception: {}",
                    error.what());
            } catch (...) {
                logging::warn(
                    "Effects11 depth capture rejected an unknown exception.");
            }
        }
    }

    SceneDepthProvider& SceneDepthProvider::get() noexcept
    {
        static auto* provider = new SceneDepthProvider();
        return *provider;
    }

    SceneDepthInstallResult SceneDepthProvider::install() noexcept
    {
        auto& provider = state();
        std::scoped_lock lock(provider.lifecycleMutex);
        if (provider.installed.load(std::memory_order_acquire)) {
            return {
                SceneDepthInstallVerdict::kReady,
                provider.callsite,
                provider.target,
            };
        }
        if (!REL::Module::IsVR() ||
            REL::Module::get().version() != F4SE::RUNTIME_VR_1_2_72) {
            return { SceneDepthInstallVerdict::kWrongRuntime };
        }

        const auto moduleBase = REL::Module::get().base();
        provider.target = moduleBase + kCommitGraphicsStateRva;
        provider.callsite = moduleBase + kCaptureCallsiteRva;
        if (provider.callsite < kCallsitePrefixSize ||
            !matchesProcessBytes(
                provider.target,
                kCommitGraphicsStatePrologue) ||
            !matchesProcessBytes(
                provider.callsite - kCallsitePrefixSize,
                kCaptureBoundary) ||
            !callTargets(provider.callsite, provider.target)) {
            return {
                SceneDepthInstallVerdict::kUnexpectedSignature,
                provider.callsite,
                provider.target,
            };
        }

        provider.original = reinterpret_cast<CommitGraphicsState>(
            provider.target);
        provider.patch.begin(provider.callsite);
        const auto originalTarget = F4SE::GetTrampoline().write_call<5>(
            provider.callsite,
            hookCommitGraphicsState);
        if (originalTarget != provider.target ||
            !provider.patch.capture()) {
            const auto restored = provider.patch.rollback();
            if (!restored) {
                logging::critical(
                    "Effects11 depth hook installation failed and its owned callsite bytes could not be restored; DLL residency must be retained.");
            }
            provider.original = nullptr;
            return {
                SceneDepthInstallVerdict::kPatchFailed,
                provider.callsite,
                provider.target,
            };
        }

        provider.installed.store(true, std::memory_order_release);
        return {
            SceneDepthInstallVerdict::kReady,
            provider.callsite,
            provider.target,
        };
    }

    void SceneDepthProvider::setContext(
        ID3D11DeviceContext* context) noexcept
    {
        auto& provider = state();
        std::scoped_lock lock(
            provider.contextMutex,
            provider.targetsMutex,
            provider.captureMutex);
        if (provider.context.Get() == context) {
            return;
        }
        provider.context = context;
        provider.submittedTargets = {};
        provider.live = {};
        provider.capturedEpoch.store(0, std::memory_order_release);
        provider.frameEpoch.fetch_add(1, std::memory_order_acq_rel);
    }

    void SceneDepthProvider::setCaptureRequired(
        const bool required) noexcept
    {
        auto& provider = state();
        const auto effectiveRequired = required &&
            provider.installed.load(std::memory_order_acquire);
        const auto changed = provider.captureRequired.exchange(
            effectiveRequired,
            std::memory_order_acq_rel) != effectiveRequired;
        if (!effectiveRequired && changed) {
            std::scoped_lock lock(
                provider.targetsMutex,
                provider.captureMutex);
            provider.submittedTargets = {};
            provider.live = {};
            provider.capturedEpoch.store(0, std::memory_order_release);
        }
    }

    void SceneDepthProvider::noteSubmittedTarget(
        ID3D11Texture2D* texture) noexcept
    {
        auto& provider = state();
        if (!provider.captureRequired.load(std::memory_order_acquire)) {
            return;
        }
        auto value = identity(texture);
        if (!value) {
            return;
        }

        std::scoped_lock lock(provider.targetsMutex);
        std::size_t existing = provider.submittedTargets.size();
        for (std::size_t index = 0;
             index < provider.submittedTargets.size();
             ++index) {
            if (provider.submittedTargets[index].Get() == value.Get()) {
                existing = index;
                break;
            }
        }
        if (existing == 0) {
            return;
        }
        const auto last = (std::min)(
            existing,
            provider.submittedTargets.size() - 1);
        for (std::size_t index = last; index > 0; --index) {
            provider.submittedTargets[index] =
                provider.submittedTargets[index - 1];
        }
        provider.submittedTargets[0] = std::move(value);
    }

    SceneDepthFrame SceneDepthProvider::acquire(
        ID3D11Texture2D* colorAtlas,
        const D3D11_TEXTURE2D_DESC& colorDescription) noexcept
    {
        SceneDepthFrame result;
        auto& provider = state();
        if (!provider.captureRequired.load(std::memory_order_acquire) ||
            !colorAtlas) {
            return result;
        }
        const auto colorIdentity = identity(colorAtlas);
        if (!colorIdentity) {
            return result;
        }

        const auto epoch = provider.frameEpoch.load(
            std::memory_order_acquire);
        std::scoped_lock lock(provider.captureMutex);
        if (provider.live.epoch != epoch ||
            provider.live.colorIdentity.Get() != colorIdentity.Get() ||
            !provider.live.depthTexture ||
            provider.live.depthDescription.Width != colorDescription.Width ||
            provider.live.depthDescription.Height !=
                colorDescription.Height ||
            provider.live.depthDescription.SampleDesc.Count !=
                colorDescription.SampleDesc.Count ||
            provider.live.depthDescription.SampleDesc.Quality !=
                colorDescription.SampleDesc.Quality) {
            return result;
        }
        result.texture = provider.live.depthTexture;
        result.description = provider.live.depthDescription;
        result.shaderResourceFormat =
            provider.live.shaderResourceFormat;
        result.epoch = provider.live.epoch;
        return result;
    }

    void SceneDepthProvider::advanceFrame() noexcept
    {
        auto& provider = state();
        if (!provider.captureRequired.load(std::memory_order_acquire)) {
            return;
        }
        std::scoped_lock lock(provider.captureMutex);
        provider.frameEpoch.fetch_add(1, std::memory_order_acq_rel);
        provider.capturedEpoch.store(0, std::memory_order_release);
        provider.live = {};
    }

    const char* sceneDepthInstallVerdictName(
        const SceneDepthInstallVerdict verdict) noexcept
    {
        switch (verdict) {
        case SceneDepthInstallVerdict::kReady:
            return "ready";
        case SceneDepthInstallVerdict::kWrongRuntime:
            return "wrong_runtime";
        case SceneDepthInstallVerdict::kUnexpectedSignature:
            return "unexpected_signature";
        case SceneDepthInstallVerdict::kPatchFailed:
            return "patch_failed";
        default:
            return "unknown";
        }
    }
}
