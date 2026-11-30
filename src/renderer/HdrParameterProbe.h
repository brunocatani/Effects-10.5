#pragma once

#include "renderer/HdrParameterLayout.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace effects_10_5::renderer
{
    enum class HdrParameterProbeVerdict : std::uint8_t
    {
        kReady,
        kNoExecutableImage,
        kUnexpectedDispatcherBridge,
        kUnexpectedRasterBridge,
        kUnexpectedUploadWrapper,
        kUnexpectedUploadFields,
        kUnexpectedResolver,
    };

    struct HdrParameterProbeInspection
    {
        HdrParameterProbeVerdict verdict{
            HdrParameterProbeVerdict::kNoExecutableImage
        };
        std::uintptr_t imageBase{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == HdrParameterProbeVerdict::kReady;
        }
    };

    struct HdrParameterProbeSnapshot
    {
        bool captured{};
        std::uint64_t observations{};
        std::uint64_t attempts{};
        std::uint64_t readFailures{};
        std::uint64_t nonFiniteSamples{};
        std::uintptr_t wrapper{};
        std::uintptr_t parameterBlock{};
        NativeHdrParameterValues parameters{};
    };

    enum class NativeHdrParameterReadVerdict : std::uint8_t
    {
        kAccepted,
        kProbeUnavailable,
        kUnreadableWrapper,
        kUnreadableBlock,
        kNonFiniteValue,
    };

    struct NativeHdrParameterRead
    {
        NativeHdrParameterReadVerdict verdict{
            NativeHdrParameterReadVerdict::kProbeUnavailable
        };
        std::uintptr_t wrapper{};
        std::uintptr_t parameterBlock{};
        NativeHdrParameterValues parameters{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == NativeHdrParameterReadVerdict::kAccepted;
        }
    };

    class HdrParameterProbe final
    {
    public:
        [[nodiscard]] static HdrParameterProbe& get() noexcept;

        [[nodiscard]] HdrParameterProbeInspection initialize() noexcept;
        [[nodiscard]] NativeHdrParameterRead readCurrent(
            void* parameterWrapper) const noexcept;
        void observeHdrRaster(void* parameterWrapper) noexcept;
        [[nodiscard]] HdrParameterProbeSnapshot snapshot() const noexcept;
        void reportStatus() noexcept;

        HdrParameterProbe(const HdrParameterProbe&) = delete;
        HdrParameterProbe& operator=(const HdrParameterProbe&) = delete;

    private:
        enum class CaptureState : std::uint8_t
        {
            kPending,
            kCapturing,
            kCaptured,
        };

        HdrParameterProbe() = default;

        std::atomic<HdrParameterProbeVerdict> verdict_{
            HdrParameterProbeVerdict::kNoExecutableImage
        };
        std::atomic<CaptureState> captureState_{ CaptureState::kPending };
        std::atomic<std::uint64_t> observations_{};
        std::atomic<std::uint64_t> attempts_{};
        std::atomic<std::uint64_t> readFailures_{};
        std::atomic<std::uint64_t> nonFiniteSamples_{};
        std::atomic<std::uintptr_t> wrapper_{};
        std::atomic<std::uintptr_t> parameterBlock_{};
        std::array<
            std::atomic<std::uint32_t>,
            kNativeHdrParameterOffsets.size()>
            parameterBits_{};

        // Accessed only by the background reporter thread.
        bool reportedCapture_{};
        std::uint64_t reportedReadFailures_{};
        std::uint64_t reportedNonFiniteSamples_{};
    };

    [[nodiscard]] const char* hdrParameterProbeVerdictName(
        HdrParameterProbeVerdict verdict) noexcept;
}
