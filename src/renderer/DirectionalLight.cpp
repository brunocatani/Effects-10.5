#include "PCH.h"

#include "renderer/DirectionalLight.h"

#include "support/Logger.h"

#include <array>
#include <atomic>
#include <cmath>
#include <mutex>

namespace effects_10_5::renderer
{
    namespace
    {
        // Fallout4VR.exe 1.2.72.0. Raw 0x14284412A selects the live
        // directional-shadow renderer through manager +0x248.
        constexpr std::uintptr_t kShadowManagerPointerRva = 0x6879520;
        constexpr std::uintptr_t kManagerSelectionIdentityRva = 0x284412A;
        constexpr std::uintptr_t kShadowRendererOffset = 0x248;
        constexpr std::array<std::uint8_t, 27>
            kManagerSelectionIdentity{
                0x48, 0x8B, 0x05, 0xEF, 0x53, 0x03, 0x04,
                0x80, 0x3D, 0x68, 0x8F, 0x0E, 0x01, 0x00,
                0x48, 0x8D, 0x15, 0x11, 0x1D, 0x04, 0x04,
                0x48, 0x8B, 0x98, 0x48, 0x02, 0x00,
            };

        // Raw cascade producer 0x14290DD97 reads renderer +0xB8 and consumes
        // its world-transform direction at +0x70 before normalizing it.
        constexpr std::uintptr_t kCascadeDirectionIdentityRva = 0x290DD97;
        constexpr std::uintptr_t kLightPointerOffset = 0xB8;
        constexpr std::uintptr_t kCascadeDirectionOffset = 0x70;
        constexpr std::array<std::uint8_t, 53>
            kCascadeDirectionIdentity{
                0x48, 0x8B, 0x86, 0xB8, 0x00, 0x00, 0x00,
                0xF3, 0x0F, 0x10, 0x25, 0xCA, 0x1C, 0x37, 0x00,
                0x0F, 0x29, 0x55, 0xC0,
                0x0F, 0x29, 0x55, 0xC0,
                0x0F, 0x29, 0x55, 0x80,
                0x45, 0x0F, 0x57, 0xC0,
                0x45, 0x33, 0xE4,
                0x44, 0x0F, 0x2F, 0x96, 0x10, 0x02, 0x00, 0x00,
                0x0F, 0x28, 0x78, 0x70,
                0x0F, 0x28, 0x88, 0x80, 0x00, 0x00, 0x00,
            };

        // Independent raw witness 0x1427EDB79 consumes manager +0x238,
        // object +0xB8, NiDirectionalLight +0x1B0 and explicitly negates the
        // vector. That negated, normalized vector is the surface-to-light
        // convention exposed to the contact-shadow shader.
        constexpr std::uintptr_t kDirectionWitnessIdentityRva = 0x27EDB79;
        constexpr std::uintptr_t kDirectionOwnerOffset = 0x238;
        constexpr std::uintptr_t kNiDirectionOffset = 0x1B0;
        constexpr std::array<std::uint8_t, 38>
            kDirectionWitnessIdentity{
                0x49, 0x8B, 0x83, 0x38, 0x02, 0x00, 0x00,
                0x48, 0x8B, 0x88, 0xB8, 0x00, 0x00, 0x00,
                0xF3, 0x0F, 0x10, 0xA1, 0xB0, 0x01, 0x00, 0x00,
                0xF3, 0x0F, 0x10, 0xB1, 0xB4, 0x01, 0x00, 0x00,
                0xF3, 0x0F, 0x10, 0xA9, 0xB8, 0x01, 0x00, 0x00,
            };

        constexpr float kMinimumDirectionLength = 0.5F;
        constexpr float kMaximumDirectionLength = 1.5F;
        constexpr float kMinimumCascadeAgreement = 0.9F;

        std::mutex gLifecycleMutex;
        std::atomic_bool gInitialized{};
        std::uintptr_t gManagerPointerAddress{};

        [[nodiscard]] bool plausiblePointer(
            const std::uintptr_t address,
            const std::size_t size) noexcept
        {
            constexpr std::uintptr_t minimum = 0x10000;
            constexpr std::uintptr_t maximum = 0x00007FFFFFFFFFFF;
            return size != 0 && address >= minimum && address <= maximum &&
                address <= maximum - (size - 1);
        }

        [[nodiscard]] bool readMemory(
            const std::uintptr_t address,
            void* destination,
            const std::size_t size) noexcept
        {
            if (!destination || !plausiblePointer(address, size)) {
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

        template <std::size_t Size>
        [[nodiscard]] bool matchesBytes(
            const std::uintptr_t address,
            const std::array<std::uint8_t, Size>& expected) noexcept
        {
            std::array<std::uint8_t, Size> observed{};
            return readMemory(address, observed.data(), observed.size()) &&
                observed == expected;
        }

        [[nodiscard]] bool normalize(
            std::array<float, 3>& direction) noexcept
        {
            const auto lengthSquared = direction[0] * direction[0] +
                direction[1] * direction[1] +
                direction[2] * direction[2];
            if (!std::isfinite(lengthSquared)) {
                return false;
            }
            const auto length = std::sqrt(lengthSquared);
            if (!std::isfinite(length) ||
                length < kMinimumDirectionLength ||
                length > kMaximumDirectionLength) {
                return false;
            }
            for (auto& component : direction) {
                component /= length;
            }
            return true;
        }

        [[nodiscard]] bool readPointer(
            const std::uintptr_t owner,
            const std::uintptr_t offset,
            std::uintptr_t& result) noexcept
        {
            return plausiblePointer(owner, offset + sizeof(result)) &&
                readMemory(owner + offset, &result, sizeof(result)) &&
                plausiblePointer(result, sizeof(std::uintptr_t));
        }
    }

    bool initializeDirectionalLightReader() noexcept
    {
        std::scoped_lock lock(gLifecycleMutex);
        if (gInitialized.load(std::memory_order_acquire)) {
            return true;
        }
        const auto moduleBase = reinterpret_cast<std::uintptr_t>(
            GetModuleHandleW(nullptr));
        if (!moduleBase) {
            logging::critical(
                "FO4VR directional-light module base is unavailable; contact-shadow light reads remain unavailable.");
            return false;
        }
        const auto managerIdentityMatches = matchesBytes(
            moduleBase + kManagerSelectionIdentityRva,
            kManagerSelectionIdentity);
        const auto cascadeIdentityMatches = matchesBytes(
            moduleBase + kCascadeDirectionIdentityRva,
            kCascadeDirectionIdentity);
        const auto directionIdentityMatches = matchesBytes(
            moduleBase + kDirectionWitnessIdentityRva,
            kDirectionWitnessIdentity);
        if (!managerIdentityMatches || !cascadeIdentityMatches ||
            !directionIdentityMatches) {
            logging::critical(
                "FO4VR directional-light instruction identity gate failed: manager={}, cascade={}, direction={}; contact-shadow light reads remain unavailable.",
                managerIdentityMatches,
                cascadeIdentityMatches,
                directionIdentityMatches);
            return false;
        }
        gManagerPointerAddress = moduleBase + kShadowManagerPointerRva;
        gInitialized.store(true, std::memory_order_release);
        logging::info(
            "Initialized exact FO4VR directional-light reader: managerCell=0x{:X}, selectionIdentity=0x{:X}, cascadeIdentity=0x{:X}, directionWitness=0x{:X}.",
            gManagerPointerAddress,
            moduleBase + kManagerSelectionIdentityRva,
            moduleBase + kCascadeDirectionIdentityRva,
            moduleBase + kDirectionWitnessIdentityRva);
        return true;
    }

    DirectionalLightSnapshot captureDirectionalLightSnapshot(
        const std::uint64_t epoch) noexcept
    {
        DirectionalLightSnapshot result{};
        result.epoch = epoch;
        if (!gInitialized.load(std::memory_order_acquire) || epoch == 0) {
            return result;
        }

        std::uintptr_t manager{};
        if (!readMemory(
                gManagerPointerAddress,
                &manager,
                sizeof(manager)) ||
            !plausiblePointer(manager, kShadowRendererOffset +
                sizeof(std::uintptr_t))) {
            result.stage = DirectionalLightCaptureStage::kManager;
            return result;
        }

        std::uintptr_t shadowRenderer{};
        if (!readPointer(
                manager,
                kShadowRendererOffset,
                shadowRenderer)) {
            result.stage = DirectionalLightCaptureStage::kShadowRenderer;
            return result;
        }
        std::uintptr_t shadowLight{};
        if (!readPointer(
                shadowRenderer,
                kLightPointerOffset,
                shadowLight)) {
            result.stage = DirectionalLightCaptureStage::kShadowLight;
            return result;
        }

        std::uintptr_t directionOwner{};
        std::uintptr_t directionalLight{};
        if (!readPointer(
                manager,
                kDirectionOwnerOffset,
                directionOwner) ||
            !readPointer(
                directionOwner,
                kLightPointerOffset,
                directionalLight)) {
            result.stage = DirectionalLightCaptureStage::kDirectionalLight;
            return result;
        }

        std::array<float, 3> cascadeDirection{};
        std::array<float, 3> niDirection{};
        if (!readMemory(
                shadowLight + kCascadeDirectionOffset,
                cascadeDirection.data(),
                sizeof(cascadeDirection)) ||
            !readMemory(
                directionalLight + kNiDirectionOffset,
                niDirection.data(),
                sizeof(niDirection)) ||
            !normalize(cascadeDirection) ||
            !normalize(niDirection)) {
            result.stage = DirectionalLightCaptureStage::kDirection;
            return result;
        }

        const auto agreement =
            cascadeDirection[0] * niDirection[0] +
            cascadeDirection[1] * niDirection[1] +
            cascadeDirection[2] * niDirection[2];
        result.cascadeAgreement = agreement;
        if (!std::isfinite(agreement) ||
            std::fabs(agreement) < kMinimumCascadeAgreement) {
            result.stage = DirectionalLightCaptureStage::kDirection;
            return result;
        }

        result.surfaceToLight = {
            -niDirection[0],
            -niDirection[1],
            -niDirection[2],
        };
        result.stage = DirectionalLightCaptureStage::kReady;
        return result;
    }
}
