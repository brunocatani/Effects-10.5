#pragma once

#include "renderer/CensusModel.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace effects_10_5::renderer
{
    struct CensusSnapshot
    {
        std::uint64_t totalDispatches{};
        std::uint64_t hdrRasterDispatches{};
        std::uint64_t hdrHybridDispatches{};
        std::uint64_t managerReadFailures{};
        std::uintptr_t manager{};
        std::uintptr_t effectTable{};
        std::uintptr_t hdrRasterEffect{};
        std::uintptr_t hdrHybridEffect{};
        std::uintptr_t lastParameterBlock{};
        std::uintptr_t lastEffect{};
        std::uint32_t lastSourceTarget{};
        std::uint32_t lastDestinationTarget{};
        std::uintptr_t lastAuxiliary{};
        std::uint32_t lastThreadId{};
    };

    class CensusRuntime final
    {
    public:
        [[nodiscard]] static CensusRuntime& get() noexcept;

        [[nodiscard]] EffectKind record(
            void* manager,
            void* parameterBlock,
            void* effect,
            std::uint32_t sourceTarget,
            std::uint32_t destinationTarget,
            std::uintptr_t auxiliary) noexcept;
        [[nodiscard]] CensusSnapshot snapshot() const noexcept;
        [[nodiscard]] bool startReporter(
            std::chrono::milliseconds interval) noexcept;

        CensusRuntime(const CensusRuntime&) = delete;
        CensusRuntime& operator=(const CensusRuntime&) = delete;

    private:
        CensusRuntime() = default;
        void tryCaptureManager(
            std::uintptr_t manager,
            std::uint64_t dispatchOrdinal) noexcept;
        void reporterMain(
            std::stop_token stopToken,
            std::chrono::milliseconds interval) noexcept;

        std::atomic<std::uint64_t> totalDispatches_{};
        std::atomic<std::uint64_t> hdrRasterDispatches_{};
        std::atomic<std::uint64_t> hdrHybridDispatches_{};
        std::atomic<std::uint64_t> managerReadFailures_{};
        std::atomic<std::uintptr_t> manager_{};
        std::atomic<std::uintptr_t> effectTable_{};
        std::atomic<std::uintptr_t> hdrRasterEffect_{};
        std::atomic<std::uintptr_t> hdrHybridEffect_{};
        std::atomic<std::uintptr_t> lastParameterBlock_{};
        std::atomic<std::uintptr_t> lastEffect_{};
        std::atomic<std::uint32_t> lastSourceTarget_{};
        std::atomic<std::uint32_t> lastDestinationTarget_{};
        std::atomic<std::uintptr_t> lastAuxiliary_{};
        std::atomic<std::uint32_t> lastThreadId_{};
        std::atomic_bool reporterStarted_{};

        // Reporter-only synchronization. The render detour never takes this
        // mutex and never performs I/O, formatting, or allocation.
        std::mutex reporterMutex_;
        std::condition_variable_any reporterWake_;
        std::jthread reporter_;
    };
}
