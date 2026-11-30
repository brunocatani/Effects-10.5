#pragma once

#include <d3d11.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace effects_10_5::renderer
{
    enum class WaterDrawFamily : std::uint8_t
    {
        kDrawIndexed,
        kDraw,
        kDrawIndexedInstanced,
        kDrawInstanced
    };

    enum class WaterShaderProbeStage : std::uint8_t
    {
        kUnavailable,
        kShaderIdentified,
        kShaderBound,
        kResourcesRejected,
        kReady
    };

    struct WaterShaderProbeSnapshot final
    {
        std::uint64_t shaderMatches{};
        std::uint64_t shaderBinds{};
        std::uint64_t drawAttempts{};
        std::uint64_t captures{};
        std::uint64_t resourceRejections{};
        std::uint64_t checksumLow{};
        std::uint64_t checksumHigh{};
        std::uint32_t bytecodeSize{};
        std::uint32_t descriptor{};
        std::uint32_t contractFlags{};
        std::uint32_t reflectionSlot{};
        std::uint32_t refractionSlot{};
        std::uint32_t cubemapSlot{};
        std::uint32_t perTechniqueSlot{};
        std::uint32_t perMaterialSlot{};
        std::uint32_t perGeometrySlot{};
        std::uint32_t reflectionViewDimension{};
        std::uint32_t reflectionFormat{};
        std::uint32_t reflectionWidth{};
        std::uint32_t reflectionHeight{};
        std::uint32_t reflectionArraySize{};
        std::uint32_t cubemapViewDimension{};
        std::uint32_t cubemapFormat{};
        std::uint32_t cubemapWidth{};
        std::uint32_t cubemapHeight{};
        std::uint32_t cubemapArraySize{};
        std::uint32_t outputViewDimension{};
        std::uint32_t outputFormat{};
        std::uint32_t outputWidth{};
        std::uint32_t outputHeight{};
        std::uint32_t outputArraySize{};
        std::uint32_t perTechniqueBytes{};
        std::uint32_t perMaterialBytes{};
        std::uint32_t perGeometryBytes{};
        std::uint32_t primaryCount{};
        std::uint32_t instanceCount{};
        WaterDrawFamily drawFamily{ WaterDrawFamily::kDrawIndexed };
        WaterShaderProbeStage stage{ WaterShaderProbeStage::kUnavailable };
        bool exactIdentity{};
        bool completeContract{};
    };

    class WaterShaderProbe final
    {
    public:
        static constexpr std::uint32_t kUnknownDescriptor = UINT32_MAX;

        [[nodiscard]] static WaterShaderProbe& get() noexcept;

        [[nodiscard]] bool observeShaderCreated(
            const void* bytecode,
            std::size_t bytecodeLength,
            std::uint32_t& exactDescriptor) noexcept;
        void observeShaderClassification(
            bool target,
            std::uint32_t exactDescriptor = kUnknownDescriptor) noexcept;
        void captureBoundState(
            ID3D11DeviceContext* context,
            WaterDrawFamily family,
            std::uint32_t primaryCount,
            std::uint32_t instanceCount) noexcept;
        [[nodiscard]] WaterShaderProbeSnapshot snapshot() const noexcept;
        void reportStatus() noexcept;

        WaterShaderProbe(const WaterShaderProbe&) = delete;
        WaterShaderProbe& operator=(const WaterShaderProbe&) = delete;

    private:
        WaterShaderProbe() = default;

        mutable std::mutex mutex_;
        WaterShaderProbeSnapshot snapshot_;
        std::atomic_bool targetBound_{};
        std::atomic_bool captureInProgress_{};
        std::atomic_bool ready_{};
        std::atomic<std::uint32_t> activeDescriptor_{ kUnknownDescriptor };
        std::atomic<std::uint32_t> captureAttempts_{};
        std::atomic<std::uint64_t> statusSerial_{};
        std::uint64_t reportedSerial_{};
    };
}
