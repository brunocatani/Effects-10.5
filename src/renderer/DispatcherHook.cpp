#include "PCH.h"

#include "renderer/DispatcherHook.h"

#include "profile/ProfileRuntime.h"
#include "renderer/CensusRuntime.h"
#include "renderer/HdrParameterProbe.h"
#include "renderer/RenderTargetProbe.h"
#include "renderer/RuntimeActivity.h"

namespace effects_10_5::renderer
{
    namespace
    {
        // Fallout4VR.exe 1.2.72.0, unpacked image SHA-256
        // 95ABB321DD5F8E9536665D8EA0A8DC550B8A5C7878516F3A1727569844B0BBF6.
        // Raw disassembly proves a void six-argument dispatcher. It binds the
        // source ID in R9D, destination ID from stack argument 5, invokes the
        // effect virtual, unbinds both resources, and returns.
        constexpr std::uintptr_t kDispatcherRva = 0x027B01A0;
        constexpr std::array<std::uint8_t, 25> kDispatcherPrefix{
            0x4C, 0x8B, 0xDC,
            0x49, 0x89, 0x5B, 0x08,
            0x49, 0x89, 0x6B, 0x10,
            0x49, 0x89, 0x73, 0x18,
            0x49, 0x89, 0x7B, 0x20,
            0x41, 0x56, 0x48, 0x83, 0xEC, 0x70,
        };

        using Dispatcher = void(__fastcall*)(
            void* manager,
            void* parameterBlock,
            void* effect,
            std::uint32_t sourceTarget,
            std::uint32_t destinationTarget,
            std::uintptr_t auxiliary);

        Dispatcher originalDispatcher = nullptr;

        [[nodiscard]] bool isExecutableAddress(
            const std::uintptr_t address) noexcept
        {
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(
                    reinterpret_cast<const void*>(address),
                    &memory,
                    sizeof(memory)) != sizeof(memory) ||
                memory.State != MEM_COMMIT || memory.Type != MEM_IMAGE) {
                return false;
            }

            constexpr DWORD executableMask =
                PAGE_EXECUTE | PAGE_EXECUTE_READ |
                PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
            return (memory.Protect & executableMask) != 0 &&
                (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0;
        }

        [[nodiscard]] bool hasExpectedPrefix(
            const std::uintptr_t address) noexcept
        {
            std::array<std::uint8_t, kDispatcherPrefix.size()> bytes{};
            SIZE_T bytesRead = 0;
            return ReadProcessMemory(
                       GetCurrentProcess(),
                       reinterpret_cast<const void*>(address),
                       bytes.data(),
                       bytes.size(),
                       &bytesRead) != FALSE &&
                bytesRead == bytes.size() && bytes == kDispatcherPrefix;
        }

        void __fastcall dispatcherDetour(
            void* manager,
            void* parameterBlock,
            void* effect,
            const std::uint32_t sourceTarget,
            const std::uint32_t destinationTarget,
            const std::uintptr_t auxiliary) noexcept
        {
            const auto original = originalDispatcher;
            if (!original) {
                return;
            }
            if (!runtimeActivitySnapshot().allows(
                    kRuntimeActivityEffects)) {
                (*original)(
                    manager,
                    parameterBlock,
                    effect,
                    sourceTarget,
                    destinationTarget,
                    auxiliary);
                return;
            }

            const auto effectKind = CensusRuntime::get().record(
                manager,
                parameterBlock,
                effect,
                sourceTarget,
                destinationTarget,
                auxiliary);

            if (effectKind == EffectKind::kHdrRaster) {
                profile::ProfileRuntime::get().
                    captureNativeInputsBeforeStock(destinationTarget);
            }
            original(
                manager,
                parameterBlock,
                effect,
                sourceTarget,
                destinationTarget,
                auxiliary);

            if (effectKind != EffectKind::kOther) {
                if (effectKind == EffectKind::kHdrRaster) {
                    HdrParameterProbe::get().observeHdrRaster(
                        parameterBlock);
                }
                RenderTargetProbe::get().captureAfterHdrDispatch(
                    sourceTarget,
                    destinationTarget);
                if (effectKind == EffectKind::kHdrRaster) {
                    profile::ProfileRuntime::get().observeFrame(
                        sourceTarget,
                        destinationTarget,
                        parameterBlock);
                }
            }
        }
    }

    DispatcherHookInspection inspectDispatcherHook() noexcept
    {
        const auto image = reinterpret_cast<std::uintptr_t>(
            GetModuleHandleW(nullptr));
        if (image == 0) {
            return { DispatcherHookVerdict::kNoExecutableImage, 0 };
        }

        const auto target = image + kDispatcherRva;
        if (!isExecutableAddress(target)) {
            return {
                DispatcherHookVerdict::kTargetOutsideExecutableMemory,
                target,
            };
        }
        if (!hasExpectedPrefix(target)) {
            return {
                DispatcherHookVerdict::kUnexpectedSignature,
                target,
            };
        }
        return { DispatcherHookVerdict::kReady, target };
    }

    DispatcherHookInspection installDispatcherHook() noexcept
    {
        const auto inspection = inspectDispatcherHook();
        if (!inspection.accepted()) {
            return inspection;
        }

        const auto initializeStatus = MH_Initialize();
        if (initializeStatus != MH_OK &&
            initializeStatus != MH_ERROR_ALREADY_INITIALIZED) {
            return {
                DispatcherHookVerdict::kMinHookInitializationFailed,
                inspection.target,
            };
        }

        void* trampoline = nullptr;
        if (MH_CreateHook(
                reinterpret_cast<void*>(inspection.target),
                reinterpret_cast<void*>(&dispatcherDetour),
                &trampoline) != MH_OK ||
            !trampoline) {
            return {
                DispatcherHookVerdict::kHookCreationFailed,
                inspection.target,
            };
        }
        originalDispatcher = reinterpret_cast<Dispatcher>(trampoline);

        if (MH_EnableHook(
                reinterpret_cast<void*>(inspection.target)) != MH_OK) {
            originalDispatcher = nullptr;
            MH_RemoveHook(reinterpret_cast<void*>(inspection.target));
            return {
                DispatcherHookVerdict::kHookEnableFailed,
                inspection.target,
            };
        }
        return inspection;
    }

    const char* dispatcherHookVerdictName(
        const DispatcherHookVerdict verdict) noexcept
    {
        switch (verdict) {
        case DispatcherHookVerdict::kReady:
            return "ready";
        case DispatcherHookVerdict::kNoExecutableImage:
            return "no_executable_image";
        case DispatcherHookVerdict::kTargetOutsideExecutableMemory:
            return "target_outside_executable_memory";
        case DispatcherHookVerdict::kUnexpectedSignature:
            return "unexpected_signature";
        case DispatcherHookVerdict::kMinHookInitializationFailed:
            return "minhook_initialization_failed";
        case DispatcherHookVerdict::kHookCreationFailed:
            return "hook_creation_failed";
        case DispatcherHookVerdict::kHookEnableFailed:
            return "hook_enable_failed";
        default:
            return "unknown";
        }
    }
}
