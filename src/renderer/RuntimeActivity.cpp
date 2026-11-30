#include "PCH.h"

#include "renderer/RuntimeActivity.h"

#include "renderer/SceneDepthProvider.h"

namespace effects_10_5::renderer
{
    void publishRuntimeActivity(
        const RuntimeActivityMask activity) noexcept
    {
        auto observed = detail::runtimeActivityState.load(
            std::memory_order_acquire);
        for (;;) {
            const auto current =
                detail::decodeRuntimeActivityState(observed);
            const auto changed = static_cast<RuntimeActivityMask>(
                current.active ^ activity);
            const auto pending = static_cast<RuntimeActivityMask>(
                current.transitions | changed);
            const auto desired = detail::encodeRuntimeActivityState(
                activity,
                pending);
            if (detail::runtimeActivityState.compare_exchange_weak(
                    observed,
                    desired,
                    std::memory_order_acq_rel,
                    std::memory_order_acquire)) {
                break;
            }
        }

        if ((activity & kRuntimeActivityEffects) == 0) {
            SceneDepthProvider::get().setCaptureRequired(false);
        }
    }
}
