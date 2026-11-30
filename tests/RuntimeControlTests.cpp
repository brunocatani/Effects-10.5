#include "control/RuntimeControlModel.h"
#include "renderer/RuntimeActivity.h"

#include <cstdlib>
#include <iostream>

namespace
{
    void require(const bool condition, const char* message)
    {
        if (!condition) {
            std::cerr << message << '\n';
            std::exit(EXIT_FAILURE);
        }
    }
}

int main()
{
    using effects_10_5::control::EffectsSwitchValue;
    using effects_10_5::control::parseEffectsSwitch;
    using effects_10_5::renderer::kRuntimeActivityAll;
    using effects_10_5::renderer::kRuntimeActivityComplexParallax;
    using effects_10_5::renderer::kRuntimeActivityDFLight;
    using effects_10_5::renderer::kRuntimeActivityEffects;
    using effects_10_5::renderer::makeRuntimeActivityMask;

    for (const auto value : { "true", "TRUE", " yes ", "on", "1" }) {
        require(
            parseEffectsSwitch(value) == EffectsSwitchValue::kEnabled,
            "Enabled runtime-control spelling was rejected.");
    }
    for (const auto value : { "false", "FALSE", " no ", "off", "0" }) {
        require(
            parseEffectsSwitch(value) == EffectsSwitchValue::kDisabled,
            "Disabled runtime-control spelling was rejected.");
    }
    for (const auto value : { "", "enabled", "2", "false;true" }) {
        require(
            parseEffectsSwitch(value) == EffectsSwitchValue::kInvalid,
            "Invalid runtime-control spelling was accepted.");
    }

    require(
        makeRuntimeActivityMask(false, true, true, true, true) == 0,
        "The master switch did not make every render provider dormant.");
    require(
        makeRuntimeActivityMask(true, false, false, false, false) ==
            kRuntimeActivityEffects,
        "Base Effects11 work was not isolated from optional providers.");
    require(
        makeRuntimeActivityMask(true, true, false, false, false) ==
            (kRuntimeActivityEffects | kRuntimeActivityDFLight),
        "Skylighting did not request DFLight capture.");
    require(
        makeRuntimeActivityMask(true, false, false, true, false) ==
            (kRuntimeActivityEffects | kRuntimeActivityDFLight),
        "Puddle reflections did not request DFLight capture.");
    require(
        makeRuntimeActivityMask(true, false, false, false, true) ==
            (kRuntimeActivityEffects |
                kRuntimeActivityComplexParallax),
        "Complex parallax did not request its draw interception.");
    require(
        makeRuntimeActivityMask(true, true, true, true, true) ==
            kRuntimeActivityAll,
        "The complete runtime activity mask lost a provider.");
    return EXIT_SUCCESS;
}
