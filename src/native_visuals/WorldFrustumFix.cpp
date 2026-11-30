#include "PCH.h"

#include "native_visuals/WorldFrustumFix.h"

#include "native_visuals/NativeVisualController.h"
#include "support/Logger.h"

#include <array>
#include <cmath>
#include <limits>
#include <span>

namespace effects_10_5::native_visuals
{
    namespace
    {
        constexpr std::uintptr_t kWorldProjectionBuilderRva = 0x02804A90;
        constexpr std::uintptr_t kMainWorldCameraPointerRva = 0x06885C80;
        constexpr std::uintptr_t kMainCameraLoadRva = 0x028415E4;
        constexpr std::uintptr_t kMainNearLoadRva = 0x028415EB;
        constexpr std::uintptr_t kMainFarLoadRva = 0x028415F3;
        constexpr std::uintptr_t kMainBuilderCallRva = 0x028415FE;
        constexpr std::uintptr_t kMainNearValueRva = 0x06885CA8;
        constexpr std::uintptr_t kMainFarValueRva = 0x06885CAC;

        constexpr float kStockFarPlaneMinimum = 49'900.0F;
        constexpr float kStockFarPlaneMaximum = 50'100.0F;
        constexpr float kExtendedFarPlane = 100'000.0F;
        constexpr float kMinimumAcceptedNearPlane = 0.01F;
        constexpr float kMaximumAcceptedNearPlane = 100.0F;

        // Runtime bytes from the unpacked Fallout4VR.exe 1.2.72 image. The
        // first 24 bytes cover the complete prologue MinHook must relocate.
        constexpr std::array<std::uint8_t, 24> kWorldProjectionBuilderEntry{
            0x48, 0x8B, 0xC4, 0x55, 0x53, 0x56, 0x57, 0x41,
            0x56, 0x48, 0x8D, 0x68, 0xA1, 0x48, 0x81, 0xEC,
            0xC0, 0x00, 0x00, 0x00, 0x0F, 0x29, 0x70, 0xC8,
        };

        using WorldProjectionBuilderFunction = void(__fastcall*)(
            void* camera,
            float verticalFovScale,
            float farPlane,
            float nearPlane);

        enum class ReportState : int
        {
            kUnreported = -1,
            kDisabled = 0,
            kExtended = 1,
            kAlreadyExtended = 2,
            kRejected = 3,
        };

        struct FrustumRecordSnapshot final
        {
            float nearPlane{ std::numeric_limits<float>::quiet_NaN() };
            float farPlane{ std::numeric_limits<float>::quiet_NaN() };
        };

        struct CameraFrustumSnapshot final
        {
            std::uint32_t eyeCount{};
            FrustumRecordSnapshot eye0;
            FrustumRecordSnapshot eye1;
            FrustumRecordSnapshot combined;
            float projectionM22{ std::numeric_limits<float>::quiet_NaN() };
            float projectionM32{ std::numeric_limits<float>::quiet_NaN() };
        };

        std::uintptr_t moduleBase{};
        void* hookTarget{};
        WorldProjectionBuilderFunction originalWorldProjectionBuilder{};
        std::atomic_bool hookInstalled{};
        std::atomic_uint64_t mainCameraCalls{};
        std::atomic_uint64_t extendedCalls{};
        std::atomic_uint64_t rejectedInputs{};
        std::atomic<int> reportedState{
            static_cast<int>(ReportState::kUnreported) };

        [[nodiscard]] bool readableRange(
            const void* address,
            const std::size_t size) noexcept
        {
            if (!address || size == 0) {
                return false;
            }
            MEMORY_BASIC_INFORMATION information{};
            if (VirtualQuery(address, &information, sizeof(information)) == 0 ||
                information.State != MEM_COMMIT ||
                (information.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
                return false;
            }
            const auto begin = reinterpret_cast<std::uintptr_t>(address);
            const auto regionBegin =
                reinterpret_cast<std::uintptr_t>(information.BaseAddress);
            const auto regionEnd = regionBegin + information.RegionSize;
            return begin >= regionBegin && begin <= regionEnd &&
                size <= regionEnd - begin;
        }

        [[nodiscard]] bool executableRange(
            const void* address,
            const std::size_t size) noexcept
        {
            if (!readableRange(address, size)) {
                return false;
            }
            MEMORY_BASIC_INFORMATION information{};
            (void)VirtualQuery(address, &information, sizeof(information));
            constexpr DWORD executableMask = PAGE_EXECUTE |
                PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                PAGE_EXECUTE_WRITECOPY;
            return (information.Protect & executableMask) != 0;
        }

        [[nodiscard]] bool validateRelativeTarget(
            const std::uintptr_t instructionRva,
            const std::span<const std::uint8_t> opcode,
            const std::size_t displacementOffset,
            const std::size_t instructionLength,
            const std::uintptr_t expectedTargetRva) noexcept
        {
            const auto* instruction = reinterpret_cast<const std::uint8_t*>(
                moduleBase + instructionRva);
            if (!executableRange(instruction, instructionLength) ||
                opcode.size() > instructionLength ||
                std::memcmp(instruction, opcode.data(), opcode.size()) != 0 ||
                displacementOffset + sizeof(std::int32_t) >
                    instructionLength) {
                return false;
            }
            std::int32_t displacement{};
            std::memcpy(
                &displacement,
                instruction + displacementOffset,
                sizeof(displacement));
            const auto target = moduleBase + instructionRva +
                instructionLength + displacement;
            return target == moduleBase + expectedTargetRva;
        }

        template <class T>
        [[nodiscard]] bool readValue(
            const std::uintptr_t address,
            T& output) noexcept
        {
            if (!readableRange(reinterpret_cast<const void*>(address),
                    sizeof(T))) {
                return false;
            }
            std::memcpy(&output, reinterpret_cast<const void*>(address),
                sizeof(T));
            return true;
        }

        [[nodiscard]] void* currentMainWorldCamera() noexcept
        {
            std::uintptr_t camera{};
            if (!moduleBase || !readValue(
                    moduleBase + kMainWorldCameraPointerRva,
                    camera)) {
                return nullptr;
            }
            return reinterpret_cast<void*>(camera);
        }

        [[nodiscard]] FrustumRecordSnapshot readFrustumRecord(
            const std::uintptr_t record) noexcept
        {
            FrustumRecordSnapshot snapshot;
            (void)readValue(record + 0x10, snapshot.nearPlane);
            (void)readValue(record + 0x14, snapshot.farPlane);
            return snapshot;
        }

        [[nodiscard]] CameraFrustumSnapshot captureCameraFrusta(
            void* camera) noexcept
        {
            CameraFrustumSnapshot snapshot;
            if (!camera) {
                return snapshot;
            }
            const auto cameraAddress = reinterpret_cast<std::uintptr_t>(camera);
            std::uintptr_t eyeRecords{};
            std::uintptr_t combinedRecord{};
            if (!readValue(cameraAddress + 0x1A0, eyeRecords) ||
                !readValue(cameraAddress + 0x200, combinedRecord) ||
                !readValue(cameraAddress + 0x208, snapshot.eyeCount) ||
                snapshot.eyeCount == 0 || snapshot.eyeCount > 4) {
                return snapshot;
            }
            snapshot.eye0 = readFrustumRecord(eyeRecords);
            if (snapshot.eyeCount > 1) {
                snapshot.eye1 = readFrustumRecord(eyeRecords + 0x1C);
            }
            snapshot.combined = readFrustumRecord(combinedRecord);
            if (std::isfinite(snapshot.eye0.nearPlane) &&
                std::isfinite(snapshot.eye0.farPlane) &&
                snapshot.eye0.farPlane > snapshot.eye0.nearPlane) {
                const auto inverseRange = 1.0F /
                    (snapshot.eye0.farPlane - snapshot.eye0.nearPlane);
                snapshot.projectionM22 =
                    snapshot.eye0.farPlane * inverseRange;
                snapshot.projectionM32 = -snapshot.eye0.nearPlane *
                    snapshot.eye0.farPlane * inverseRange;
            }
            return snapshot;
        }

        void reportTransition(
            const ReportState state,
            void* camera,
            const float inputNear,
            const float inputFar,
            const float selectedFar) noexcept
        {
            const auto stateValue = static_cast<int>(state);
            if (reportedState.exchange(
                    stateValue,
                    std::memory_order_acq_rel) == stateValue) {
                return;
            }
            const auto snapshot = captureCameraFrusta(camera);
            const char* stateName = "rejected";
            if (state == ReportState::kDisabled) {
                stateName = "stock";
            } else if (state == ReportState::kExtended) {
                stateName = "extended";
            } else if (state == ReportState::kAlreadyExtended) {
                stateName = "already-extended";
            }
            logging::info(
                "World far-plane A/B state={}: mainCamera={}, input=[near={},far={}], selectedFar={}, eyeCount={}, eye0=[near={},far={}], eye1=[near={},far={}], combined=[near={},far={}], projectionZ=[m22={},m32={}].",
                stateName,
                camera,
                inputNear,
                inputFar,
                selectedFar,
                snapshot.eyeCount,
                snapshot.eye0.nearPlane,
                snapshot.eye0.farPlane,
                snapshot.eye1.nearPlane,
                snapshot.eye1.farPlane,
                snapshot.combined.nearPlane,
                snapshot.combined.farPlane,
                snapshot.projectionM22,
                snapshot.projectionM32);
        }

        void __fastcall hookWorldProjectionBuilder(
            void* camera,
            const float verticalFovScale,
            const float farPlane,
            const float nearPlane) noexcept
        {
            const auto original = originalWorldProjectionBuilder;
            if (!original) {
                return;
            }
            if (camera != currentMainWorldCamera()) {
                original(camera, verticalFovScale, farPlane, nearPlane);
                return;
            }

            mainCameraCalls.fetch_add(1, std::memory_order_relaxed);
            const auto enabled = extendedWorldFarPlaneEnabled();
            auto selectedFar = farPlane;
            auto state = ReportState::kDisabled;
            if (enabled) {
                const auto validNear = std::isfinite(nearPlane) &&
                    nearPlane >= kMinimumAcceptedNearPlane &&
                    nearPlane <= kMaximumAcceptedNearPlane;
                const auto validFar = std::isfinite(farPlane) &&
                    farPlane > nearPlane;
                if (validNear && validFar &&
                    farPlane >= kStockFarPlaneMinimum &&
                    farPlane <= kStockFarPlaneMaximum) {
                    selectedFar = kExtendedFarPlane;
                    state = ReportState::kExtended;
                    extendedCalls.fetch_add(1, std::memory_order_relaxed);
                } else if (validNear && validFar &&
                           farPlane >= kExtendedFarPlane) {
                    state = ReportState::kAlreadyExtended;
                } else {
                    state = ReportState::kRejected;
                    rejectedInputs.fetch_add(1, std::memory_order_relaxed);
                }
            }

            original(camera, verticalFovScale, selectedFar, nearPlane);
            reportTransition(
                state,
                camera,
                nearPlane,
                farPlane,
                selectedFar);
        }

        [[nodiscard]] bool validateContract() noexcept
        {
            hookTarget = reinterpret_cast<void*>(
                moduleBase + kWorldProjectionBuilderRva);
            if (!moduleBase ||
                !executableRange(
                    hookTarget,
                    kWorldProjectionBuilderEntry.size()) ||
                std::memcmp(
                    hookTarget,
                    kWorldProjectionBuilderEntry.data(),
                    kWorldProjectionBuilderEntry.size()) != 0 ||
                !readableRange(
                    reinterpret_cast<const void*>(
                        moduleBase + kMainWorldCameraPointerRva),
                    sizeof(std::uintptr_t))) {
                return false;
            }

            constexpr std::array<std::uint8_t, 3> cameraLoad{
                0x48, 0x8B, 0x0D };
            constexpr std::array<std::uint8_t, 4> nearLoad{
                0xF3, 0x0F, 0x10, 0x1D };
            constexpr std::array<std::uint8_t, 4> farLoad{
                0xF3, 0x0F, 0x10, 0x15 };
            constexpr std::array<std::uint8_t, 1> directCall{ 0xE8 };
            return validateRelativeTarget(
                       kMainCameraLoadRva,
                       cameraLoad,
                       3,
                       7,
                       kMainWorldCameraPointerRva) &&
                validateRelativeTarget(
                       kMainNearLoadRva,
                       nearLoad,
                       4,
                       8,
                       kMainNearValueRva) &&
                validateRelativeTarget(
                       kMainFarLoadRva,
                       farLoad,
                       4,
                       8,
                       kMainFarValueRva) &&
                validateRelativeTarget(
                       kMainBuilderCallRva,
                       directCall,
                       1,
                       5,
                       kWorldProjectionBuilderRva);
        }
    }

    bool installWorldFrustumFix() noexcept
    {
        if (hookInstalled.load(std::memory_order_acquire)) {
            return true;
        }
        moduleBase = reinterpret_cast<std::uintptr_t>(
            GetModuleHandleW(nullptr));
        if (!validateContract()) {
            logging::critical(
                "World far-plane hook rejected: the exact Fallout4VR 1.2.72 producer/main-camera contract did not match live memory.");
            moduleBase = 0;
            hookTarget = nullptr;
            return false;
        }

        void* trampoline{};
        const auto createStatus = MH_CreateHook(
            hookTarget,
            reinterpret_cast<void*>(&hookWorldProjectionBuilder),
            &trampoline);
        if (createStatus != MH_OK || !executableRange(trampoline, 1)) {
            logging::critical(
                "World far-plane hook creation failed: status={}, trampolineExecutable={}.",
                static_cast<int>(createStatus),
                createStatus == MH_OK && executableRange(trampoline, 1));
            if (createStatus == MH_OK) {
                (void)MH_RemoveHook(hookTarget);
            }
            hookTarget = nullptr;
            moduleBase = 0;
            return false;
        }
        originalWorldProjectionBuilder =
            reinterpret_cast<WorldProjectionBuilderFunction>(trampoline);

        const auto queueStatus = MH_QueueEnableHook(hookTarget);
        auto applyStatus = queueStatus;
        if (queueStatus == MH_OK) {
            applyStatus = MH_ApplyQueued();
        }
        const auto patched = queueStatus == MH_OK &&
            applyStatus == MH_OK &&
            std::memcmp(
                hookTarget,
                kWorldProjectionBuilderEntry.data(),
                kWorldProjectionBuilderEntry.size()) != 0;
        if (!patched) {
            logging::critical(
                "World far-plane hook activation failed: queueStatus={}, applyStatus={}, patched={}.",
                static_cast<int>(queueStatus),
                static_cast<int>(applyStatus),
                patched);
            (void)MH_DisableHook(hookTarget);
            (void)MH_RemoveHook(hookTarget);
            originalWorldProjectionBuilder = nullptr;
            hookTarget = nullptr;
            moduleBase = 0;
            return false;
        }

        hookInstalled.store(true, std::memory_order_release);
        logging::info(
            "Installed exact main-world camera far-plane hook; hot A/B target is stock ~50000 to 100000 with synchronized per-eye and combined frusta.");
        return true;
    }

    WorldFrustumFixSnapshot worldFrustumFixSnapshot() noexcept
    {
        return {
            .hookInstalled = hookInstalled.load(std::memory_order_acquire),
            .enabled = extendedWorldFarPlaneEnabled(),
            .mainCameraCalls = mainCameraCalls.load(std::memory_order_relaxed),
            .extendedCalls = extendedCalls.load(std::memory_order_relaxed),
            .rejectedInputs = rejectedInputs.load(std::memory_order_relaxed),
        };
    }
}
