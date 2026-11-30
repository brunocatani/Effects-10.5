#pragma once

#include <cstdint>

namespace effects_10_5::renderer
{
    enum class RGameLutHookVerdict : std::uint8_t
    {
        kReady,
        kAlreadyInstalled,
        kImportNotFound,
        kImportIdentityMismatch,
        kImportPatchFailed
    };

    struct RGameLutHookResult final
    {
        RGameLutHookVerdict verdict{ RGameLutHookVerdict::kImportNotFound };
        std::uintptr_t importCell{};

        [[nodiscard]] bool accepted() const noexcept
        {
            return verdict == RGameLutHookVerdict::kReady ||
                verdict == RGameLutHookVerdict::kAlreadyInstalled;
        }
    };

    [[nodiscard]] RGameLutHookResult installEarlyRGameLutHook() noexcept;
    void reportRGameLutHookStatus() noexcept;
    [[nodiscard]] const char* rGameLutHookVerdictName(
        RGameLutHookVerdict verdict) noexcept;
}
