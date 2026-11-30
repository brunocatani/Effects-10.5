#pragma once

#include <cstdint>

namespace effects_10_5::renderer
{
    enum class DispatcherHookVerdict : std::uint8_t
    {
        kReady,
        kNoExecutableImage,
        kTargetOutsideExecutableMemory,
        kUnexpectedSignature,
        kMinHookInitializationFailed,
        kHookCreationFailed,
        kHookEnableFailed
    };

    struct DispatcherHookInspection
    {
        DispatcherHookVerdict verdict{ DispatcherHookVerdict::kNoExecutableImage };
        std::uintptr_t target{};

        [[nodiscard]] bool accepted() const noexcept
        {
            return verdict == DispatcherHookVerdict::kReady;
        }
    };

    [[nodiscard]] DispatcherHookInspection inspectDispatcherHook() noexcept;
    [[nodiscard]] DispatcherHookInspection installDispatcherHook() noexcept;
    [[nodiscard]] const char* dispatcherHookVerdictName(
        DispatcherHookVerdict verdict) noexcept;
}
