#include "PCH.h"

#include "renderer/CensusRuntime.h"

#include "profile/ProfileRuntime.h"
#include "renderer/HdrParameterProbe.h"
#include "renderer/RGameLutHook.h"
#include "renderer/RenderTargetProbe.h"
#include "support/Logger.h"

namespace effects_10_5::renderer
{
    namespace
    {
        constexpr std::uintptr_t kEffectTableOffset = 0x18;
        constexpr std::size_t kHdrRasterIndex = 3;
        constexpr std::size_t kHdrHybridIndex = 4;
        constexpr std::uint64_t kManagerRetryMask = 0x3FF;

        [[nodiscard]] bool readPointer(
            const std::uintptr_t address,
            std::uintptr_t& value) noexcept
        {
            SIZE_T bytesRead = 0;
            value = 0;
            return address != 0 &&
                ReadProcessMemory(
                    GetCurrentProcess(),
                    reinterpret_cast<const void*>(address),
                    &value,
                    sizeof(value),
                    &bytesRead) != FALSE &&
                bytesRead == sizeof(value);
        }
    }

    CensusRuntime& CensusRuntime::get() noexcept
    {
        // The plugin is never unloaded during a game session. Keeping this
        // service process-lifetime also ensures the detour cannot observe a
        // destroyed counter store.
        static auto* runtime = new CensusRuntime();
        return *runtime;
    }

    EffectKind CensusRuntime::record(
        void* manager,
        void* parameterBlock,
        void* effect,
        const std::uint32_t sourceTarget,
        const std::uint32_t destinationTarget,
        const std::uintptr_t auxiliary) noexcept
    {
        const auto ordinal =
            totalDispatches_.fetch_add(1, std::memory_order_relaxed) + 1;
        const auto managerAddress =
            reinterpret_cast<std::uintptr_t>(manager);
        const auto knownManager = manager_.load(std::memory_order_acquire);
        if (managerAddress != 0 && managerAddress != knownManager &&
            (ordinal == 1 || (ordinal & kManagerRetryMask) == 1)) {
            tryCaptureManager(managerAddress, ordinal);
        }

        const auto effectAddress =
            reinterpret_cast<std::uintptr_t>(effect);
        const auto kind = classifyEffect(
            effectAddress,
            hdrRasterEffect_.load(std::memory_order_relaxed),
            hdrHybridEffect_.load(std::memory_order_relaxed));
        if (kind == EffectKind::kOther) {
            return kind;
        }

        if (kind == EffectKind::kHdrRaster) {
            hdrRasterDispatches_.fetch_add(1, std::memory_order_relaxed);
        } else {
            hdrHybridDispatches_.fetch_add(1, std::memory_order_relaxed);
        }

        lastParameterBlock_.store(
            reinterpret_cast<std::uintptr_t>(parameterBlock),
            std::memory_order_relaxed);
        lastEffect_.store(effectAddress, std::memory_order_relaxed);
        lastSourceTarget_.store(sourceTarget, std::memory_order_relaxed);
        lastDestinationTarget_.store(
            destinationTarget,
            std::memory_order_relaxed);
        lastAuxiliary_.store(auxiliary, std::memory_order_relaxed);
        lastThreadId_.store(GetCurrentThreadId(), std::memory_order_relaxed);
        return kind;
    }

    CensusSnapshot CensusRuntime::snapshot() const noexcept
    {
        return {
            .totalDispatches =
                totalDispatches_.load(std::memory_order_relaxed),
            .hdrRasterDispatches =
                hdrRasterDispatches_.load(std::memory_order_relaxed),
            .hdrHybridDispatches =
                hdrHybridDispatches_.load(std::memory_order_relaxed),
            .managerReadFailures =
                managerReadFailures_.load(std::memory_order_relaxed),
            .manager = manager_.load(std::memory_order_acquire),
            .effectTable = effectTable_.load(std::memory_order_relaxed),
            .hdrRasterEffect =
                hdrRasterEffect_.load(std::memory_order_relaxed),
            .hdrHybridEffect =
                hdrHybridEffect_.load(std::memory_order_relaxed),
            .lastParameterBlock =
                lastParameterBlock_.load(std::memory_order_relaxed),
            .lastEffect = lastEffect_.load(std::memory_order_relaxed),
            .lastSourceTarget =
                lastSourceTarget_.load(std::memory_order_relaxed),
            .lastDestinationTarget =
                lastDestinationTarget_.load(std::memory_order_relaxed),
            .lastAuxiliary =
                lastAuxiliary_.load(std::memory_order_relaxed),
            .lastThreadId =
                lastThreadId_.load(std::memory_order_relaxed),
        };
    }

    bool CensusRuntime::startReporter(
        const std::chrono::milliseconds interval) noexcept
    {
        auto expected = false;
        if (!reporterStarted_.compare_exchange_strong(
                expected,
                true,
                std::memory_order_acq_rel)) {
            return true;
        }

        try {
            reporter_ = std::jthread(
                [this, interval](const std::stop_token stopToken) noexcept {
                    reporterMain(stopToken, interval);
                });
            return true;
        } catch (...) {
            reporterStarted_.store(false, std::memory_order_release);
            return false;
        }
    }

    void CensusRuntime::tryCaptureManager(
        const std::uintptr_t manager,
        const std::uint64_t) noexcept
    {
        std::uintptr_t table = 0;
        std::uintptr_t hdrRaster = 0;
        std::uintptr_t hdrHybrid = 0;
        if (!readPointer(manager + kEffectTableOffset, table) ||
            !readPointer(
                table + (kHdrRasterIndex * sizeof(std::uintptr_t)),
                hdrRaster) ||
            !readPointer(
                table + (kHdrHybridIndex * sizeof(std::uintptr_t)),
                hdrHybrid) ||
            hdrRaster == 0 || hdrHybrid == 0) {
            managerReadFailures_.fetch_add(1, std::memory_order_relaxed);
            return;
        }

        effectTable_.store(table, std::memory_order_relaxed);
        hdrRasterEffect_.store(hdrRaster, std::memory_order_relaxed);
        hdrHybridEffect_.store(hdrHybrid, std::memory_order_relaxed);
        manager_.store(manager, std::memory_order_release);
    }

    void CensusRuntime::reporterMain(
        const std::stop_token stopToken,
        const std::chrono::milliseconds interval) noexcept
    {
        std::uint64_t lastReportedDispatches = 0;
        std::unique_lock lock{ reporterMutex_ };
        while (!stopToken.stop_requested()) {
            reporterWake_.wait_for(
                lock,
                stopToken,
                interval,
                []() noexcept { return false; });
            if (stopToken.stop_requested()) {
                break;
            }

            lock.unlock();
            const auto current = snapshot();
            if (current.totalDispatches != lastReportedDispatches) {
                logging::info(
                    "Renderer census: total={}, hdrRaster={}, hdrHybrid={}, managerFailures={}, manager=0x{:X}, table=0x{:X}, entry3=0x{:X}, entry4=0x{:X}, lastParams=0x{:X}, lastEffect=0x{:X}, source=0x{:X}, destination=0x{:X}, auxiliary=0x{:X}, thread={}.",
                    current.totalDispatches,
                    current.hdrRasterDispatches,
                    current.hdrHybridDispatches,
                    current.managerReadFailures,
                    current.manager,
                    current.effectTable,
                    current.hdrRasterEffect,
                    current.hdrHybridEffect,
                    current.lastParameterBlock,
                    current.lastEffect,
                    current.lastSourceTarget,
                    current.lastDestinationTarget,
                    current.lastAuxiliary,
                    current.lastThreadId);
                lastReportedDispatches = current.totalDispatches;
            }
            reportRGameLutHookStatus();
            HdrParameterProbe::get().reportStatus();
            RenderTargetProbe::get().reportNewCaptures();
            profile::ProfileRuntime::get().reportStatus();
            lock.lock();
        }
    }
}
