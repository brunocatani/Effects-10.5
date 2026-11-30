#include "PCH.h"

#include "profile/WorldStateProbe.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace effects_10_5::profile
{
    namespace
    {
        constexpr std::uintptr_t kSkySingletonCellRva = 0x5A3D000;
        constexpr std::uintptr_t kSkySingletonIdentityRva = 0x12FB50;
        constexpr std::uintptr_t kSkyTimeIdentityRva = 0x63E628;
        constexpr std::uintptr_t kSkyCurrentWeatherIdentityRva = 0x63E64C;
        constexpr std::uintptr_t kSkyBlendIdentityRva = 0x63E6B6;
        constexpr std::uintptr_t kSkyOutgoingWeatherIdentityRva = 0x63E7E0;
        constexpr std::uintptr_t kGetFormIdCallbackRva = 0x1473A10;

        constexpr std::uintptr_t kSkyCurrentWeatherOffset = 0x48;
        constexpr std::uintptr_t kSkyOutgoingWeatherOffset = 0x50;
        constexpr std::uintptr_t kSkyGameHourOffset = 0x348;
        constexpr std::uintptr_t kSkyWeatherBlendOffset = 0x350;
        constexpr std::uintptr_t kFormIdOffset = 0x14;
        constexpr std::uint32_t kLocalFormIdMask = 0x00FFFFFF;

        constexpr std::array<std::uint8_t, 20> kSkySingletonIdentity{
            0x48, 0x83, 0xEC, 0x28,
            0x48, 0x8B, 0x05, 0xA5, 0xD4, 0x90, 0x05,
            0x48, 0x85, 0xC0,
            0x0F, 0x85, 0x80, 0x00, 0x00, 0x00,
        };
        constexpr std::array<std::uint8_t, 18> kSkyTimeIdentity{
            0xF3, 0x0F, 0x10, 0x86, 0x48, 0x03, 0x00, 0x00,
            0x48, 0x89, 0x44, 0x24, 0x20,
            0xE8, 0xF6, 0x41, 0x00, 0x00,
        };
        constexpr std::array<std::uint8_t, 12> kSkyCurrentWeatherIdentity{
            0x48, 0x8B, 0x4E, 0x48,
            0x44, 0x8B, 0xAC, 0x24, 0xF8, 0x00, 0x00, 0x00,
        };
        constexpr std::array<std::uint8_t, 22> kSkyBlendIdentity{
            0x0F, 0x28, 0xD7,
            0x48, 0x8D, 0x53, 0x20,
            0x48, 0x8D, 0x0D, 0x7C, 0xC6, 0x3F, 0x05,
            0xF3, 0x0F, 0x59, 0x96, 0x50, 0x03, 0x00, 0x00,
        };
        constexpr std::array<std::uint8_t, 21> kSkyOutgoingWeatherIdentity{
            0x48, 0x8B, 0x4E, 0x50,
            0x48, 0x85, 0xC9,
            0x0F, 0x84, 0x78, 0x01, 0x00, 0x00,
            0x44, 0x0F, 0x2F, 0x8E, 0x50, 0x03, 0x00, 0x00,
        };
        constexpr std::array<std::uint8_t, 5> kGetFormIdCallbackIdentity{
            0x41, 0x8B, 0x40, 0x14, 0xC3,
        };

        struct ProbeState final
        {
            std::atomic_bool initialized{};
            std::uintptr_t moduleBase{};
            std::uintptr_t skySingletonCell{};
        };

        [[nodiscard]] ProbeState& state() noexcept
        {
            static ProbeState value;
            return value;
        }

        [[nodiscard]] bool plausibleAddress(
            const std::uintptr_t address,
            const std::size_t size) noexcept
        {
            constexpr std::uintptr_t minimum = 0x10000;
            constexpr std::uintptr_t maximum = 0x00007FFFFFFFFFFF;
            return size != 0 && address >= minimum &&
                address <= maximum && address <= maximum - (size - 1);
        }

        [[nodiscard]] bool readProcessMemory(
            const std::uintptr_t address,
            void* destination,
            const std::size_t size) noexcept
        {
            if (!destination || !plausibleAddress(address, size)) {
                return false;
            }
            SIZE_T bytesRead{};
            return ReadProcessMemory(
                       GetCurrentProcess(),
                       reinterpret_cast<const void*>(address),
                       destination,
                       size,
                       &bytesRead) != FALSE &&
                bytesRead == size;
        }

        template <class Value>
        [[nodiscard]] bool readValue(
            const std::uintptr_t address,
            Value& value) noexcept
        {
            return readProcessMemory(address, &value, sizeof(value));
        }

        template <std::size_t Size>
        [[nodiscard]] bool matchesIdentity(
            const std::uintptr_t address,
            const std::array<std::uint8_t, Size>& expected) noexcept
        {
            std::array<std::uint8_t, Size> observed{};
            return readProcessMemory(
                       address,
                       observed.data(),
                       observed.size()) &&
                observed == expected;
        }

        [[nodiscard]] bool readWeatherId(
            const std::uintptr_t weather,
            std::uint32_t& formId) noexcept
        {
            if (!weather) {
                formId = 0;
                return true;
            }
            std::uint32_t rawFormId{};
            if (!readValue(weather + kFormIdOffset, rawFormId)) {
                return false;
            }
            formId = rawFormId & kLocalFormIdMask;
            return true;
        }

        static_assert(offsetof(RE::TESObjectREFR, parentCell) == 0xB8);
        static_assert(offsetof(RE::TESObjectCELL, cellFlags) == 0x40);
    }

    bool initializeWorldStateProbe() noexcept
    {
        auto& probe = state();
        if (probe.initialized.load(std::memory_order_acquire)) {
            return true;
        }
        const auto moduleBase = reinterpret_cast<std::uintptr_t>(
            GetModuleHandleW(nullptr));
        if (!moduleBase ||
            !matchesIdentity(
                moduleBase + kSkySingletonIdentityRva,
                kSkySingletonIdentity) ||
            !matchesIdentity(
                moduleBase + kSkyTimeIdentityRva,
                kSkyTimeIdentity) ||
            !matchesIdentity(
                moduleBase + kSkyCurrentWeatherIdentityRva,
                kSkyCurrentWeatherIdentity) ||
            !matchesIdentity(
                moduleBase + kSkyBlendIdentityRva,
                kSkyBlendIdentity) ||
            !matchesIdentity(
                moduleBase + kSkyOutgoingWeatherIdentityRva,
                kSkyOutgoingWeatherIdentity) ||
            !matchesIdentity(
                moduleBase + kGetFormIdCallbackRva,
                kGetFormIdCallbackIdentity)) {
            return false;
        }

        probe.moduleBase = moduleBase;
        probe.skySingletonCell = moduleBase + kSkySingletonCellRva;
        probe.initialized.store(true, std::memory_order_release);
        return true;
    }

    WorldStateProbeInspection readCurrentWorldState() noexcept
    {
        const auto& probe = state();
        if (!probe.initialized.load(std::memory_order_acquire)) {
            return {
                WorldStateProbeVerdict::kProbeUnavailable,
            };
        }

        std::uintptr_t sky{};
        if (!readValue(probe.skySingletonCell, sky) || !sky) {
            return {
                WorldStateProbeVerdict::kSkyUnavailable,
            };
        }

        std::uintptr_t currentWeather{};
        std::uintptr_t outgoingWeather{};
        float gameHour{};
        float weatherBlend{};
        std::uint32_t currentWeatherId{};
        std::uint32_t outgoingWeatherId{};
        if (!readValue(
                sky + kSkyCurrentWeatherOffset,
                currentWeather) ||
            !readValue(
                sky + kSkyOutgoingWeatherOffset,
                outgoingWeather) ||
            !readValue(sky + kSkyGameHourOffset, gameHour) ||
            !readValue(sky + kSkyWeatherBlendOffset, weatherBlend) ||
            !readWeatherId(currentWeather, currentWeatherId) ||
            !readWeatherId(outgoingWeather, outgoingWeatherId) ||
            !std::isfinite(gameHour) ||
            !std::isfinite(weatherBlend)) {
            return {
                WorldStateProbeVerdict::kSkyStateUnavailable,
            };
        }

        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return {
                WorldStateProbeVerdict::kPlayerUnavailable,
            };
        }
        const auto* parentCell = player->parentCell;
        if (!parentCell) {
            return {
                WorldStateProbeVerdict::kParentCellUnavailable,
            };
        }

        return {
            WorldStateProbeVerdict::kAccepted,
            gameHour,
            currentWeatherId,
            outgoingWeatherId,
            std::clamp(weatherBlend, 0.0F, 1.0F),
            parentCell->IsInterior(),
        };
    }
}
