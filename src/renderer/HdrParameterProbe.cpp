#include "PCH.h"

#include "renderer/HdrParameterProbe.h"

#include "support/Logger.h"

#include <bit>

namespace effects_10_5::renderer
{
    namespace
    {
        // Fallout4VR.exe 1.2.72.0, unpacked image SHA-256
        // 95ABB321DD5F8E9536665D8EA0A8DC550B8A5C7878516F3A1727569844B0BBF6.
        // These independent instruction witnesses prove the path from the
        // dispatcher parameter wrapper to the native HDR float upload. The
        // probe rejects the image before reading data if any witness changes.
        constexpr std::uintptr_t kDispatcherPreserveRva = 0x027B01FB;
        constexpr std::array<std::uint8_t, 3> kDispatcherPreserve{
            0x48, 0x8B, 0xEA,
        };
        constexpr std::uintptr_t kDispatcherForwardRva = 0x027B02AB;
        constexpr std::array<std::uint8_t, 9> kDispatcherForward{
            0x4C, 0x8B, 0xCD,
            0x48, 0x8B, 0xCE,
            0xFF, 0x50, 0x08,
        };
        constexpr std::uintptr_t kRasterPreserveRva = 0x02883391;
        constexpr std::array<std::uint8_t, 3> kRasterPreserve{
            0x4D, 0x8B, 0xE9,
        };
        constexpr std::uintptr_t kRasterUploadCallRva = 0x0288344F;
        constexpr std::array<std::uint8_t, 9> kRasterUploadCall{
            0x4D, 0x8B, 0xC5,
            0x49, 0x8B, 0xD1,
            0xFF, 0x50, 0x48,
        };
        constexpr std::uintptr_t kUploadPreserveRva = 0x02883D2C;
        constexpr std::array<std::uint8_t, 6> kUploadPreserve{
            0x49, 0x8B, 0xF8,
            0x48, 0x8B, 0xD9,
        };
        constexpr std::uintptr_t kUploadDereferenceRva = 0x02883D7C;
        constexpr std::array<std::uint8_t, 11> kUploadDereference{
            0x48, 0x8B, 0x0F,
            0xE8, 0x1C, 0xA0, 0xF2, 0xFF,
            0x48, 0x8B, 0xF8,
        };
        constexpr std::uintptr_t kUploadPrimaryFieldsRva = 0x02883D8F;
        constexpr std::array<std::uint8_t, 75> kUploadPrimaryFields{
            0xF3, 0x0F, 0x10, 0x70, 0x04,
            0xF3, 0x0F, 0x10, 0x50, 0x10,
            0xF3, 0x0F, 0x10, 0x58, 0x14,
            0x0F, 0x2F, 0xF7,
            0xF3, 0x0F, 0x10, 0x60, 0x20,
            0xF3, 0x44, 0x0F, 0x10, 0x48, 0x24,
            0xF3, 0x44, 0x0F, 0x10, 0x50, 0x28,
            0xF3, 0x44, 0x0F, 0x10, 0x58, 0x2C,
            0xF3, 0x44, 0x0F, 0x10, 0x60, 0x30,
            0xF3, 0x44, 0x0F, 0x10, 0x68, 0x34,
            0xF3, 0x44, 0x0F, 0x10, 0x70, 0x38,
            0xF3, 0x44, 0x0F, 0x10, 0x78, 0x3C,
            0xF3, 0x0F, 0x10, 0x40, 0x58,
            0xF3, 0x0F, 0x10, 0x48, 0x64,
        };
        constexpr std::uintptr_t kUploadOptionalFieldsRva = 0x02883E11;
        constexpr std::array<std::uint8_t, 10> kUploadOptionalFields{
            0xF3, 0x0F, 0x10, 0x5F, 0x60,
            0xF3, 0x0F, 0x10, 0x57, 0x5C,
        };
        constexpr std::uintptr_t kUploadZeroFieldRva = 0x02883F00;
        constexpr std::array<std::uint8_t, 4> kUploadZeroField{
            0xF3, 0x0F, 0x10, 0x1F,
        };
        constexpr std::uintptr_t kResolverRva = 0x027ADDA0;
        constexpr std::array<std::uint8_t, 4> kResolverIdentity{
            0x48, 0x8B, 0xC1, 0xC3,
        };
        constexpr std::uint64_t kRetryMask = 0x3FF;

        template <std::size_t Size>
        [[nodiscard]] bool hasExpectedBytes(
            const std::uintptr_t address,
            const std::array<std::uint8_t, Size>& expected) noexcept
        {
            std::array<std::uint8_t, Size> bytes{};
            SIZE_T bytesRead = 0;
            return ReadProcessMemory(
                       GetCurrentProcess(),
                       reinterpret_cast<const void*>(address),
                       bytes.data(),
                       bytes.size(),
                       &bytesRead) != FALSE &&
                bytesRead == bytes.size() && bytes == expected;
        }

        [[nodiscard]] bool readAddress(
            const std::uintptr_t address,
            void* destination,
            const std::size_t size) noexcept
        {
            SIZE_T bytesRead = 0;
            return address != 0 && destination != nullptr && size != 0 &&
                ReadProcessMemory(
                    GetCurrentProcess(),
                    reinterpret_cast<const void*>(address),
                    destination,
                    size,
                    &bytesRead) != FALSE &&
                bytesRead == size;
        }
    }

    HdrParameterProbe& HdrParameterProbe::get() noexcept
    {
        static auto* probe = new HdrParameterProbe();
        return *probe;
    }

    HdrParameterProbeInspection HdrParameterProbe::initialize() noexcept
    {
        const auto image = reinterpret_cast<std::uintptr_t>(
            GetModuleHandleW(nullptr));
        if (image == 0) {
            verdict_.store(
                HdrParameterProbeVerdict::kNoExecutableImage,
                std::memory_order_release);
            return {
                HdrParameterProbeVerdict::kNoExecutableImage,
                0,
            };
        }

        if (!hasExpectedBytes(
                image + kDispatcherPreserveRva,
                kDispatcherPreserve) ||
            !hasExpectedBytes(
                image + kDispatcherForwardRva,
                kDispatcherForward)) {
            verdict_.store(
                HdrParameterProbeVerdict::kUnexpectedDispatcherBridge,
                std::memory_order_release);
            return {
                HdrParameterProbeVerdict::kUnexpectedDispatcherBridge,
                image,
            };
        }
        if (!hasExpectedBytes(
                image + kRasterPreserveRva,
                kRasterPreserve) ||
            !hasExpectedBytes(
                image + kRasterUploadCallRva,
                kRasterUploadCall)) {
            verdict_.store(
                HdrParameterProbeVerdict::kUnexpectedRasterBridge,
                std::memory_order_release);
            return {
                HdrParameterProbeVerdict::kUnexpectedRasterBridge,
                image,
            };
        }
        if (!hasExpectedBytes(
                image + kUploadPreserveRva,
                kUploadPreserve) ||
            !hasExpectedBytes(
                image + kUploadDereferenceRva,
                kUploadDereference)) {
            verdict_.store(
                HdrParameterProbeVerdict::kUnexpectedUploadWrapper,
                std::memory_order_release);
            return {
                HdrParameterProbeVerdict::kUnexpectedUploadWrapper,
                image,
            };
        }
        if (!hasExpectedBytes(
                image + kUploadPrimaryFieldsRva,
                kUploadPrimaryFields) ||
            !hasExpectedBytes(
                image + kUploadOptionalFieldsRva,
                kUploadOptionalFields) ||
            !hasExpectedBytes(
                image + kUploadZeroFieldRva,
                kUploadZeroField)) {
            verdict_.store(
                HdrParameterProbeVerdict::kUnexpectedUploadFields,
                std::memory_order_release);
            return {
                HdrParameterProbeVerdict::kUnexpectedUploadFields,
                image,
            };
        }
        if (!hasExpectedBytes(image + kResolverRva, kResolverIdentity)) {
            verdict_.store(
                HdrParameterProbeVerdict::kUnexpectedResolver,
                std::memory_order_release);
            return {
                HdrParameterProbeVerdict::kUnexpectedResolver,
                image,
            };
        }

        verdict_.store(
            HdrParameterProbeVerdict::kReady,
            std::memory_order_release);
        return {
            HdrParameterProbeVerdict::kReady,
            image,
        };
    }

    void HdrParameterProbe::observeHdrRaster(
        void* parameterWrapper) noexcept
    {
        if (verdict_.load(std::memory_order_acquire) !=
                HdrParameterProbeVerdict::kReady ||
            captureState_.load(std::memory_order_acquire) ==
                CaptureState::kCaptured) {
            return;
        }

        const auto observation =
            observations_.fetch_add(1, std::memory_order_relaxed) + 1;
        if (observation != 1 && (observation & kRetryMask) != 1) {
            return;
        }

        auto expected = CaptureState::kPending;
        if (!captureState_.compare_exchange_strong(
                expected,
                CaptureState::kCapturing,
                std::memory_order_acq_rel)) {
            return;
        }
        attempts_.fetch_add(1, std::memory_order_relaxed);

        const auto read = readCurrent(parameterWrapper);
        if (read.verdict ==
                NativeHdrParameterReadVerdict::kUnreadableWrapper ||
            read.verdict ==
                NativeHdrParameterReadVerdict::kUnreadableBlock ||
            read.verdict ==
                NativeHdrParameterReadVerdict::kProbeUnavailable) {
            readFailures_.fetch_add(1, std::memory_order_relaxed);
            captureState_.store(
                CaptureState::kPending,
                std::memory_order_release);
            return;
        }

        if (!read.accepted()) {
            nonFiniteSamples_.fetch_add(1, std::memory_order_relaxed);
            captureState_.store(
                CaptureState::kPending,
                std::memory_order_release);
            return;
        }

        wrapper_.store(read.wrapper, std::memory_order_relaxed);
        parameterBlock_.store(
            read.parameterBlock,
            std::memory_order_relaxed);
        for (std::size_t index = 0;
             index < parameterBits_.size();
             ++index) {
            parameterBits_[index].store(
                std::bit_cast<std::uint32_t>(
                    read.parameters.values[index]),
                std::memory_order_relaxed);
        }
        captureState_.store(
            CaptureState::kCaptured,
            std::memory_order_release);
    }

    NativeHdrParameterRead HdrParameterProbe::readCurrent(
        void* parameterWrapper) const noexcept
    {
        NativeHdrParameterRead result{};
        if (verdict_.load(std::memory_order_acquire) !=
            HdrParameterProbeVerdict::kReady) {
            return result;
        }

        result.wrapper = reinterpret_cast<std::uintptr_t>(
            parameterWrapper);
        if (!readAddress(
                result.wrapper,
                &result.parameterBlock,
                sizeof(result.parameterBlock))) {
            result.verdict =
                NativeHdrParameterReadVerdict::kUnreadableWrapper;
            return result;
        }

        std::array<std::byte, kNativeHdrParameterByteCount> bytes{};
        if (!readAddress(
                result.parameterBlock,
                bytes.data(),
                bytes.size())) {
            result.verdict =
                NativeHdrParameterReadVerdict::kUnreadableBlock;
            return result;
        }

        const auto inspection = inspectNativeHdrParameterBytes(bytes);
        if (!inspection.accepted()) {
            result.verdict =
                NativeHdrParameterReadVerdict::kNonFiniteValue;
            return result;
        }

        result.parameters = inspection.parameters;
        result.verdict = NativeHdrParameterReadVerdict::kAccepted;
        return result;
    }

    HdrParameterProbeSnapshot HdrParameterProbe::snapshot() const noexcept
    {
        HdrParameterProbeSnapshot result{};
        result.observations =
            observations_.load(std::memory_order_relaxed);
        result.attempts = attempts_.load(std::memory_order_relaxed);
        result.readFailures =
            readFailures_.load(std::memory_order_relaxed);
        result.nonFiniteSamples =
            nonFiniteSamples_.load(std::memory_order_relaxed);
        result.captured =
            captureState_.load(std::memory_order_acquire) ==
            CaptureState::kCaptured;
        if (!result.captured) {
            return result;
        }

        result.wrapper = wrapper_.load(std::memory_order_relaxed);
        result.parameterBlock =
            parameterBlock_.load(std::memory_order_relaxed);
        for (std::size_t index = 0;
             index < parameterBits_.size();
             ++index) {
            result.parameters.values[index] = std::bit_cast<float>(
                parameterBits_[index].load(std::memory_order_relaxed));
        }
        return result;
    }

    void HdrParameterProbe::reportStatus() noexcept
    {
        const auto current = snapshot();
        if (current.captured && !reportedCapture_) {
            const auto& p = current.parameters.values;
            logging::info(
                "Native HDR parameter census: wrapper=0x{:X}, block=0x{:X}, observations={}, attempts={}, p00={:.9g}, p04={:.9g}, p10={:.9g}, p14={:.9g}, p20={:.9g}, p24={:.9g}, p28={:.9g}, p2C={:.9g}, p30={:.9g}, p34={:.9g}, p38={:.9g}, p3C={:.9g}, p58={:.9g}, p5C={:.9g}, p60={:.9g}, p64={:.9g}.",
                current.wrapper,
                current.parameterBlock,
                current.observations,
                current.attempts,
                p[0],
                p[1],
                p[2],
                p[3],
                p[4],
                p[5],
                p[6],
                p[7],
                p[8],
                p[9],
                p[10],
                p[11],
                p[12],
                p[13],
                p[14],
                p[15]);
            reportedCapture_ = true;
        }
        if (current.readFailures != reportedReadFailures_) {
            logging::warn(
                "Native HDR parameter census has {} bounded wrapper/block read failures across {} attempts.",
                current.readFailures,
                current.attempts);
            reportedReadFailures_ = current.readFailures;
        }
        if (current.nonFiniteSamples != reportedNonFiniteSamples_) {
            logging::warn(
                "Native HDR parameter census rejected {} non-finite samples across {} attempts.",
                current.nonFiniteSamples,
                current.attempts);
            reportedNonFiniteSamples_ = current.nonFiniteSamples;
        }
    }

    const char* hdrParameterProbeVerdictName(
        const HdrParameterProbeVerdict verdict) noexcept
    {
        switch (verdict) {
        case HdrParameterProbeVerdict::kReady:
            return "ready";
        case HdrParameterProbeVerdict::kNoExecutableImage:
            return "no_executable_image";
        case HdrParameterProbeVerdict::kUnexpectedDispatcherBridge:
            return "unexpected_dispatcher_bridge";
        case HdrParameterProbeVerdict::kUnexpectedRasterBridge:
            return "unexpected_raster_bridge";
        case HdrParameterProbeVerdict::kUnexpectedUploadWrapper:
            return "unexpected_upload_wrapper";
        case HdrParameterProbeVerdict::kUnexpectedUploadFields:
            return "unexpected_upload_fields";
        case HdrParameterProbeVerdict::kUnexpectedResolver:
            return "unexpected_resolver";
        default:
            return "unknown";
        }
    }
}
