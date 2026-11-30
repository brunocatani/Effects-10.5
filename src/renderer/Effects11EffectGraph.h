#pragma once

#include "profile/Effects11Preset.h"

#include <d3dx11effect.h>

#include <cstdint>
#include <array>
#include <string>
#include <unordered_map>
#include <vector>

namespace effects_10_5::renderer
{
    struct TechniqueCondition final
    {
        ID3DX11EffectScalarVariable* variable{};
        bool inverse{};
    };

    struct TechniqueStep final
    {
        ID3DX11EffectTechnique* technique{};
        std::vector<ID3DX11EffectPass*> passes;
        std::string name;
        std::string renderTarget;
        std::vector<TechniqueCondition> conditions;
        std::uint32_t passCount{};

        [[nodiscard]] bool enabled() const noexcept;
    };

    struct TechniqueSequence final
    {
        std::string name;
        std::string displayName;
        std::vector<TechniqueStep> steps;
        bool uiSelectable{};
    };

    struct CustomTextureBinding final
    {
        ID3DX11EffectShaderResourceVariable* variable{};
        std::string variableName;
        std::string resourceName;
    };

    struct WeatherVariableBinding final
    {
        ID3DX11EffectVariable* variable{};
        std::string separation;
        std::array<float, 4> baseValue{};
        std::unordered_map<std::uint32_t, std::array<float, 4>> values;
        std::uint8_t components{};
        bool scalar{};
    };

    enum class Effects11TimePeriod : std::uint8_t
    {
        kDawn,
        kSunrise,
        kDay,
        kSunset,
        kDusk,
        kNight,
        kInterior,
    };

    struct TimePeriodVariable final
    {
        ID3DX11EffectVariable* variable{};
        Effects11TimePeriod period{ Effects11TimePeriod::kDawn };
    };

    struct TimeVariableBinding final
    {
        ID3DX11EffectVariable* target{};
        std::string separation;
        std::vector<TimePeriodVariable> sources;
        std::uint8_t components{};
        bool scalar{};
    };

    struct Effects11EffectBinding final
    {
        profile::EffectSlot slot{ profile::EffectSlot::kEffect };
        ID3DX11Effect* effect{};
        std::vector<TechniqueSequence> sequences;
        std::vector<CustomTextureBinding> customTextures;
        std::vector<WeatherVariableBinding> weatherVariables;
        std::vector<TimeVariableBinding> timeVariables;
        std::size_t selectedSequence{};
        std::uint32_t reflectedVariables{};
        std::uint32_t appliedSettings{};

        [[nodiscard]] const TechniqueSequence* selected() const noexcept;
        [[nodiscard]] const TechniqueSequence* find(
            const char* name) const noexcept;
    };

    [[nodiscard]] std::string readEffects11Annotation(
        ID3DX11EffectVariable* annotationOwner,
        const char* name) noexcept;

    [[nodiscard]] bool buildEffects11EffectBinding(
        ID3DX11Effect* effect,
        profile::EffectSlot slot,
        const profile::EffectPreset& preset,
        Effects11EffectBinding& binding,
        std::string& diagnostic,
        const profile::Effects11Preset* fullPreset = nullptr) noexcept;
}
