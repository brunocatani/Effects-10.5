#include "profile/Effects11FrameBridge.h"

#include <cmath>
#include <iostream>
#include <limits>

namespace
{
    [[nodiscard]] bool nearlyEqual(
        const float left,
        const float right) noexcept
    {
        return std::abs(left - right) < 0.000001F;
    }

    [[nodiscard]] bool expect(
        const bool condition,
        const char* message) noexcept
    {
        if (!condition) {
            std::cerr << "FAIL: " << message << '\n';
        }
        return condition;
    }
}

int main()
{
    using namespace effects_10_5::profile;

    const EffectFloat4 screenSize{
        2688.0F,
        1.0F / 2688.0F,
        2688.0F / 2880.0F,
        2880.0F / 2688.0F,
    };
    constexpr auto halfPhase = kEffects11TimerPhaseMilliseconds / 2ULL;
    const auto mapped = buildEffects11CommonFrame(
        screenSize,
        2688,
        2880,
        kEffects11TimerPhaseMilliseconds + halfPhase,
        11,
        9999,
        0.011,
        0.01F);

    bool passed = true;
    passed &= expect(mapped.accepted(), "valid frame inputs must map");
    passed &= expect(
        mapped.frame.sourceSize.x == screenSize.x &&
            mapped.frame.sourceSize.y == screenSize.y &&
            mapped.frame.sourceSize.z == screenSize.z &&
            mapped.frame.sourceSize.w == screenSize.w,
        "SourceSize must match ScreenSize exactly");
    passed &= expect(
        mapped.frame.dynamicScaling.x == 1.0F &&
            mapped.frame.dynamicScaling.y == 1.0F &&
            mapped.frame.dynamicScaling.z == 2688.0F &&
            mapped.frame.dynamicScaling.w == 2880.0F,
        "DynamicScaling must describe the unscaled per-eye target");
    passed &= expect(
        nearlyEqual(mapped.frame.timer.x, 0.5F) &&
            nearlyEqual(
                static_cast<float>(mapped.nextAverageFrameSeconds),
                0.01005F) &&
            nearlyEqual(
                mapped.frame.timer.y,
                1.0F /
                    static_cast<float>(mapped.nextAverageFrameSeconds)) &&
            mapped.frame.timer.z == 9999.0F &&
            nearlyEqual(mapped.frame.timer.w, 0.011F),
        "Timer must match the verified ENB field contract");
    passed &= expect(
        mapped.frame.adaptiveQuality == 0.0F,
        "the host without dynamic quality scaling must report full quality");

    const auto wrapped = buildEffects11CommonFrame(
        screenSize,
        2688,
        2880,
        kEffects11TimerPhaseMilliseconds * 2ULL,
        0,
        10000,
        0.0,
        0.0F);
    passed &= expect(
        wrapped.accepted() && wrapped.frame.timer.x == 0.0F &&
            wrapped.frame.timer.y == 10000.0F &&
            wrapped.frame.timer.z == 0.0F &&
            wrapped.nextAverageFrameSeconds == 0.0,
        "Timer phase and frame index must wrap at their ENB periods");

    auto invalidScreen = screenSize;
    invalidScreen.x = std::numeric_limits<float>::infinity();
    passed &= expect(
        !buildEffects11CommonFrame(
            screenSize, 0, 2880, 0, 0, 0, 0.011, 0.01F).accepted() &&
            !buildEffects11CommonFrame(
                screenSize,
                2688,
                0,
                0,
                0,
                0,
                0.011,
                0.01F).accepted(),
        "zero eye dimensions must fail closed");
    passed &= expect(
        !buildEffects11CommonFrame(
            invalidScreen,
            2688,
            2880,
            0,
            0,
            0,
            0.011,
            0.01F).accepted(),
        "non-finite ScreenSize must fail closed");
    passed &= expect(
        !buildEffects11CommonFrame(
            screenSize,
            2688,
            2880,
            0,
            0,
            0,
            0.011,
            std::numeric_limits<float>::quiet_NaN()).accepted(),
        "non-finite average frame time must fail closed");
    passed &= expect(
        !buildEffects11CommonFrame(
            screenSize,
            2688,
            2880,
            0,
            0,
            0,
            std::numeric_limits<double>::quiet_NaN(),
            0.01).accepted(),
        "non-finite current frame time must fail closed");

    if (!passed) {
        return 1;
    }
    std::cout << "Effects11 frame bridge tests passed\n";
    return 0;
}
