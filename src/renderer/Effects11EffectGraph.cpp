#include "renderer/Effects11EffectGraph.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cmath>
#include <exception>
#include <iterator>
#include <optional>
#include <sstream>

namespace effects_10_5::renderer
{
    namespace
    {
        [[nodiscard]] std::string readAnnotation(
            ID3DX11EffectVariable* annotation) noexcept
        {
            if (!annotation || !annotation->IsValid()) {
                return {};
            }
            if (auto* value = annotation->AsString();
                value && value->IsValid()) {
                LPCSTR text = nullptr;
                if (SUCCEEDED(value->GetString(&text)) && text) {
                    return text;
                }
            }
            if (auto* scalar = annotation->AsScalar();
                scalar && scalar->IsValid()) {
                D3DX11_EFFECT_TYPE_DESC type{};
                if (auto* effectType = annotation->GetType();
                    effectType && SUCCEEDED(effectType->GetDesc(&type))) {
                    if (type.Type == D3D_SVT_BOOL) {
                        bool value{};
                        if (SUCCEEDED(scalar->GetBool(&value))) {
                            return value ? "1" : "0";
                        }
                    }
                    if (type.Type == D3D_SVT_INT ||
                        type.Type == D3D_SVT_UINT) {
                        int value{};
                        if (SUCCEEDED(scalar->GetInt(&value))) {
                            return std::to_string(value);
                        }
                    }
                    if (type.Type == D3D_SVT_FLOAT) {
                        float value{};
                        if (SUCCEEDED(scalar->GetFloat(&value))) {
                            return std::to_string(value);
                        }
                    }
                }
            }
            return {};
        }

        [[nodiscard]] std::string annotation(
            ID3DX11EffectVariable* owner,
            const char* name) noexcept
        {
            if (!owner || !owner->IsValid() || !name) {
                return {};
            }
            if (auto* direct = owner->GetAnnotationByName(name);
                direct && direct->IsValid()) {
                if (auto value = readAnnotation(direct); !value.empty()) {
                    return value;
                }
            }
            D3DX11_EFFECT_VARIABLE_DESC ownerDescription{};
            if (FAILED(owner->GetDesc(&ownerDescription))) {
                return {};
            }
            for (UINT index = 0;
                 index < ownerDescription.Annotations;
                 ++index) {
                auto* candidate = owner->GetAnnotationByIndex(index);
                D3DX11_EFFECT_VARIABLE_DESC description{};
                if (!candidate || !candidate->IsValid() ||
                    FAILED(candidate->GetDesc(&description)) ||
                    !description.Name ||
                    _stricmp(description.Name, name) != 0) {
                    continue;
                }
                return readAnnotation(candidate);
            }
            return {};
        }

        [[nodiscard]] std::string techniqueAnnotation(
            ID3DX11EffectTechnique* technique,
            const char* name) noexcept
        {
            return technique && technique->IsValid() ?
                readAnnotation(technique->GetAnnotationByName(name)) :
                std::string{};
        }

        [[nodiscard]] std::string groupAnnotation(
            ID3DX11EffectGroup* group,
            const char* name) noexcept
        {
            return group && group->IsValid() ?
                readAnnotation(group->GetAnnotationByName(name)) :
                std::string{};
        }

        [[nodiscard]] std::string baseTechniqueName(
            const std::string& name)
        {
            auto base = name;
            while (!base.empty() && std::isdigit(
                       static_cast<unsigned char>(base.back()))) {
                base.pop_back();
            }
            return base;
        }

        [[nodiscard]] TechniqueSequence* findSequence(
            std::vector<TechniqueSequence>& sequences,
            const std::string& name) noexcept
        {
            const auto iterator = std::ranges::find_if(
                sequences,
                [&](const TechniqueSequence& sequence) {
                    return sequence.name == name;
                });
            return iterator == sequences.end() ? nullptr : &*iterator;
        }

        [[nodiscard]] std::vector<float> parseComponents(
            const std::string_view text)
        {
            std::vector<float> values;
            std::istringstream stream{ std::string(text) };
            while (stream) {
                float value{};
                stream >> value;
                if (!stream) {
                    break;
                }
                values.push_back(value);
                while (stream.peek() != std::char_traits<char>::eof() &&
                       (stream.peek() == ',' ||
                        std::isspace(static_cast<unsigned char>(
                            stream.peek())) != 0)) {
                    stream.get();
                }
            }
            return values;
        }

        [[nodiscard]] bool parseBool(
            const std::string_view text,
            bool& value) noexcept
        {
            const auto normalized = profile::IniDocument::normalize(text);
            if (normalized == "true" || normalized == "yes" ||
                normalized == "on" || normalized == "1") {
                value = true;
                return true;
            }
            if (normalized == "false" || normalized == "no" ||
                normalized == "off" || normalized == "0") {
                value = false;
                return true;
            }
            return false;
        }

        [[nodiscard]] const std::string* findSetting(
            const profile::IniSection& settings,
            const std::string& displayName,
            const std::string& variableName) noexcept
        {
            const std::array candidates{
                profile::IniDocument::normalize(displayName),
                profile::IniDocument::normalize(variableName),
            };
            for (const auto& candidate : candidates) {
                if (candidate.empty()) {
                    continue;
                }
                const auto iterator = settings.values.find(candidate);
                if (iterator != settings.values.end()) {
                    return &iterator->second;
                }
            }
            return nullptr;
        }

        [[nodiscard]] bool applySetting(
            ID3DX11EffectVariable* variable,
            const D3DX11_EFFECT_TYPE_DESC& type,
            const std::string& value) noexcept
        {
            try {
                if (type.Class == D3D_SVC_SCALAR) {
                    auto* scalar = variable->AsScalar();
                    if (!scalar || !scalar->IsValid()) {
                        return false;
                    }
                    if (type.Type == D3D_SVT_BOOL) {
                        bool parsed{};
                        return parseBool(value, parsed) &&
                            SUCCEEDED(scalar->SetBool(parsed));
                    }
                    if (type.Type == D3D_SVT_INT ||
                        type.Type == D3D_SVT_UINT) {
                        return SUCCEEDED(scalar->SetInt(std::stoi(value)));
                    }
                    if (type.Type == D3D_SVT_FLOAT) {
                        return SUCCEEDED(scalar->SetFloat(
                            std::stof(value)));
                    }
                    return false;
                }
                if (type.Class == D3D_SVC_VECTOR &&
                    type.Type == D3D_SVT_FLOAT) {
                    auto values = parseComponents(value);
                    if (values.empty() || values.size() > 4) {
                        return false;
                    }
                    std::array<float, 4> vector{};
                    std::ranges::copy(values, vector.begin());
                    auto* effectVector = variable->AsVector();
                    return effectVector && effectVector->IsValid() &&
                        SUCCEEDED(effectVector->SetFloatVector(
                            vector.data()));
                }
            } catch (...) {
            }
            return false;
        }

        void applySettings(
            ID3DX11Effect* effect,
            const profile::EffectPreset& preset,
            Effects11EffectBinding& binding) noexcept
        {
            D3DX11_EFFECT_DESC description{};
            if (FAILED(effect->GetDesc(&description))) {
                return;
            }
            binding.reflectedVariables = description.GlobalVariables;
            for (UINT index = 0;
                 index < description.GlobalVariables;
                 ++index) {
                auto* variable = effect->GetVariableByIndex(index);
                D3DX11_EFFECT_VARIABLE_DESC variableDescription{};
                D3DX11_EFFECT_TYPE_DESC typeDescription{};
                if (!variable || !variable->IsValid() ||
                    FAILED(variable->GetDesc(&variableDescription)) ||
                    !variableDescription.Name ||
                    !variable->GetType() ||
                    FAILED(variable->GetType()->GetDesc(&typeDescription))) {
                    continue;
                }
                const auto uiName = annotation(variable, "UIName");
                const auto* setting = findSetting(
                    preset.settings,
                    uiName,
                    variableDescription.Name);
                if (setting && applySetting(
                                   variable,
                                   typeDescription,
                                   *setting)) {
                    ++binding.appliedSettings;
                }
            }
        }

        void collectCustomTextures(
            ID3DX11Effect* effect,
            Effects11EffectBinding& binding) noexcept
        {
            D3DX11_EFFECT_DESC description{};
            if (FAILED(effect->GetDesc(&description))) {
                return;
            }
            for (UINT index = 0;
                 index < description.GlobalVariables;
                 ++index) {
                auto* variable = effect->GetVariableByIndex(index);
                D3DX11_EFFECT_VARIABLE_DESC variableDescription{};
                if (!variable || !variable->IsValid() ||
                    FAILED(variable->GetDesc(&variableDescription)) ||
                    !variableDescription.Name) {
                    continue;
                }
                auto resourceName = annotation(variable, "ResourceName");
                if (resourceName.empty()) {
                    continue;
                }
                auto* shaderResource = variable->AsShaderResource();
                if (!shaderResource || !shaderResource->IsValid()) {
                    continue;
                }
                binding.customTextures.push_back({
                    .variable = shaderResource,
                    .variableName = variableDescription.Name,
                    .resourceName = std::move(resourceName),
                });
            }
        }

        [[nodiscard]] bool readWeatherValue(
            const profile::IniDocument& document,
            const std::string& section,
            const std::string& key,
            const bool perComponent,
            const std::uint8_t components,
            const std::array<float, 4>& fallback,
            std::array<float, 4>& output) noexcept
        {
            output = fallback;
            try {
                if (components == 1) {
                    const auto value = document.value(section, key);
                    if (!value) {
                        return false;
                    }
                    output[0] = std::stof(std::string(*value));
                    return std::isfinite(output[0]);
                }
                if (perComponent) {
                    constexpr std::array suffixes{ "X", "Y", "Z", "W" };
                    bool found{};
                    for (std::uint8_t index = 0;
                         index < components;
                         ++index) {
                        const auto value = document.value(
                            section,
                            key + suffixes[index]);
                        if (!value) {
                            continue;
                        }
                        output[index] = std::stof(std::string(*value));
                        if (!std::isfinite(output[index])) {
                            return false;
                        }
                        found = true;
                    }
                    return found;
                }
                const auto value = document.value(section, key);
                if (!value) {
                    return false;
                }
                const auto parsed = parseComponents(*value);
                if (parsed.size() < components) {
                    return false;
                }
                for (std::uint8_t index = 0;
                     index < components;
                     ++index) {
                    if (!std::isfinite(parsed[index])) {
                        return false;
                    }
                    output[index] = parsed[index];
                }
                return true;
            } catch (...) {
                return false;
            }
        }

        void collectWeatherVariables(
            ID3DX11Effect* effect,
            const profile::EffectPreset& effectPreset,
            const profile::Effects11Preset& preset,
            Effects11EffectBinding& binding) noexcept
        {
            if (!preset.multipleWeathers || preset.weatherSettings.empty()) {
                return;
            }
            D3DX11_EFFECT_DESC description{};
            if (FAILED(effect->GetDesc(&description))) {
                return;
            }
            const auto section = effectPreset.path.filename().string();
            for (UINT index = 0;
                 index < description.GlobalVariables;
                 ++index) {
                auto* variable = effect->GetVariableByIndex(index);
                D3DX11_EFFECT_VARIABLE_DESC variableDescription{};
                D3DX11_EFFECT_TYPE_DESC typeDescription{};
                if (!variable || !variable->IsValid() ||
                    FAILED(variable->GetDesc(&variableDescription)) ||
                    !variableDescription.Name || !variable->GetType() ||
                    FAILED(variable->GetType()->GetDesc(&typeDescription)) ||
                    typeDescription.Type != D3D_SVT_FLOAT) {
                    continue;
                }
                const auto separation = annotation(variable, "Separation");
                if (separation.empty() ||
                    _stricmp(separation.c_str(), "None") == 0) {
                    continue;
                }

                WeatherVariableBinding weather;
                weather.variable = variable;
                weather.separation = separation;
                if (typeDescription.Class == D3D_SVC_SCALAR) {
                    auto* scalar = variable->AsScalar();
                    if (!scalar || !scalar->IsValid() ||
                        FAILED(scalar->GetFloat(&weather.baseValue[0]))) {
                        continue;
                    }
                    weather.components = 1;
                    weather.scalar = true;
                } else if (typeDescription.Class == D3D_SVC_VECTOR &&
                    typeDescription.Columns >= 2 &&
                    typeDescription.Columns <= 4) {
                    auto* vector = variable->AsVector();
                    if (!vector || !vector->IsValid() ||
                        FAILED(vector->GetFloatVector(
                            weather.baseValue.data()))) {
                        continue;
                    }
                    weather.components = static_cast<std::uint8_t>(
                        typeDescription.Columns);
                } else {
                    continue;
                }

                auto key = annotation(variable, "UniqueName");
                if (key.empty()) {
                    const auto group = annotation(variable, "UIGroup");
                    const auto displayName = annotation(variable, "UIName");
                    if (displayName.empty()) {
                        continue;
                    }
                    key = group.empty() ? displayName :
                        group + "." + displayName;
                }
                const auto widget = annotation(variable, "UIWidget");
                const auto perComponent = !weather.scalar &&
                    _stricmp(widget.c_str(), "Color") != 0;
                for (const auto& [weatherId, settingsIndex] :
                     preset.weatherIndex) {
                    if (settingsIndex >= preset.weatherSettings.size()) {
                        continue;
                    }
                    std::array<float, 4> value{};
                    if (readWeatherValue(
                            preset.weatherSettings[settingsIndex].document,
                            section,
                            key,
                            perComponent,
                            weather.components,
                            weather.baseValue,
                            value)) {
                        weather.values.emplace(weatherId, value);
                    }
                }
                if (!weather.values.empty()) {
                    binding.weatherVariables.push_back(std::move(weather));
                }
            }
        }

        void collectTimeVariables(
            ID3DX11Effect* effect,
            Effects11EffectBinding& binding) noexcept
        {
            D3DX11_EFFECT_DESC description{};
            if (FAILED(effect->GetDesc(&description))) {
                return;
            }
            constexpr std::array periods{
                std::pair{ "Dawn", Effects11TimePeriod::kDawn },
                std::pair{ "Sunrise", Effects11TimePeriod::kSunrise },
                std::pair{ "Day", Effects11TimePeriod::kDay },
                std::pair{ "Sunset", Effects11TimePeriod::kSunset },
                std::pair{ "Dusk", Effects11TimePeriod::kDusk },
                std::pair{ "Night", Effects11TimePeriod::kNight },
                std::pair{ "Interior", Effects11TimePeriod::kInterior },
            };
            for (UINT index = 0;
                 index < description.GlobalVariables;
                 ++index) {
                auto* variable = effect->GetVariableByIndex(index);
                D3DX11_EFFECT_VARIABLE_DESC variableDescription{};
                D3DX11_EFFECT_TYPE_DESC typeDescription{};
                if (!variable || !variable->IsValid() ||
                    FAILED(variable->GetDesc(&variableDescription)) ||
                    !variableDescription.Name || !variable->GetType() ||
                    FAILED(variable->GetType()->GetDesc(&typeDescription)) ||
                    typeDescription.Type != D3D_SVT_FLOAT) {
                    continue;
                }
                const auto separation = annotation(variable, "Separation");
                if (separation.empty() ||
                    _stricmp(separation.c_str(), "None") == 0) {
                    continue;
                }
                auto displayName = annotation(variable, "UIName");
                if (displayName.starts_with("|- ")) {
                    displayName.erase(0, 3);
                }

                std::optional<Effects11TimePeriod> period;
                std::string periodName;
                for (const auto& [name, value] : periods) {
                    const auto prefix = std::string(name) + " - ";
                    if (displayName.starts_with(prefix)) {
                        period = value;
                        periodName = name;
                        break;
                    }
                }
                const std::string variableName = variableDescription.Name;
                if (!period || variableName.size() <= periodName.size() ||
                    !variableName.ends_with(periodName)) {
                    continue;
                }
                const auto baseName = variableName.substr(
                    0, variableName.size() - periodName.size());
                auto* target = effect->GetVariableByName(baseName.c_str());
                D3DX11_EFFECT_TYPE_DESC targetType{};
                if (!target || !target->IsValid() || !target->GetType() ||
                    FAILED(target->GetType()->GetDesc(&targetType)) ||
                    targetType.Type != D3D_SVT_FLOAT ||
                    targetType.Class != typeDescription.Class ||
                    targetType.Columns != typeDescription.Columns) {
                    continue;
                }

                std::uint8_t components{};
                bool scalar{};
                if (typeDescription.Class == D3D_SVC_SCALAR) {
                    components = 1;
                    scalar = true;
                } else if (typeDescription.Class == D3D_SVC_VECTOR &&
                    typeDescription.Columns >= 2 &&
                    typeDescription.Columns <= 4) {
                    components = static_cast<std::uint8_t>(
                        typeDescription.Columns);
                } else {
                    continue;
                }

                auto found = std::ranges::find_if(
                    binding.timeVariables,
                    [target](const TimeVariableBinding& candidate) {
                        return candidate.target == target;
                    });
                if (found == binding.timeVariables.end()) {
                    binding.timeVariables.push_back({
                        .target = target,
                        .separation = separation,
                        .components = components,
                        .scalar = scalar,
                    });
                    found = std::prev(binding.timeVariables.end());
                }
                found->sources.push_back({
                    .variable = variable,
                    .period = *period,
                });
            }
        }

        [[nodiscard]] bool collectTechniques(
            ID3DX11Effect* effect,
            Effects11EffectBinding& binding,
            std::string& diagnostic)
        {
            D3DX11_EFFECT_DESC effectDescription{};
            if (FAILED(effect->GetDesc(&effectDescription))) {
                diagnostic = "could not reflect effect description";
                return false;
            }

            for (UINT groupIndex = 0;
                 groupIndex < effectDescription.Groups;
                 ++groupIndex) {
                auto* group = effect->GetGroupByIndex(groupIndex);
                D3DX11_GROUP_DESC groupDescription{};
                if (!group || !group->IsValid() ||
                    FAILED(group->GetDesc(&groupDescription))) {
                    continue;
                }
                const bool named = groupDescription.Name &&
                    groupDescription.Name[0] != '\0';
                TechniqueSequence* namedSequence = nullptr;
                if (named) {
                    binding.sequences.push_back({
                        .name = groupDescription.Name,
                        .displayName = groupAnnotation(group, "UIName"),
                    });
                    namedSequence = &binding.sequences.back();
                    namedSequence->uiSelectable =
                        !namedSequence->displayName.empty();
                }

                for (UINT techniqueIndex = 0;
                     techniqueIndex < groupDescription.Techniques;
                     ++techniqueIndex) {
                    auto* technique = group->GetTechniqueByIndex(
                        techniqueIndex);
                    D3DX11_TECHNIQUE_DESC techniqueDescription{};
                    if (!technique || !technique->IsValid() ||
                        FAILED(technique->GetDesc(
                            &techniqueDescription)) ||
                        !techniqueDescription.Name) {
                        continue;
                    }

                    TechniqueSequence* sequence = namedSequence;
                    const std::string techniqueName =
                        techniqueDescription.Name;
                    if (!sequence) {
                        const auto base = baseTechniqueName(techniqueName);
                        sequence = base != techniqueName ?
                            findSequence(binding.sequences, base) : nullptr;
                        if (!sequence) {
                            binding.sequences.push_back({
                                .name = techniqueName,
                                .displayName = techniqueAnnotation(
                                    technique,
                                    "UIName"),
                            });
                            sequence = &binding.sequences.back();
                            sequence->uiSelectable =
                                !sequence->displayName.empty();
                        }
                    }

                    TechniqueStep step{
                        .technique = technique,
                        .name = techniqueName,
                        .renderTarget = techniqueAnnotation(
                            technique,
                            "RenderTarget"),
                        .passCount = techniqueDescription.Passes,
                    };
                    step.passes.reserve(techniqueDescription.Passes);
                    for (UINT passIndex = 0;
                         passIndex < techniqueDescription.Passes;
                         ++passIndex) {
                        auto* pass = technique->GetPassByIndex(passIndex);
                        if (!pass || !pass->IsValid()) {
                            diagnostic = "technique '" + techniqueName +
                                "' exposes an invalid pass";
                            return false;
                        }
                        step.passes.push_back(pass);
                    }
                    for (std::uint32_t bindingIndex = 0;
                         bindingIndex < 16;
                         ++bindingIndex) {
                        const auto suffix = std::to_string(bindingIndex);
                        for (const auto inverse : { false, true }) {
                            const auto name = std::string(
                                inverse ? "UIInvBinding" : "UIBinding") +
                                suffix;
                            const auto variableName = techniqueAnnotation(
                                technique,
                                name.c_str());
                            if (variableName.empty()) {
                                continue;
                            }
                            auto* variable = effect->GetVariableByName(
                                variableName.c_str());
                            auto* scalar = variable && variable->IsValid() ?
                                variable->AsScalar() : nullptr;
                            if (scalar && scalar->IsValid()) {
                                step.conditions.push_back({
                                    .variable = scalar,
                                    .inverse = inverse,
                                });
                            }
                        }
                    }
                    sequence->steps.push_back(std::move(step));
                }
            }

            std::erase_if(
                binding.sequences,
                [](const TechniqueSequence& sequence) {
                    return sequence.steps.empty();
                });
            if (binding.sequences.empty()) {
                diagnostic = "effect exposes no executable techniques";
                return false;
            }
            return true;
        }
    }

    bool TechniqueStep::enabled() const noexcept
    {
        for (const auto& condition : conditions) {
            if (!condition.variable || !condition.variable->IsValid()) {
                return false;
            }
            bool value{};
            if (FAILED(condition.variable->GetBool(&value))) {
                return false;
            }
            if (condition.inverse ? value : !value) {
                return false;
            }
        }
        return true;
    }

    const TechniqueSequence* Effects11EffectBinding::selected() const noexcept
    {
        return selectedSequence < sequences.size() ?
            &sequences[selectedSequence] : nullptr;
    }

    const TechniqueSequence* Effects11EffectBinding::find(
        const char* name) const noexcept
    {
        if (!name) {
            return nullptr;
        }
        const auto iterator = std::ranges::find_if(
            sequences,
            [name](const TechniqueSequence& sequence) {
                return _stricmp(sequence.name.c_str(), name) == 0;
            });
        return iterator == sequences.end() ? nullptr : &*iterator;
    }

    std::string readEffects11Annotation(
        ID3DX11EffectVariable* annotationOwner,
        const char* name) noexcept
    {
        return annotation(annotationOwner, name);
    }

    bool buildEffects11EffectBinding(
        ID3DX11Effect* effect,
        const profile::EffectSlot slot,
        const profile::EffectPreset& preset,
        Effects11EffectBinding& binding,
        std::string& diagnostic,
        const profile::Effects11Preset* fullPreset) noexcept
    {
        binding = {};
        binding.slot = slot;
        binding.effect = effect;
        if (!effect) {
            diagnostic = "effect is null";
            return false;
        }
        try {
            applySettings(effect, preset, binding);
            collectCustomTextures(effect, binding);
            collectTimeVariables(effect, binding);
            if (fullPreset) {
                collectWeatherVariables(
                    effect,
                    preset,
                    *fullPreset,
                    binding);
            }
            if (!collectTechniques(effect, binding, diagnostic)) {
                return false;
            }

            std::vector<std::size_t> selectable;
            for (std::size_t index = 0;
                 index < binding.sequences.size();
                 ++index) {
                if (binding.sequences[index].uiSelectable) {
                    selectable.push_back(index);
                }
            }
            if (selectable.empty()) {
                binding.selectedSequence = 0;
            } else {
                const auto oneBased = preset.technique > 0 ?
                    preset.technique - 1 : 0;
                binding.selectedSequence = selectable[
                    std::min<std::size_t>(
                        oneBased,
                        selectable.size() - 1)];
            }
            diagnostic.clear();
            return true;
        } catch (const std::exception& error) {
            diagnostic = error.what();
            return false;
        } catch (...) {
            diagnostic = "unknown FX11 reflection failure";
            return false;
        }
    }
}
