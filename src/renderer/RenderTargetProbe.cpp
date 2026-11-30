#include "PCH.h"

#include "renderer/RenderTargetProbe.h"

#include "renderer/RenderTargetLayout.h"
#include "support/Logger.h"

namespace effects_10_5::renderer
{
    namespace
    {
        // Fallout4VR.exe 1.2.72.0, unpacked image SHA-256
        // 95ABB321DD5F8E9536665D8EA0A8DC550B8A5C7878516F3A1727569844B0BBF6.
        // These raw instruction witnesses prove the target-to-resource map,
        // 0x30-byte resource stride, primary texture offset, view lifetime,
        // and the two global RVAs before this probe dereferences either one.
        constexpr std::uintptr_t kAccessorSignatureRva = 0x01DBAD50;
        constexpr std::array<std::uint8_t, 17> kAccessorSignature{
            0x48, 0x63, 0xC2, 0x8B, 0x94, 0x81, 0xBC, 0x13, 0x00,
            0x00, 0x48, 0x8D, 0x0D, 0xDF, 0xE5, 0x47, 0x04,
        };

        constexpr std::uintptr_t kCreationWitnessRva = 0x01D99666;
        constexpr std::array<std::uint8_t, 20> kCreationWitness{
            0x8B, 0xFE, 0x4C, 0x8D, 0x2C, 0x7F, 0x49, 0xC1, 0xE5,
            0x04, 0x4D, 0x03, 0xEF, 0x4D, 0x8D, 0x8D, 0x68, 0x0A,
            0x00, 0x00,
        };

        constexpr std::uintptr_t kCleanupWitnessRva = 0x01D99E04;
        constexpr std::array<std::uint8_t, 25> kCleanupWitness{
            0x48, 0x8B, 0x8B, 0x78, 0x0A, 0x00, 0x00, 0x48, 0x85,
            0xC9, 0x74, 0x0D, 0x48, 0x8B, 0x01, 0xFF, 0x50, 0x10,
            0x4C, 0x89, 0xB3, 0x78, 0x0A, 0x00, 0x00,
        };

        // Entry-3 light-adaptation and final-composition passes each load
        // Bethesda's process-lifetime adapted-light wrapper. Both exact
        // instructions must independently decode to the same data address.
        constexpr std::uintptr_t kAdaptationLightWitnessRva = 0x02883868;
        constexpr std::uintptr_t kAdaptationCompositeWitnessRva =
            0x02883B1B;
        constexpr std::array<std::uint8_t, 22>
            kAdaptationLightWitness{
                0x45, 0x33, 0xC9, 0x4C, 0x8D, 0x05, 0xB6, 0x0E,
                0x0A, 0x01, 0x41, 0x8D, 0x51, 0x02, 0x48, 0x8B,
                0xCB, 0xE8, 0xB2, 0xAD, 0x07, 0x00,
            };
        constexpr std::array<std::uint8_t, 22>
            kAdaptationCompositeWitness{
                0x45, 0x33, 0xC9, 0x4C, 0x8D, 0x05, 0x03, 0x0C,
                0x0A, 0x01, 0x41, 0x8D, 0x51, 0x03, 0x48, 0x8B,
                0xCB, 0xE8, 0xFF, 0xAA, 0x07, 0x00,
            };
        constexpr std::uintptr_t kAdaptedLightTargetOffset = 0x10;
        constexpr std::uintptr_t kWitnessDisplacementOffset = 0x06;
        constexpr std::uintptr_t kWitnessInstructionEndOffset = 0x0A;

        constexpr std::uint64_t kCaptureRetryMask = 0x3FF;
        constexpr std::uint8_t kSlotPending = 0;
        constexpr std::uint8_t kSlotCapturing = 1;
        constexpr std::uint8_t kSlotCaptured = 2;

        struct ViewWindow
        {
            std::uint32_t firstMip{};
            std::uint32_t mipLevels{};
            std::uint32_t firstSlice{};
            std::uint32_t sliceCount{};
        };

        template <class Value>
        [[nodiscard]] bool readValue(
            const std::uintptr_t address,
            Value& value) noexcept
        {
            SIZE_T bytesRead = 0;
            value = {};
            return address != 0 &&
                ReadProcessMemory(
                    GetCurrentProcess(),
                    reinterpret_cast<const void*>(address),
                    &value,
                    sizeof(value),
                    &bytesRead) != FALSE &&
                bytesRead == sizeof(value);
        }

        [[nodiscard]] bool isAddressWithProtection(
            const std::uintptr_t address,
            const std::size_t size,
            const DWORD requiredProtection) noexcept
        {
            if (address == 0 || size == 0) {
                return false;
            }

            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(
                    reinterpret_cast<const void*>(address),
                    &memory,
                    sizeof(memory)) != sizeof(memory) ||
                memory.State != MEM_COMMIT ||
                (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
                return false;
            }

            const auto regionStart =
                reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
            const auto regionEnd = regionStart + memory.RegionSize;
            if (regionEnd < regionStart || address > regionEnd ||
                size > regionEnd - address) {
                return false;
            }

            return (memory.Protect & requiredProtection) != 0;
        }

        [[nodiscard]] bool isReadableAddress(
            const std::uintptr_t address,
            const std::size_t size) noexcept
        {
            constexpr DWORD readableMask =
                PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                PAGE_EXECUTE_WRITECOPY;
            return isAddressWithProtection(address, size, readableMask);
        }

        [[nodiscard]] bool isExecutableAddress(
            const std::uintptr_t address) noexcept
        {
            constexpr DWORD executableMask =
                PAGE_EXECUTE | PAGE_EXECUTE_READ |
                PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
            return isAddressWithProtection(address, 1, executableMask);
        }

        template <std::size_t Size>
        [[nodiscard]] bool hasExpectedBytes(
            const std::uintptr_t image,
            const std::uintptr_t rva,
            const std::array<std::uint8_t, Size>& expected) noexcept
        {
            const auto address = image + rva;
            if (address < image || !isExecutableAddress(address)) {
                return false;
            }

            std::array<std::uint8_t, Size> actual{};
            SIZE_T bytesRead = 0;
            return ReadProcessMemory(
                       GetCurrentProcess(),
                       reinterpret_cast<const void*>(address),
                       actual.data(),
                       actual.size(),
                       &bytesRead) != FALSE &&
                bytesRead == actual.size() && actual == expected;
        }

        template <std::size_t Size>
        [[nodiscard]] bool decodeRipRelativeWitness(
            const std::uintptr_t image,
            const std::uintptr_t rva,
            const std::array<std::uint8_t, Size>& expected,
            std::uintptr_t& target) noexcept
        {
            target = 0;
            if (!hasExpectedBytes(image, rva, expected)) {
                return false;
            }

            const auto instruction = image + rva;
            if (instruction < image ||
                instruction >
                    std::numeric_limits<std::uintptr_t>::max() -
                        kWitnessInstructionEndOffset) {
                return false;
            }

            std::int32_t displacement = 0;
            if (!readValue(
                    instruction + kWitnessDisplacementOffset,
                    displacement)) {
                return false;
            }

            const auto nextInstruction =
                instruction + kWitnessInstructionEndOffset;
            if (nextInstruction >
                static_cast<std::uintptr_t>(
                    std::numeric_limits<std::int64_t>::max())) {
                return false;
            }
            const auto signedNext =
                static_cast<std::int64_t>(nextInstruction);
            if (displacement > 0 &&
                signedNext >
                    std::numeric_limits<std::int64_t>::max() -
                        displacement) {
                return false;
            }
            const auto resolved = signedNext + displacement;
            if (resolved <= 0) {
                return false;
            }
            target = static_cast<std::uintptr_t>(resolved);
            return true;
        }

        template <class Interface>
        [[nodiscard]] bool hasExecutableComMethod(
            Interface* object,
            const std::size_t methodIndex) noexcept
        {
            std::uintptr_t vtable = 0;
            std::uintptr_t method = 0;
            const auto objectAddress =
                reinterpret_cast<std::uintptr_t>(object);
            return readValue(objectAddress, vtable) && vtable != 0 &&
                readValue(
                    vtable + (methodIndex * sizeof(std::uintptr_t)),
                    method) &&
                isExecutableAddress(method);
        }

        [[nodiscard]] ViewWindow describeSrv(
            const D3D11_SHADER_RESOURCE_VIEW_DESC& description) noexcept
        {
            switch (description.ViewDimension) {
            case D3D11_SRV_DIMENSION_TEXTURE2D:
                return {
                    description.Texture2D.MostDetailedMip,
                    description.Texture2D.MipLevels,
                    0,
                    1,
                };
            case D3D11_SRV_DIMENSION_TEXTURE2DARRAY:
                return {
                    description.Texture2DArray.MostDetailedMip,
                    description.Texture2DArray.MipLevels,
                    description.Texture2DArray.FirstArraySlice,
                    description.Texture2DArray.ArraySize,
                };
            case D3D11_SRV_DIMENSION_TEXTURE2DMS:
                return { 0, 1, 0, 1 };
            case D3D11_SRV_DIMENSION_TEXTURE2DMSARRAY:
                return {
                    0,
                    1,
                    description.Texture2DMSArray.FirstArraySlice,
                    description.Texture2DMSArray.ArraySize,
                };
            case D3D11_SRV_DIMENSION_TEXTURECUBE:
                return {
                    description.TextureCube.MostDetailedMip,
                    description.TextureCube.MipLevels,
                    0,
                    6,
                };
            case D3D11_SRV_DIMENSION_TEXTURECUBEARRAY:
                return {
                    description.TextureCubeArray.MostDetailedMip,
                    description.TextureCubeArray.MipLevels,
                    description.TextureCubeArray.First2DArrayFace,
                    description.TextureCubeArray.NumCubes * 6,
                };
            default:
                return {};
            }
        }

        [[nodiscard]] ViewWindow describeRtv(
            const D3D11_RENDER_TARGET_VIEW_DESC& description) noexcept
        {
            switch (description.ViewDimension) {
            case D3D11_RTV_DIMENSION_TEXTURE2D:
                return { description.Texture2D.MipSlice, 1, 0, 1 };
            case D3D11_RTV_DIMENSION_TEXTURE2DARRAY:
                return {
                    description.Texture2DArray.MipSlice,
                    1,
                    description.Texture2DArray.FirstArraySlice,
                    description.Texture2DArray.ArraySize,
                };
            case D3D11_RTV_DIMENSION_TEXTURE2DMS:
                return { 0, 1, 0, 1 };
            case D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY:
                return {
                    0,
                    1,
                    description.Texture2DMSArray.FirstArraySlice,
                    description.Texture2DMSArray.ArraySize,
                };
            default:
                return {};
            }
        }

        [[nodiscard]] ViewWindow describeUav(
            const D3D11_UNORDERED_ACCESS_VIEW_DESC& description) noexcept
        {
            switch (description.ViewDimension) {
            case D3D11_UAV_DIMENSION_TEXTURE2D:
                return { description.Texture2D.MipSlice, 1, 0, 1 };
            case D3D11_UAV_DIMENSION_TEXTURE2DARRAY:
                return {
                    description.Texture2DArray.MipSlice,
                    1,
                    description.Texture2DArray.FirstArraySlice,
                    description.Texture2DArray.ArraySize,
                };
            default:
                return {};
            }
        }

        template <class Interface>
        [[nodiscard]] bool readInterfacePointer(
            const std::uintptr_t resourcePool,
            const std::int32_t resourceIndex,
            const std::uintptr_t fieldOffset,
            Interface*& pointer) noexcept
        {
            std::uintptr_t fieldAddress = 0;
            std::uintptr_t pointerAddress = 0;
            pointer = nullptr;
            if (!calculateResourceFieldAddress(
                    resourcePool,
                    resourceIndex,
                    fieldOffset,
                    fieldAddress) ||
                !readValue(fieldAddress, pointerAddress)) {
                return false;
            }

            pointer = reinterpret_cast<Interface*>(pointerAddress);
            return true;
        }
    }

    RenderTargetProbe& RenderTargetProbe::get() noexcept
    {
        static auto* probe = new RenderTargetProbe();
        return *probe;
    }

    RenderTargetProbeInspection RenderTargetProbe::initialize() noexcept
    {
        const auto image = reinterpret_cast<std::uintptr_t>(
            GetModuleHandleW(nullptr));
        if (image == 0) {
            return {
                RenderTargetProbeVerdict::kNoExecutableImage,
                0,
            };
        }
        if (!hasExpectedBytes(image, kAccessorSignatureRva,
                kAccessorSignature)) {
            return {
                RenderTargetProbeVerdict::kUnexpectedAccessorSignature,
                image,
            };
        }
        if (!hasExpectedBytes(image, kCreationWitnessRva,
                kCreationWitness)) {
            return {
                RenderTargetProbeVerdict::kUnexpectedCreationSignature,
                image,
            };
        }
        if (!hasExpectedBytes(image, kCleanupWitnessRva,
                kCleanupWitness)) {
            return {
                RenderTargetProbeVerdict::kUnexpectedCleanupSignature,
                image,
            };
        }

        std::uintptr_t lightAdaptationWrapper = 0;
        if (!decodeRipRelativeWitness(
                image,
                kAdaptationLightWitnessRva,
                kAdaptationLightWitness,
                lightAdaptationWrapper)) {
            return {
                RenderTargetProbeVerdict::
                    kUnexpectedAdaptationLightWitness,
                image,
            };
        }
        std::uintptr_t compositeAdaptationWrapper = 0;
        if (!decodeRipRelativeWitness(
                image,
                kAdaptationCompositeWitnessRva,
                kAdaptationCompositeWitness,
                compositeAdaptationWrapper)) {
            return {
                RenderTargetProbeVerdict::
                    kUnexpectedAdaptationCompositeWitness,
                image,
            };
        }
        if (lightAdaptationWrapper != compositeAdaptationWrapper) {
            return {
                RenderTargetProbeVerdict::
                    kAdaptationWitnessDisagreement,
                image,
            };
        }
        if (lightAdaptationWrapper >
                std::numeric_limits<std::uintptr_t>::max() -
                    kAdaptedLightTargetOffset ||
            !isReadableAddress(
                lightAdaptationWrapper + kAdaptedLightTargetOffset,
                sizeof(std::int32_t))) {
            return {
                RenderTargetProbeVerdict::kAdaptationWrapperUnavailable,
                image,
            };
        }

        const auto registry = image + kRenderTargetRegistryRva;
        if (registry < image ||
            !isReadableAddress(
                registry + kTargetResourceIndexOffset,
                sizeof(std::int32_t))) {
            return {
                RenderTargetProbeVerdict::kRegistryUnavailable,
                image,
            };
        }

        const auto resourcePool = image + kRendererResourcePoolRva;
        if (resourcePool < image ||
            !isReadableAddress(
                resourcePool + kPrimaryTextureOffset,
                sizeof(std::uintptr_t))) {
            return {
                RenderTargetProbeVerdict::kResourcePoolUnavailable,
                image,
            };
        }

        adaptedLightWrapper_.store(
            lightAdaptationWrapper,
            std::memory_order_relaxed);
        imageBase_.store(image, std::memory_order_release);
        return {
            RenderTargetProbeVerdict::kReady,
            image,
            lightAdaptationWrapper,
        };
    }

    void RenderTargetProbe::captureAfterHdrDispatch(
        const std::uint32_t sourceTarget,
        const std::uint32_t destinationTarget) noexcept
    {
        if (imageBase_.load(std::memory_order_acquire) == 0) {
            return;
        }

        const auto ordinal =
            hdrDispatches_.fetch_add(1, std::memory_order_relaxed) + 1;
        if (ordinal != 1 && (ordinal & kCaptureRetryMask) != 1) {
            return;
        }

        constexpr std::array fixedTargets{
            std::pair{ RenderTargetRole::kNativeScratch49, 0x49U },
            std::pair{ RenderTargetRole::kNativeScratch4A, 0x4AU },
            std::pair{ RenderTargetRole::kNativeScratch4B, 0x4BU },
        };
        (void)captureTarget(RenderTargetRole::kHdrSource, sourceTarget);
        (void)captureTarget(
            RenderTargetRole::kHdrDestination,
            destinationTarget);
        for (const auto& [role, target] : fixedTargets) {
            (void)captureTarget(role, target);
        }

        std::int32_t adaptedLightTarget = -1;
        const auto adaptedLightWrapper =
            adaptedLightWrapper_.load(std::memory_order_relaxed);
        if (adaptedLightWrapper == 0 ||
            !readValue(
                adaptedLightWrapper + kAdaptedLightTargetOffset,
                adaptedLightTarget) ||
            adaptedLightTarget < 0) {
            captureFailures_.fetch_add(1, std::memory_order_relaxed);
        } else {
            (void)captureTarget(
                RenderTargetRole::kNativeAdaptedLight,
                static_cast<std::uint32_t>(adaptedLightTarget));
        }
    }

    bool RenderTargetProbe::acquireTargetResources(
        const std::uint32_t target,
        RenderTargetResources& resources,
        const bool acquireRenderTargetView) const noexcept
    {
        resources = {};

        const auto image = imageBase_.load(std::memory_order_acquire);
        if (image == 0) {
            return false;
        }

        std::uintptr_t mapAddress = 0;
        if (!calculateTargetMapAddress(
                image + kRenderTargetRegistryRva,
                target,
                mapAddress) ||
            !readValue(mapAddress, resources.resourceIndex) ||
            resources.resourceIndex < 0) {
            return false;
        }

        ID3D11Texture2D* borrowedTexture = nullptr;
        ID3D11ShaderResourceView* borrowedShaderResource = nullptr;
        ID3D11RenderTargetView* borrowedRenderTarget = nullptr;
        if (!readInterfacePointer(
                image + kRendererResourcePoolRva,
                resources.resourceIndex,
                kPrimaryTextureOffset,
                borrowedTexture) ||
            !readInterfacePointer(
                image + kRendererResourcePoolRva,
                resources.resourceIndex,
                kShaderResourceViewOffset,
                borrowedShaderResource) ||
            (acquireRenderTargetView &&
                !readInterfacePointer(
                    image + kRendererResourcePoolRva,
                    resources.resourceIndex,
                    kRenderTargetViewOffset,
                    borrowedRenderTarget)) ||
            !borrowedTexture ||
            !borrowedShaderResource ||
            !hasExecutableComMethod(borrowedTexture, 1) ||
            !hasExecutableComMethod(borrowedTexture, 10) ||
            !hasExecutableComMethod(borrowedShaderResource, 1) ||
            !hasExecutableComMethod(borrowedShaderResource, 8) ||
            (borrowedRenderTarget &&
                (!hasExecutableComMethod(borrowedRenderTarget, 1) ||
                 !hasExecutableComMethod(borrowedRenderTarget, 8)))) {
            resources = {};
            return false;
        }

        borrowedTexture->AddRef();
        resources.texture.Attach(borrowedTexture);
        borrowedShaderResource->AddRef();
        resources.shaderResourceView.Attach(borrowedShaderResource);
        if (acquireRenderTargetView && borrowedRenderTarget) {
            borrowedRenderTarget->AddRef();
            resources.renderTargetView.Attach(borrowedRenderTarget);
        }
        return true;
    }

    bool RenderTargetProbe::acquireAdaptedLightResources(
        std::uint32_t& target,
        RenderTargetResources& resources) const noexcept
    {
        target = 0;
        resources = {};

        const auto wrapper =
            adaptedLightWrapper_.load(std::memory_order_acquire);
        std::int32_t signedTarget = -1;
        if (wrapper == 0 ||
            !readValue(
                wrapper + kAdaptedLightTargetOffset,
                signedTarget) ||
            signedTarget < 0) {
            return false;
        }

        target = static_cast<std::uint32_t>(signedTarget);
        return acquireTargetResources(target, resources);
    }

    bool RenderTargetProbe::captureTarget(
        const RenderTargetRole role,
        const std::uint32_t target) noexcept
    {
        const auto slotIndex = static_cast<std::size_t>(role);
        auto& slot = slots_[slotIndex];
        auto expected = kSlotPending;
        if (!slot.state.compare_exchange_strong(
                expected,
                kSlotCapturing,
                std::memory_order_acq_rel)) {
            return expected == kSlotCaptured;
        }

        const auto image = imageBase_.load(std::memory_order_acquire);
        const auto registry = image + kRenderTargetRegistryRva;
        const auto resourcePool = image + kRendererResourcePoolRva;
        std::uintptr_t mapAddress = 0;
        std::int32_t resourceIndex = -1;
        if (!calculateTargetMapAddress(registry, target, mapAddress) ||
            !readValue(mapAddress, resourceIndex) || resourceIndex < 0) {
            captureFailures_.fetch_add(1, std::memory_order_relaxed);
            slot.state.store(kSlotPending, std::memory_order_release);
            return false;
        }

        ID3D11Texture2D* texture = nullptr;
        ID3D11Texture2D* alternateTexture = nullptr;
        ID3D11ShaderResourceView* shaderResource = nullptr;
        ID3D11ShaderResourceView* alternateShaderResource = nullptr;
        ID3D11RenderTargetView* renderTarget = nullptr;
        ID3D11UnorderedAccessView* unorderedAccess = nullptr;
        if (!readInterfacePointer(resourcePool, resourceIndex,
                kPrimaryTextureOffset, texture) ||
            !readInterfacePointer(resourcePool, resourceIndex,
                kAlternateTextureOffset, alternateTexture) ||
            !readInterfacePointer(resourcePool, resourceIndex,
                kShaderResourceViewOffset, shaderResource) ||
            !readInterfacePointer(resourcePool, resourceIndex,
                kAlternateShaderResourceViewOffset,
                alternateShaderResource) ||
            !readInterfacePointer(resourcePool, resourceIndex,
                kRenderTargetViewOffset, renderTarget) ||
            !readInterfacePointer(resourcePool, resourceIndex,
                kUnorderedAccessViewOffset, unorderedAccess) ||
            !texture || !hasExecutableComMethod(texture, 10) ||
            (shaderResource &&
                !hasExecutableComMethod(shaderResource, 8)) ||
            (renderTarget && !hasExecutableComMethod(renderTarget, 8)) ||
            (unorderedAccess &&
                !hasExecutableComMethod(unorderedAccess, 8))) {
            captureFailures_.fetch_add(1, std::memory_order_relaxed);
            slot.state.store(kSlotPending, std::memory_order_release);
            return false;
        }

        RenderTargetDescriptor descriptor{};
        descriptor.role = role;
        descriptor.target = target;
        descriptor.resourceIndex = resourceIndex;
        descriptor.texture = reinterpret_cast<std::uintptr_t>(texture);
        descriptor.alternateTexture =
            reinterpret_cast<std::uintptr_t>(alternateTexture);
        descriptor.shaderResourceView =
            reinterpret_cast<std::uintptr_t>(shaderResource);
        descriptor.alternateShaderResourceView =
            reinterpret_cast<std::uintptr_t>(alternateShaderResource);
        descriptor.renderTargetView =
            reinterpret_cast<std::uintptr_t>(renderTarget);
        descriptor.unorderedAccessView =
            reinterpret_cast<std::uintptr_t>(unorderedAccess);

        texture->GetDesc(&descriptor.textureDescription);
        if (shaderResource) {
            shaderResource->GetDesc(&descriptor.shaderResourceDescription);
            descriptor.hasShaderResourceDescription = true;
        }
        if (renderTarget) {
            renderTarget->GetDesc(&descriptor.renderTargetDescription);
            descriptor.hasRenderTargetDescription = true;
        }
        if (unorderedAccess) {
            unorderedAccess->GetDesc(
                &descriptor.unorderedAccessDescription);
            descriptor.hasUnorderedAccessDescription = true;
        }

        slot.descriptor = descriptor;
        slot.state.store(kSlotCaptured, std::memory_order_release);
        return true;
    }

    RenderTargetProbeSnapshot RenderTargetProbe::snapshot() const noexcept
    {
        RenderTargetProbeSnapshot result{};
        result.captureFailures =
            captureFailures_.load(std::memory_order_relaxed);
        for (std::size_t index = 0; index < slots_.size(); ++index) {
            if (slots_[index].state.load(std::memory_order_acquire) !=
                kSlotCaptured) {
                continue;
            }

            result.targets[index] = slots_[index].descriptor;
            result.capturedMask |= 1U << index;
        }
        return result;
    }

    void RenderTargetProbe::reportNewCaptures() noexcept
    {
        const auto current = snapshot();
        for (std::size_t index = 0; index < current.targets.size();
             ++index) {
            const auto bit = 1U << index;
            if ((current.capturedMask & bit) == 0 ||
                (reportedMask_ & bit) != 0) {
                continue;
            }

            const auto& target = current.targets[index];
            const auto& texture = target.textureDescription;
            const auto srvWindow =
                describeSrv(target.shaderResourceDescription);
            const auto rtvWindow =
                describeRtv(target.renderTargetDescription);
            const auto uavWindow =
                describeUav(target.unorderedAccessDescription);
            logging::info(
                "HDR target descriptor: role={}, target=0x{:X}, resourceIndex={}, texture=0x{:X}, alternateTexture=0x{:X}, size={}x{}, mips={}, array={}, format={}, samples={}/{}, usage={}, bind=0x{:X}, cpu=0x{:X}, misc=0x{:X}.",
                renderTargetRoleName(target.role),
                target.target,
                target.resourceIndex,
                target.texture,
                target.alternateTexture,
                texture.Width,
                texture.Height,
                texture.MipLevels,
                texture.ArraySize,
                static_cast<std::uint32_t>(texture.Format),
                texture.SampleDesc.Count,
                texture.SampleDesc.Quality,
                static_cast<std::uint32_t>(texture.Usage),
                texture.BindFlags,
                texture.CPUAccessFlags,
                texture.MiscFlags);
            logging::info(
                "HDR target views: role={}, srv=0x{:X} (present={}, format={}, dimension={}, mip={}/{}, slice={}/{}), alternateSrv=0x{:X}, rtv=0x{:X} (present={}, format={}, dimension={}, mip={}, slice={}/{}), uav=0x{:X} (present={}, format={}, dimension={}, mip={}, slice={}/{}).",
                renderTargetRoleName(target.role),
                target.shaderResourceView,
                target.hasShaderResourceDescription,
                static_cast<std::uint32_t>(
                    target.shaderResourceDescription.Format),
                static_cast<std::uint32_t>(
                    target.shaderResourceDescription.ViewDimension),
                srvWindow.firstMip,
                srvWindow.mipLevels,
                srvWindow.firstSlice,
                srvWindow.sliceCount,
                target.alternateShaderResourceView,
                target.renderTargetView,
                target.hasRenderTargetDescription,
                static_cast<std::uint32_t>(
                    target.renderTargetDescription.Format),
                static_cast<std::uint32_t>(
                    target.renderTargetDescription.ViewDimension),
                rtvWindow.firstMip,
                rtvWindow.firstSlice,
                rtvWindow.sliceCount,
                target.unorderedAccessView,
                target.hasUnorderedAccessDescription,
                static_cast<std::uint32_t>(
                    target.unorderedAccessDescription.Format),
                static_cast<std::uint32_t>(
                    target.unorderedAccessDescription.ViewDimension),
                uavWindow.firstMip,
                uavWindow.firstSlice,
                uavWindow.sliceCount);
            reportedMask_ |= bit;
        }

        if (current.captureFailures != reportedFailures_) {
            logging::warn(
                "HDR target descriptor capture has {} bounded failed attempts; uncaptured targets retry once per 1024 HDR dispatches.",
                current.captureFailures);
            reportedFailures_ = current.captureFailures;
        }
    }

    const char* renderTargetRoleName(const RenderTargetRole role) noexcept
    {
        switch (role) {
        case RenderTargetRole::kHdrSource:
            return "hdr_source";
        case RenderTargetRole::kHdrDestination:
            return "hdr_destination";
        case RenderTargetRole::kNativeScratch49:
            return "native_scratch_49";
        case RenderTargetRole::kNativeScratch4A:
            return "native_scratch_4a";
        case RenderTargetRole::kNativeScratch4B:
            return "native_scratch_4b";
        case RenderTargetRole::kNativeAdaptedLight:
            return "native_adapted_light";
        default:
            return "unknown";
        }
    }

    const char* renderTargetProbeVerdictName(
        const RenderTargetProbeVerdict verdict) noexcept
    {
        switch (verdict) {
        case RenderTargetProbeVerdict::kReady:
            return "ready";
        case RenderTargetProbeVerdict::kNoExecutableImage:
            return "no_executable_image";
        case RenderTargetProbeVerdict::kUnexpectedAccessorSignature:
            return "unexpected_accessor_signature";
        case RenderTargetProbeVerdict::kUnexpectedCreationSignature:
            return "unexpected_creation_signature";
        case RenderTargetProbeVerdict::kUnexpectedCleanupSignature:
            return "unexpected_cleanup_signature";
        case RenderTargetProbeVerdict::
            kUnexpectedAdaptationLightWitness:
            return "unexpected_adaptation_light_witness";
        case RenderTargetProbeVerdict::
            kUnexpectedAdaptationCompositeWitness:
            return "unexpected_adaptation_composite_witness";
        case RenderTargetProbeVerdict::kAdaptationWitnessDisagreement:
            return "adaptation_witness_disagreement";
        case RenderTargetProbeVerdict::kAdaptationWrapperUnavailable:
            return "adaptation_wrapper_unavailable";
        case RenderTargetProbeVerdict::kRegistryUnavailable:
            return "registry_unavailable";
        case RenderTargetProbeVerdict::kResourcePoolUnavailable:
            return "resource_pool_unavailable";
        default:
            return "unknown";
        }
    }
}
