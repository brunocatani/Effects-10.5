#pragma once

#include <cctype>
#include <string_view>

namespace effects_10_5::control
{
    [[nodiscard]] inline std::string_view trimRuntimeControlValue(
        std::string_view value) noexcept
    {
        while (!value.empty() && std::isspace(
                   static_cast<unsigned char>(value.front()))) {
            value.remove_prefix(1);
        }
        while (!value.empty() && std::isspace(
                   static_cast<unsigned char>(value.back()))) {
            value.remove_suffix(1);
        }
        return value;
    }

    enum class EffectsSwitchValue : unsigned char
    {
        kInvalid,
        kEnabled,
        kDisabled
    };

    [[nodiscard]] inline EffectsSwitchValue parseEffectsSwitch(
        std::string_view value) noexcept
    {
        value = trimRuntimeControlValue(value);

        const auto equalsInsensitive = [value](
                                           const std::string_view expected) {
            if (value.size() != expected.size()) {
                return false;
            }
            for (std::size_t index = 0; index < value.size(); ++index) {
                if (std::tolower(static_cast<unsigned char>(value[index])) !=
                    std::tolower(
                        static_cast<unsigned char>(expected[index]))) {
                    return false;
                }
            }
            return true;
        };

        if (equalsInsensitive("true") || equalsInsensitive("yes") ||
            equalsInsensitive("on") || value == "1") {
            return EffectsSwitchValue::kEnabled;
        }
        if (equalsInsensitive("false") || equalsInsensitive("no") ||
            equalsInsensitive("off") || value == "0") {
            return EffectsSwitchValue::kDisabled;
        }
        return EffectsSwitchValue::kInvalid;
    }

}
