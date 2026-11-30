#pragma once

#include <atomic>
#include <cstdint>

namespace effects_10_5::renderer
{
    using RuntimeActivityMask = std::uint16_t;

    inline constexpr RuntimeActivityMask kRuntimeActivityEffects = 1U << 0U;
    inline constexpr RuntimeActivityMask kRuntimeActivityDFLight = 1U << 1U;
    inline constexpr RuntimeActivityMask kRuntimeActivityComplexParallax =
        1U << 2U;
    inline constexpr RuntimeActivityMask kRuntimeActivityAll =
        kRuntimeActivityEffects | kRuntimeActivityDFLight |
        kRuntimeActivityComplexParallax;

    struct RuntimeActivitySnapshot final
    {
        RuntimeActivityMask active{};
        RuntimeActivityMask transitions{};

        [[nodiscard]] constexpr bool allows(
            const RuntimeActivityMask activity) const noexcept
        {
            return (active & activity) == activity;
        }
    };

    namespace detail
    {
        inline constexpr std::uint32_t kRuntimeActivityBits = 16U;
        inline constexpr std::uint32_t kRuntimeActivityLowMask = 0xFFFFU;

        [[nodiscard]] constexpr std::uint32_t encodeRuntimeActivityState(
            const RuntimeActivityMask active,
            const RuntimeActivityMask transitions) noexcept
        {
            return static_cast<std::uint32_t>(active) |
                (static_cast<std::uint32_t>(transitions) <<
                    kRuntimeActivityBits);
        }

        [[nodiscard]] constexpr RuntimeActivitySnapshot
            decodeRuntimeActivityState(const std::uint32_t state) noexcept
        {
            return {
                .active = static_cast<RuntimeActivityMask>(
                    state & kRuntimeActivityLowMask),
                .transitions = static_cast<RuntimeActivityMask>(
                    state >> kRuntimeActivityBits),
            };
        }

        // One process-lifetime atomic is shared by every render interception
        // boundary. The low half is the active mask and the high half carries
        // transitions until the immediate render thread consumes them.
        static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
        alignas(64) inline constinit std::atomic<std::uint32_t>
            runtimeActivityState{
            encodeRuntimeActivityState(
                kRuntimeActivityAll,
                kRuntimeActivityAll)
        };
    }

    [[nodiscard]] constexpr RuntimeActivityMask makeRuntimeActivityMask(
        const bool effectsEnabled,
        const bool skylightingEnabled,
        const bool reflectionsEnabled,
        const bool puddleReflectionsEnabled,
        const bool complexParallaxEnabled) noexcept
    {
        if (!effectsEnabled) {
            return 0;
        }

        RuntimeActivityMask activity = kRuntimeActivityEffects;
        if (skylightingEnabled || reflectionsEnabled ||
            puddleReflectionsEnabled) {
            activity |= kRuntimeActivityDFLight;
        }
        if (complexParallaxEnabled) {
            activity |= kRuntimeActivityComplexParallax;
        }
        return activity;
    }

    void publishRuntimeActivity(RuntimeActivityMask activity) noexcept;

    [[nodiscard]] inline RuntimeActivitySnapshot runtimeActivitySnapshot()
        noexcept
    {
        return detail::decodeRuntimeActivityState(
            detail::runtimeActivityState.load(std::memory_order_acquire));
    }

    [[nodiscard]] inline RuntimeActivityMask
        consumeRuntimeActivityTransitions() noexcept
    {
        auto observed = detail::runtimeActivityState.load(
            std::memory_order_acquire);
        for (;;) {
            const auto current =
                detail::decodeRuntimeActivityState(observed);
            if (current.transitions == 0) {
                return 0;
            }
            const auto desired = detail::encodeRuntimeActivityState(
                current.active,
                0);
            if (detail::runtimeActivityState.compare_exchange_weak(
                    observed,
                    desired,
                    std::memory_order_acq_rel,
                    std::memory_order_acquire)) {
                return current.transitions;
            }
        }
    }
}
