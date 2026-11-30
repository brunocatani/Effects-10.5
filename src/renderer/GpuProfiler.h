#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

namespace effects_10_5::renderer
{
    enum class GpuProfileStage : std::uint8_t
    {
        kEffectsTotal,
        kInputTransport,
        kDepthExtract,
        kPresetPreparation,
        kPresetPrePass,
        kPresetDownsample,
        kPresetBloom,
        kPresetLens,
        kPresetAdaptation,
        kSsao,
        kContactShadows,
        kSkylighting,
        kLightingComposite,
        kReflections,
        kPresetMain,
        kOutputCommit,
        kColorFilter,
        kComplexParallax,
        kCount,
    };

    inline constexpr std::size_t kGpuProfileStageCount =
        static_cast<std::size_t>(GpuProfileStage::kCount);

    struct GpuProfileStageSnapshot final
    {
        double averageMilliseconds{};
        double latestMilliseconds{};
        std::uint64_t samples{};
    };

    struct GpuProfileSnapshot final
    {
        std::array<GpuProfileStageSnapshot, kGpuProfileStageCount> stages{};
        std::uint64_t submittedFrames{};
        std::uint64_t resolvedFrames{};
        std::uint64_t droppedFrames{};
        std::uint64_t disjointFrames{};
        std::uint64_t queryFailures{};
        bool initialized{};
    };

    [[nodiscard]] inline constexpr std::string_view gpuProfileStageName(
        const GpuProfileStage stage) noexcept
    {
        constexpr std::array names{
            std::string_view{ "total" },
            std::string_view{ "input" },
            std::string_view{ "depth" },
            std::string_view{ "presetPreparation" },
            std::string_view{ "presetPrePass" },
            std::string_view{ "presetDownsample" },
            std::string_view{ "presetBloom" },
            std::string_view{ "presetLens" },
            std::string_view{ "presetAdaptation" },
            std::string_view{ "ssao" },
            std::string_view{ "contact" },
            std::string_view{ "skylighting" },
            std::string_view{ "lightingComposite" },
            std::string_view{ "reflections" },
            std::string_view{ "presetMain" },
            std::string_view{ "output" },
            std::string_view{ "colorFilter" },
            std::string_view{ "parallax" },
        };
        const auto index = static_cast<std::size_t>(stage);
        return index < names.size() ? names[index] : std::string_view{};
    }

    template <std::size_t MaxSpans, std::size_t RingSize = 4>
    class GpuFrameProfiler final
    {
        static_assert(MaxSpans > 0);
        static_assert(RingSize > 1);
        static constexpr std::uint64_t kSampleInterval = 60;

    public:
        struct SpanToken final
        {
            std::uint32_t slot{};
            std::uint32_t span{};
            std::uint64_t generation{};
            bool active{};
        };

        class ScopedFrame final
        {
        public:
            ScopedFrame() noexcept = default;
            ScopedFrame(
                GpuFrameProfiler* profiler,
                ID3D11DeviceContext* context) noexcept :
                profiler_(profiler),
                context_(context)
            {
                if (!profiler_ || !context_ ||
                    !profiler_->beginFrame(context_)) {
                    profiler_ = nullptr;
                    context_ = nullptr;
                }
            }

            ~ScopedFrame() noexcept
            {
                if (profiler_ && context_) {
                    profiler_->endFrame(context_);
                }
            }

            ScopedFrame(const ScopedFrame&) = delete;
            ScopedFrame& operator=(const ScopedFrame&) = delete;
            ScopedFrame(ScopedFrame&& other) noexcept :
                profiler_(std::exchange(other.profiler_, nullptr)),
                context_(std::exchange(other.context_, nullptr))
            {}
            ScopedFrame& operator=(ScopedFrame&&) = delete;

            [[nodiscard]] bool active() const noexcept
            {
                return profiler_ != nullptr;
            }

        private:
            GpuFrameProfiler* profiler_{};
            ID3D11DeviceContext* context_{};
        };

        class ScopedSpan final
        {
        public:
            ScopedSpan() noexcept = default;
            ScopedSpan(
                GpuFrameProfiler* profiler,
                ID3D11DeviceContext* context,
                const GpuProfileStage stage) noexcept :
                profiler_(profiler),
                context_(context)
            {
                if (!profiler_ || !context_) {
                    profiler_ = nullptr;
                    context_ = nullptr;
                    return;
                }
                token_ = profiler_->beginSpan(context_, stage);
                if (!token_.active) {
                    profiler_ = nullptr;
                    context_ = nullptr;
                }
            }

            ~ScopedSpan() noexcept
            {
                if (profiler_ && context_) {
                    profiler_->endSpan(context_, token_);
                }
            }

            ScopedSpan(const ScopedSpan&) = delete;
            ScopedSpan& operator=(const ScopedSpan&) = delete;
            ScopedSpan(ScopedSpan&& other) noexcept :
                profiler_(std::exchange(other.profiler_, nullptr)),
                context_(std::exchange(other.context_, nullptr)),
                token_(other.token_)
            {
                other.token_ = {};
            }
            ScopedSpan& operator=(ScopedSpan&&) = delete;

        private:
            GpuFrameProfiler* profiler_{};
            ID3D11DeviceContext* context_{};
            SpanToken token_{};
        };

        [[nodiscard]] bool initialize(ID3D11Device* device) noexcept
        {
            if (!device) {
                return false;
            }
            if (device_.Get() == device &&
                initialized_.load(std::memory_order_acquire)) {
                return true;
            }

            reset();
            device_ = device;
            for (auto& slot : slots_) {
                D3D11_QUERY_DESC disjointDescription{
                    .Query = D3D11_QUERY_TIMESTAMP_DISJOINT,
                };
                if (FAILED(device_->CreateQuery(
                        &disjointDescription,
                        slot.disjoint.GetAddressOf()))) {
                    reset();
                    return false;
                }
                D3D11_QUERY_DESC timestampDescription{
                    .Query = D3D11_QUERY_TIMESTAMP,
                };
                for (auto& timestamp : slot.timestamps) {
                    if (FAILED(device_->CreateQuery(
                            &timestampDescription,
                            timestamp.GetAddressOf()))) {
                        reset();
                        return false;
                    }
                }
            }
            initialized_.store(true, std::memory_order_release);
            return true;
        }

        void reset() noexcept
        {
            activeSlot_ = kNoActiveSlot;
            nextSlot_ = 0;
            frameAttempts_ = 0;
            initialized_.store(false, std::memory_order_release);
            for (auto& slot : slots_) {
                slot = {};
            }
            device_.Reset();
            for (std::size_t stage = 0;
                 stage < kGpuProfileStageCount;
                 ++stage) {
                totalNanoseconds_[stage].store(0, std::memory_order_relaxed);
                latestNanoseconds_[stage].store(0, std::memory_order_relaxed);
                stageSamples_[stage].store(0, std::memory_order_relaxed);
            }
            submittedFrames_.store(0, std::memory_order_relaxed);
            resolvedFrames_.store(0, std::memory_order_relaxed);
            droppedFrames_.store(0, std::memory_order_relaxed);
            disjointFrames_.store(0, std::memory_order_relaxed);
            queryFailures_.store(0, std::memory_order_relaxed);
        }

        [[nodiscard]] ScopedFrame scopedFrame(
            ID3D11DeviceContext* context) noexcept
        {
            return ScopedFrame(this, context);
        }

        [[nodiscard]] ScopedSpan scopedSpan(
            ID3D11DeviceContext* context,
            const GpuProfileStage stage) noexcept
        {
            return ScopedSpan(this, context, stage);
        }

        void poll(ID3D11DeviceContext* context) noexcept
        {
            if (!initialized_.load(std::memory_order_acquire) || !context) {
                return;
            }
            for (auto& slot : slots_) {
                if (!slot.pending) {
                    continue;
                }

                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
                const auto disjointResult = context->GetData(
                    slot.disjoint.Get(),
                    &disjoint,
                    sizeof(disjoint),
                    D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if (disjointResult == S_FALSE) {
                    continue;
                }
                if (FAILED(disjointResult)) {
                    slot.pending = false;
                    queryFailures_.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                if (disjoint.Disjoint || disjoint.Frequency == 0) {
                    slot.pending = false;
                    disjointFrames_.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }

                std::array<std::uint64_t, MaxSpans> starts{};
                std::array<std::uint64_t, MaxSpans> ends{};
                bool ready = true;
                for (std::size_t span = 0; span < slot.spanCount; ++span) {
                    const auto startResult = context->GetData(
                        slot.timestamps[span * 2].Get(),
                        &starts[span],
                        sizeof(starts[span]),
                        D3D11_ASYNC_GETDATA_DONOTFLUSH);
                    const auto endResult = context->GetData(
                        slot.timestamps[span * 2 + 1].Get(),
                        &ends[span],
                        sizeof(ends[span]),
                        D3D11_ASYNC_GETDATA_DONOTFLUSH);
                    if (startResult == S_FALSE || endResult == S_FALSE) {
                        ready = false;
                        break;
                    }
                    if (FAILED(startResult) || FAILED(endResult)) {
                        slot.pending = false;
                        queryFailures_.fetch_add(
                            1,
                            std::memory_order_relaxed);
                        ready = false;
                        break;
                    }
                }
                if (!slot.pending) {
                    continue;
                }
                if (!ready) {
                    continue;
                }

                std::array<std::uint64_t, kGpuProfileStageCount>
                    nanoseconds{};
                std::array<bool, kGpuProfileStageCount> observed{};
                for (std::size_t span = 0; span < slot.spanCount; ++span) {
                    const auto stage = static_cast<std::size_t>(
                        slot.stages[span]);
                    if (stage >= kGpuProfileStageCount ||
                        ends[span] < starts[span]) {
                        continue;
                    }
                    const long double duration =
                        static_cast<long double>(ends[span] - starts[span]) *
                        1000000000.0L /
                        static_cast<long double>(disjoint.Frequency);
                    nanoseconds[stage] += static_cast<std::uint64_t>(
                        std::llround(duration));
                    observed[stage] = true;
                }
                for (std::size_t stage = 0;
                     stage < kGpuProfileStageCount;
                     ++stage) {
                    if (!observed[stage]) {
                        continue;
                    }
                    totalNanoseconds_[stage].fetch_add(
                        nanoseconds[stage],
                        std::memory_order_relaxed);
                    latestNanoseconds_[stage].store(
                        nanoseconds[stage],
                        std::memory_order_relaxed);
                    stageSamples_[stage].fetch_add(
                        1,
                        std::memory_order_relaxed);
                }
                slot.pending = false;
                resolvedFrames_.fetch_add(1, std::memory_order_relaxed);
            }
        }

        [[nodiscard]] GpuProfileSnapshot snapshot() const noexcept
        {
            GpuProfileSnapshot result{};
            result.initialized = initialized_.load(
                std::memory_order_acquire);
            result.submittedFrames = submittedFrames_.load(
                std::memory_order_relaxed);
            result.resolvedFrames = resolvedFrames_.load(
                std::memory_order_relaxed);
            result.droppedFrames = droppedFrames_.load(
                std::memory_order_relaxed);
            result.disjointFrames = disjointFrames_.load(
                std::memory_order_relaxed);
            result.queryFailures = queryFailures_.load(
                std::memory_order_relaxed);
            for (std::size_t stage = 0;
                 stage < kGpuProfileStageCount;
                 ++stage) {
                const auto samples = stageSamples_[stage].load(
                    std::memory_order_relaxed);
                const auto total = totalNanoseconds_[stage].load(
                    std::memory_order_relaxed);
                const auto latest = latestNanoseconds_[stage].load(
                    std::memory_order_relaxed);
                result.stages[stage] = {
                    .averageMilliseconds = samples == 0 ? 0.0 :
                        static_cast<double>(total) /
                            static_cast<double>(samples) / 1000000.0,
                    .latestMilliseconds =
                        static_cast<double>(latest) / 1000000.0,
                    .samples = samples,
                };
            }
            return result;
        }

    private:
        struct Slot final
        {
            Microsoft::WRL::ComPtr<ID3D11Query> disjoint;
            std::array<Microsoft::WRL::ComPtr<ID3D11Query>, MaxSpans * 2>
                timestamps;
            std::array<GpuProfileStage, MaxSpans> stages{};
            std::uint32_t spanCount{};
            std::uint64_t generation{};
            bool pending{};
        };

        static constexpr std::uint32_t kNoActiveSlot =
            static_cast<std::uint32_t>(RingSize);

        [[nodiscard]] bool beginFrame(ID3D11DeviceContext* context) noexcept
        {
            poll(context);
            if (!initialized_.load(std::memory_order_acquire) || !context ||
                activeSlot_ != kNoActiveSlot) {
                return false;
            }
            const auto attempt = frameAttempts_++;
            if ((attempt % kSampleInterval) != 0) {
                return false;
            }
            auto& slot = slots_[nextSlot_];
            if (slot.pending) {
                droppedFrames_.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            slot.spanCount = 0;
            ++slot.generation;
            context->Begin(slot.disjoint.Get());
            activeSlot_ = nextSlot_;
            submittedFrames_.fetch_add(1, std::memory_order_relaxed);
            return true;
        }

        void endFrame(ID3D11DeviceContext* context) noexcept
        {
            if (!context || activeSlot_ >= RingSize) {
                return;
            }
            auto& slot = slots_[activeSlot_];
            context->End(slot.disjoint.Get());
            slot.pending = true;
            nextSlot_ = (activeSlot_ + 1U) % RingSize;
            activeSlot_ = kNoActiveSlot;
        }

        [[nodiscard]] SpanToken beginSpan(
            ID3D11DeviceContext* context,
            const GpuProfileStage stage) noexcept
        {
            if (!context || activeSlot_ >= RingSize) {
                return {};
            }
            auto& slot = slots_[activeSlot_];
            if (slot.spanCount >= MaxSpans) {
                return {};
            }
            const auto span = slot.spanCount++;
            slot.stages[span] = stage;
            context->End(slot.timestamps[span * 2].Get());
            return {
                .slot = activeSlot_,
                .span = span,
                .generation = slot.generation,
                .active = true,
            };
        }

        void endSpan(
            ID3D11DeviceContext* context,
            const SpanToken token) noexcept
        {
            if (!context || !token.active || token.slot >= RingSize) {
                return;
            }
            auto& slot = slots_[token.slot];
            if (token.generation != slot.generation ||
                token.span >= slot.spanCount) {
                return;
            }
            context->End(slot.timestamps[token.span * 2 + 1].Get());
        }

        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        std::array<Slot, RingSize> slots_{};
        std::array<std::atomic<std::uint64_t>, kGpuProfileStageCount>
            totalNanoseconds_{};
        std::array<std::atomic<std::uint64_t>, kGpuProfileStageCount>
            latestNanoseconds_{};
        std::array<std::atomic<std::uint64_t>, kGpuProfileStageCount>
            stageSamples_{};
        std::atomic<std::uint64_t> submittedFrames_{};
        std::atomic<std::uint64_t> resolvedFrames_{};
        std::atomic<std::uint64_t> droppedFrames_{};
        std::atomic<std::uint64_t> disjointFrames_{};
        std::atomic<std::uint64_t> queryFailures_{};
        std::uint32_t activeSlot_{ kNoActiveSlot };
        std::uint32_t nextSlot_{};
        std::uint64_t frameAttempts_{};
        std::atomic_bool initialized_{};
    };
}
