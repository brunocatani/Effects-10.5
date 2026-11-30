#pragma once

#include <cstdint>

namespace effects_10_5::profile
{
    enum class WorldStateProbeVerdict : std::uint8_t
    {
        kAccepted,
        kProbeUnavailable,
        kSkyUnavailable,
        kSkyStateUnavailable,
        kPlayerUnavailable,
        kParentCellUnavailable,
    };

    struct WorldStateProbeInspection
    {
        WorldStateProbeVerdict verdict{
            WorldStateProbeVerdict::kProbeUnavailable
        };
        float gameHour{};
        std::uint32_t currentWeatherId{};
        std::uint32_t outgoingWeatherId{};
        float weatherBlend{};
        bool interior{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == WorldStateProbeVerdict::kAccepted;
        }
    };

    [[nodiscard]] bool initializeWorldStateProbe() noexcept;

    [[nodiscard]] WorldStateProbeInspection
        readCurrentWorldState() noexcept;
}
