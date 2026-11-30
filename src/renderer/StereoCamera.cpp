#include "PCH.h"

#include "renderer/StereoCamera.h"

#include "support/Logger.h"

#include <DirectXMath.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace effects_10_5::renderer
{
    namespace
    {
        constexpr std::uintptr_t kRuntimeRootPointerRva = 0x6235AC8;
        constexpr std::uintptr_t kUploadIdentityRva = 0x1D939AF;
        constexpr std::uintptr_t kPrimaryInverseIdentityRva = 0x1D93C65;
        constexpr std::uintptr_t kFirstOriginOffset = 0x2590;
        constexpr std::uintptr_t kRecordsPointerOffset = 0x25D0;
        constexpr std::uintptr_t kRecordStride = 0x210;
        constexpr std::uintptr_t kCompositeOffset = 0xD0;
        constexpr std::uintptr_t kSecondCompositeOffset =
            kRecordStride + kCompositeOffset;
        constexpr std::size_t kRecordsReadSize =
            kSecondCompositeOffset + sizeof(float) * 16;
        constexpr float kMaximumMagnitude = 1.0e8F;
        constexpr float kMinimumDeterminantMagnitude = 1.0e-12F;

        // Fallout4VR.exe 1.2.72.0 raw instructions at 0x141D939AF.
        // They walk current/fallback root -> state +0x1EE0 -> records +0x6F0;
        // later instructions consume record +0xD0 and record +0x210+0xD0.
        constexpr std::array<std::uint8_t, 44> kUploadIdentity{
            0x48, 0x8B, 0x05, 0x12, 0x21, 0x4A, 0x04,
            0x4C, 0x8B, 0x65, 0xB0,
            0x48, 0x8B, 0x0D, 0xFF, 0x20, 0x4A, 0x04,
            0x4C, 0x8D, 0xA8, 0xE0, 0x1E, 0x00, 0x00,
            0x48, 0x85, 0xC0,
            0x75, 0x07,
            0x4C, 0x8D, 0xA9, 0xE0, 0x1E, 0x00, 0x00,
            0x4D, 0x8B, 0xAD, 0xF0, 0x06, 0x00, 0x00,
        };

        // Fallout4VR.exe 1.2.72.0 raw instructions at 0x141D93C65.
        // The engine passes first-record +0x50 to its inverse routine before
        // uploading that inverse; this independently identifies the record.
        constexpr std::array<std::uint8_t, 18> kPrimaryInverseIdentity{
            0x4D, 0x8D, 0x45, 0x50,
            0x48, 0x8D, 0x8D, 0xC0, 0x02, 0x00, 0x00,
            0x33, 0xD2,
            0xE8, 0x49, 0xD9, 0x3F, 0xFE,
        };

        struct RootFields final
        {
            float firstOrigin[4]{};
            float secondOrigin[4]{};
            std::byte reserved[0x20]{};
            std::uintptr_t records{};
        };

        static_assert(offsetof(RootFields, secondOrigin) == 0x10);
        static_assert(
            offsetof(RootFields, records) ==
                kRecordsPointerOffset - kFirstOriginOffset);
        static_assert(sizeof(RootFields) == 0x48);
        static_assert(kSecondCompositeOffset == 0x2E0);
        static_assert(kRecordsReadSize == 0x320);

        std::mutex gLifecycleMutex;
        std::atomic_bool gInitialized{};
        std::uintptr_t gRootPointerAddress{};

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

        [[nodiscard]] bool finiteValues(
            const float* values,
            const std::size_t count) noexcept
        {
            bool nonzero{};
            if (!values) {
                return false;
            }
            for (std::size_t index = 0; index < count; ++index) {
                if (!std::isfinite(values[index]) ||
                    std::fabs(values[index]) > kMaximumMagnitude) {
                    return false;
                }
                nonzero = nonzero || std::fabs(values[index]) > 1.0e-7F;
            }
            return nonzero;
        }

        [[nodiscard]] bool invertComposite(
            const float* source,
            std::array<float, 16>& output,
            float& determinant) noexcept
        {
            DirectX::XMFLOAT4X4 stored{};
            std::memcpy(&stored, source, sizeof(stored));
            const auto matrix = DirectX::XMLoadFloat4x4(&stored);
            determinant = DirectX::XMVectorGetX(
                DirectX::XMMatrixDeterminant(matrix));
            if (!std::isfinite(determinant) ||
                std::fabs(determinant) < kMinimumDeterminantMagnitude) {
                return false;
            }
            DirectX::XMFLOAT4X4 inverse{};
            DirectX::XMStoreFloat4x4(
                &inverse,
                DirectX::XMMatrixInverse(nullptr, matrix));
            std::memcpy(output.data(), &inverse, sizeof(inverse));
            return finiteValues(output.data(), output.size());
        }
    }

    bool initializeStereoCameraReader() noexcept
    {
        std::scoped_lock lock(gLifecycleMutex);
        if (gInitialized.load(std::memory_order_acquire)) {
            return true;
        }
        const auto moduleBase = reinterpret_cast<std::uintptr_t>(
            GetModuleHandleW(nullptr));
        if (!moduleBase ||
            !matchesBytes(moduleBase + kUploadIdentityRva, kUploadIdentity) ||
            !matchesBytes(
                moduleBase + kPrimaryInverseIdentityRva,
                kPrimaryInverseIdentity)) {
            logging::critical(
                "FO4VR stereo-camera instruction identity gate failed; SSAO/SSIL camera reads remain unavailable.");
            return false;
        }
        gRootPointerAddress = moduleBase + kRuntimeRootPointerRva;
        gInitialized.store(true, std::memory_order_release);
        logging::info(
            "Initialized exact FO4VR stereo-camera reader: rootCell=0x{:X}, uploadIdentity=0x{:X}, inverseIdentity=0x{:X}.",
            gRootPointerAddress,
            moduleBase + kUploadIdentityRva,
            moduleBase + kPrimaryInverseIdentityRva);
        return true;
    }

    StereoCameraSnapshot captureStereoCameraSnapshot(
        const std::uint64_t epoch) noexcept
    {
        StereoCameraSnapshot result{};
        result.epoch = epoch;
        if (!gInitialized.load(std::memory_order_acquire) || epoch == 0) {
            return result;
        }

        std::uintptr_t root{};
        if (!readMemory(gRootPointerAddress, &root, sizeof(root)) ||
            !plausiblePointer(root, kFirstOriginOffset + sizeof(RootFields))) {
            result.stage = StereoCameraCaptureStage::kRootPointer;
            return result;
        }
        result.stage = StereoCameraCaptureStage::kRootFields;

        RootFields fields{};
        if (!readMemory(
                root + kFirstOriginOffset,
                &fields,
                sizeof(fields)) ||
            !plausiblePointer(fields.records, kRecordsReadSize)) {
            return result;
        }
        result.stage = StereoCameraCaptureStage::kRecords;

        std::array<std::byte, kRecordsReadSize> records{};
        if (!readMemory(fields.records, records.data(), records.size())) {
            return result;
        }
        result.stage = StereoCameraCaptureStage::kMatrices;

        const auto* first = reinterpret_cast<const float*>(
            records.data() + kCompositeOffset);
        const auto* second = reinterpret_cast<const float*>(
            records.data() + kSecondCompositeOffset);
        if (!finiteValues(first, 16) || !finiteValues(second, 16)) {
            return result;
        }
        std::memcpy(
            result.composite[0].data(),
            first,
            sizeof(float) * 16);
        std::memcpy(
            result.composite[1].data(),
            second,
            sizeof(float) * 16);
        if (!invertComposite(
                first,
                result.inverseComposite[0],
                result.determinant[0]) ||
            !invertComposite(
                second,
                result.inverseComposite[1],
                result.determinant[1])) {
            return result;
        }
        result.stage = StereoCameraCaptureStage::kReady;
        return result;
    }
}
