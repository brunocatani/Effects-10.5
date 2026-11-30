#include "profile/FalloutParameterBridge.h"

#include <cmath>
#include <iostream>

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
    using namespace effects_10_5;
    using Field = renderer::NativeHdrParameterField;

    renderer::NativeHdrParameterValues native{};
    const auto set = [&native](const Field field, const float value) {
        native.values[static_cast<std::size_t>(field)] = value;
    };
    set(Field::k04, 0.02F);
    set(Field::k10, 3.25F);
    set(Field::k14, 1.6F);
    set(Field::k20, 0.18F);
    set(Field::k24, 1.0F);
    set(Field::k28, 2.0F);
    set(Field::k2C, 3.0F);
    set(Field::k30, 4.0F);
    set(Field::k34, 5.0F);
    set(Field::k38, 6.0F);
    set(Field::k3C, 7.0F);
    set(Field::k58, 0.5F);
    set(Field::k5C, 0.6F);
    set(Field::k60, 0.7F);
    set(Field::k64, 0.8F);

    bool passed = true;
    const auto mapped = profile::buildFalloutEffectFrame(
        native,
        2688,
        2880);
    passed &= expect(mapped.accepted(), "valid eye dimensions must map");
    const auto& params = mapped.frame.params01;
    passed &= expect(
        params[1].x == 3.25F && params[1].y == 1.6F &&
            params[1].z == 0.18F && params[1].w == 0.02F,
        "native vector zero must map to Params01[1]");
    passed &= expect(
        params[2].x == 1.0F && params[2].y == 0.0F &&
            params[2].z == 3.0F && params[2].w == 2.0F,
        "native vector one must map to Params01[2]");
    passed &= expect(
        params[3].x == 5.0F && params[3].y == 6.0F &&
            params[3].z == 4.0F && params[3].w == 7.0F,
        "native vector two must map to Params01[3]");
    passed &= expect(
        params[4].x == 1.0F && params[4].y == 1.0F &&
            params[4].z == 1.0F && params[4].w == 1.0F,
        "immutable native scale vector must map to Params01[4]");
    passed &= expect(
        params[5].x == 0.6F && params[5].y == 0.7F &&
            params[5].z == 0.8F && params[5].w == 0.5F,
        "optional native vector must map to Params01[5]");
    passed &= expect(
        mapped.frame.screenSize.x == 2688.0F &&
            nearlyEqual(mapped.frame.screenSize.y, 1.0F / 2688.0F) &&
            nearlyEqual(mapped.frame.screenSize.z, 2688.0F / 2880.0F) &&
            nearlyEqual(mapped.frame.screenSize.w, 2880.0F / 2688.0F),
        "ScreenSize must use private per-eye dimensions");

    set(Field::k58, 0.0F);
    const auto optionalDisabled = profile::buildFalloutEffectFrame(
        native,
        2688,
        2880);
    passed &= expect(
        optionalDisabled.frame.params01[5].x == 0.0F &&
            optionalDisabled.frame.params01[5].y == 0.0F &&
            optionalDisabled.frame.params01[5].z == 0.0F &&
            optionalDisabled.frame.params01[5].w == 0.0F,
        "native optional vector must stay zero when +0x58 is disabled");

    set(Field::k04, 2.0F);
    const auto clamped = profile::buildFalloutEffectFrame(
        native,
        2688,
        2880);
    passed &= expect(
        clamped.frame.params01[1].w == 0.02F,
        "values above the native threshold must use Fallout's 0.02 clamp");
    passed &= expect(
        !profile::buildFalloutEffectFrame(native, 0, 2880).accepted() &&
            !profile::buildFalloutEffectFrame(native, 2688, 0).accepted(),
        "zero eye dimensions must fail closed");

    if (!passed) {
        return 1;
    }
    std::cout << "Fallout parameter bridge tests passed\n";
    return 0;
}
