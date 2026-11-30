#include "profile/Effects11Preset.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <cmath>

namespace effects_10_5::profile
{
    namespace
    {
        [[nodiscard]] std::string_view trim(std::string_view value) noexcept
        {
            while (!value.empty() &&
                   std::isspace(static_cast<unsigned char>(value.front()))) {
                value.remove_prefix(1);
            }
            while (!value.empty() &&
                   std::isspace(static_cast<unsigned char>(value.back()))) {
                value.remove_suffix(1);
            }
            return value;
        }

        [[nodiscard]] bool parseBoolean(
            const std::string_view value,
            const bool fallback) noexcept
        {
            const auto normalized = IniDocument::normalize(trim(value));
            if (normalized == "true" || normalized == "yes" ||
                normalized == "on" || normalized == "1") {
                return true;
            }
            if (normalized == "false" || normalized == "no" ||
                normalized == "off" || normalized == "0") {
                return false;
            }
            return fallback;
        }

        [[nodiscard]] const char* enableKey(const EffectSlot slot) noexcept
        {
            switch (slot) {
            case EffectSlot::kPrePass:
                return "EnablePrepass";
            case EffectSlot::kBloom:
                return "EnableBloom";
            case EffectSlot::kLens:
                return "EnableLens";
            case EffectSlot::kAdaptation:
                return "EnableAdaptation";
            case EffectSlot::kEffect:
                return nullptr;
            case EffectSlot::kPostPass:
                return "EnablePostPassShader";
            default:
                return nullptr;
            }
        }

        [[nodiscard]] bool parseWeatherIds(
            std::string_view text,
            std::vector<std::uint32_t>& ids) noexcept
        {
            ids.clear();
            while (!text.empty()) {
                const auto separator = text.find(',');
                auto token = trim(text.substr(0, separator));
                if (token.starts_with("0x") || token.starts_with("0X")) {
                    token.remove_prefix(2);
                }
                std::uint32_t id{};
                const auto result = std::from_chars(
                    token.data(),
                    token.data() + token.size(),
                    id,
                    16);
                if (token.empty() || result.ec != std::errc{} ||
                    result.ptr != token.data() + token.size() || id == 0) {
                    return false;
                }
                ids.push_back(id & 0x00FFFFFFU);
                if (separator == std::string_view::npos) {
                    break;
                }
                text.remove_prefix(separator + 1);
            }
            return !ids.empty();
        }

        [[nodiscard]] bool loadWeatherSettings(
            Effects11Preset& preset,
            std::string& diagnostic) noexcept
        {
            preset.multipleWeathers = preset.series.boolean(
                "WEATHER", "EnableMultipleWeathers", false);
            if (!preset.multipleWeathers) {
                return true;
            }

            IniDocument weatherList;
            const auto weatherListPath =
                preset.effectsRoot / "_weatherlist.ini";
            if (!weatherList.load(weatherListPath, diagnostic)) {
                diagnostic = "multiple weather support is enabled but " +
                    diagnostic;
                return false;
            }

            for (const auto& [sectionName, section] :
                 weatherList.sections()) {
                if (!sectionName.starts_with("weather")) {
                    continue;
                }
                const auto file = section.values.find("filename");
                const auto weatherIds = section.values.find("weatherids");
                if (file == section.values.end() ||
                    weatherIds == section.values.end() ||
                    trim(file->second).empty() ||
                    trim(weatherIds->second).empty()) {
                    continue;
                }
                std::vector<std::uint32_t> ids;
                if (!parseWeatherIds(weatherIds->second, ids)) {
                    diagnostic = "weather section '" + sectionName +
                        "' contains invalid WeatherIDs";
                    return false;
                }

                Effects11Preset::WeatherSettings settings;
                settings.path = preset.effectsRoot /
                    std::filesystem::path(file->second);
                if (!settings.document.load(settings.path, diagnostic)) {
                    diagnostic = "weather section '" + sectionName +
                        "' could not load: " + diagnostic;
                    return false;
                }
                const auto settingsIndex = preset.weatherSettings.size();
                preset.weatherSettings.push_back(std::move(settings));
                for (const auto id : ids) {
                    preset.weatherIndex[id] = settingsIndex;
                }
            }
            if (preset.weatherSettings.empty()) {
                diagnostic = "multiple weather support is enabled but "
                    "_weatherlist.ini contains no weather entries";
                return false;
            }
            return true;
        }
    }

    std::string IniDocument::normalize(const std::string_view text)
    {
        std::string result;
        result.reserve(text.size());
        for (const auto character : trim(text)) {
            result.push_back(static_cast<char>(std::tolower(
                static_cast<unsigned char>(character))));
        }
        return result;
    }

    bool IniDocument::load(
        const std::filesystem::path& path,
        std::string& diagnostic) noexcept
    {
        sections_.clear();
        try {
            std::ifstream stream(path, std::ios::binary);
            if (!stream.is_open()) {
                diagnostic = "could not open " + path.string();
                return false;
            }

            IniSection* current = nullptr;
            std::string line;
            std::size_t lineNumber{};
            while (std::getline(stream, line)) {
                ++lineNumber;
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                auto view = trim(line);
                if (view.empty() || view.front() == ';' ||
                    view.front() == '#') {
                    continue;
                }
                if (view.front() == '[' && view.back() == ']') {
                    view.remove_prefix(1);
                    view.remove_suffix(1);
                    const auto name = normalize(view);
                    if (name.empty()) {
                        diagnostic = "empty INI section at line " +
                            std::to_string(lineNumber) + " in " +
                            path.string();
                        return false;
                    }
                    current = &sections_[name];
                    continue;
                }
                if (!current) {
                    continue;
                }
                const auto separator = view.find('=');
                if (separator == std::string_view::npos) {
                    continue;
                }
                const auto key = normalize(view.substr(0, separator));
                if (key.empty()) {
                    continue;
                }
                current->values[key] =
                    std::string(trim(view.substr(separator + 1)));
            }
            return true;
        } catch (const std::exception& error) {
            diagnostic = error.what();
            return false;
        } catch (...) {
            diagnostic = "unknown INI read failure for " + path.string();
            return false;
        }
    }

    const IniSection* IniDocument::section(
        const std::string_view name) const noexcept
    {
        const auto iterator = sections_.find(normalize(name));
        return iterator == sections_.end() ? nullptr : &iterator->second;
    }

    std::optional<std::string_view> IniDocument::value(
        const std::string_view sectionName,
        const std::string_view key) const noexcept
    {
        const auto* foundSection = section(sectionName);
        if (!foundSection) {
            return std::nullopt;
        }
        const auto iterator = foundSection->values.find(normalize(key));
        if (iterator == foundSection->values.end()) {
            return std::nullopt;
        }
        return iterator->second;
    }

    bool IniDocument::boolean(
        const std::string_view sectionName,
        const std::string_view key,
        const bool fallback) const noexcept
    {
        const auto found = value(sectionName, key);
        return found ? parseBoolean(*found, fallback) : fallback;
    }

    std::uint32_t IniDocument::unsignedInteger(
        const std::string_view sectionName,
        const std::string_view key,
        const std::uint32_t fallback) const noexcept
    {
        const auto found = value(sectionName, key);
        if (!found) {
            return fallback;
        }
        std::uint32_t parsed{};
        const auto* begin = found->data();
        const auto* end = begin + found->size();
        const auto result = std::from_chars(begin, end, parsed);
        return result.ec == std::errc{} && result.ptr == end ?
            parsed : fallback;
    }

    float IniDocument::floating(
        const std::string_view sectionName,
        const std::string_view key,
        const float fallback) const noexcept
    {
        const auto found = value(sectionName, key);
        if (!found || found->empty()) {
            return fallback;
        }
        try {
            std::size_t consumed{};
            const auto parsed = std::stof(std::string(*found), &consumed);
            return consumed == found->size() && std::isfinite(parsed) ?
                parsed : fallback;
        } catch (...) {
            return fallback;
        }
    }

    std::size_t Effects11Preset::activeEffectCount() const noexcept
    {
        return static_cast<std::size_t>(std::ranges::count_if(
            effects,
            [](const EffectPreset& effect) {
                return effect.present && effect.enabled;
            }));
    }

    const IniDocument* Effects11Preset::weather(
        const std::uint32_t localWeatherId) const noexcept
    {
        if (!multipleWeathers || localWeatherId == 0) {
            return nullptr;
        }
        const auto iterator = weatherIndex.find(
            localWeatherId & 0x00FFFFFFU);
        return iterator != weatherIndex.end() &&
                iterator->second < weatherSettings.size() ?
            &weatherSettings[iterator->second].document : nullptr;
    }

    bool SsaoSsillPreset::activeFor(const bool interior) const noexcept
    {
        return enabled && (interior ? enableInterior : enableExterior);
    }

    std::uint32_t SsaoSsillPreset::sampleCount() const noexcept
    {
        switch (samplingQuality) {
        case -2:
            return 24;
        case -1:
            return 20;
        case 0:
            return 16;
        case 2:
            return 8;
        case 1:
        default:
            return 12;
        }
    }

    std::uint32_t SsaoSsillPreset::filterRadius() const noexcept
    {
        switch (filterBluriness) {
        case -2:
            return 2;
        case -1:
            return 3;
        case 0:
            return 4;
        case 1:
            return 5;
        case 2:
        default:
            return 6;
        }
    }

    float SsaoSsillPreset::selectedAoIntensity(
        const bool interior) const noexcept
    {
        return interior ? aoIntensityInterior : aoIntensity;
    }

    float SsaoSsillPreset::selectedAoAmount(
        const bool interior) const noexcept
    {
        return interior ? aoAmountInterior : aoAmount;
    }

    float SsaoSsillPreset::selectedIlAmount(
        const bool interior) const noexcept
    {
        return interior ? ilAmountInterior : ilAmount;
    }

    std::uint32_t SsaoSsillPreset::selectedMixingType(
        const bool interior) const noexcept
    {
        const auto selected = interior ?
            aoMixingTypeInterior : aoMixingType;
        return selected <= 7 ? selected : 0;
    }

    std::uint32_t DetailedShadowPreset::sampleCount() const noexcept
    {
        switch (quality) {
        case -2:
            return 32;
        case -1:
            return 24;
        case 0:
            return 16;
        case 2:
            return 8;
        case 1:
        default:
            return 12;
        }
    }

    float DetailedShadowPreset::resolutionScale() const noexcept
    {
        switch (quality) {
        case -2:
            return 1.0F;
        case -1:
            return 0.75F;
        case 2:
            return 0.375F;
        case 0:
        case 1:
        default:
            return 0.5F;
        }
    }

    std::uint32_t ReflectionPreset::sampleCount() const noexcept
    {
        constexpr std::array<std::uint32_t, 3> samples{ 12U, 20U, 28U };
        return samples[static_cast<std::size_t>(std::clamp(quality, 0, 2))];
    }

    std::uint32_t ReflectionPreset::refinementCount() const noexcept
    {
        constexpr std::array<std::uint32_t, 3> refinements{ 3U, 4U, 5U };
        return refinements[
            static_cast<std::size_t>(std::clamp(quality, 0, 2))];
    }

    bool loadEffects11Preset(
        const std::filesystem::path& root,
        Effects11Preset& preset,
        std::string& diagnostic) noexcept
    {
        preset = {};
        try {
            std::error_code error;
            const auto seriesPath = root / "enbseries.ini";
            const auto effectsRoot = root / "enbseries";
            if (!std::filesystem::is_regular_file(seriesPath, error) ||
                !std::filesystem::is_directory(effectsRoot, error)) {
                diagnostic = "preset root must contain enbseries.ini and "
                    "an enbseries directory: " + root.string();
                return false;
            }

            Effects11Preset loaded;
            loaded.root = std::filesystem::absolute(root);
            loaded.effectsRoot = std::filesystem::absolute(effectsRoot);
            if (!loaded.series.load(seriesPath, diagnostic)) {
                return false;
            }
            loaded.useEffect = loaded.series.boolean(
                "GLOBAL",
                "UseEffect",
                true);
            if (!loaded.useEffect) {
                diagnostic = "[GLOBAL] UseEffect is disabled";
                return false;
            }
            loaded.hostPolicy = {
                .useOriginalObjectsProcessing = loaded.series.boolean(
                    "EFFECT", "UseOriginalObjectsProcessing", false),
                .useOriginalPostProcessing = loaded.series.boolean(
                    "EFFECT", "UseOriginalPostProcessing", false),
                .useOriginalColorFilter = loaded.series.boolean(
                    "EFFECT", "UseOriginalColorFilter", true),
                .useOriginalBloom = loaded.series.boolean(
                    "EFFECT", "UseOriginalBloom", true),
                .useOriginalAdaptation = loaded.series.boolean(
                    "EFFECT", "UseOriginalAdaptation", true),
            };
            loaded.ssaoSsill = {
                .enabled = loaded.series.boolean(
                    "EFFECT", "EnableSSAO", false),
                .useSelfIntersecting = loaded.series.boolean(
                    "SSAO_SSIL", "UseSelfIntersecting", false),
                .useIndirectLighting = loaded.series.boolean(
                    "SSAO_SSIL", "UseIndirectLighting", false),
                .useComplexAmbientOcclusion = loaded.series.boolean(
                    "SSAO_SSIL", "UseComplexAmbientOcclusion", false),
                .enableComplexFilter = loaded.series.boolean(
                    "SSAO_SSIL", "EnableComplexFilter", false),
                .enableExterior = loaded.series.boolean(
                    "SSAO_SSIL", "EnableExterior", true),
                .enableInterior = loaded.series.boolean(
                    "SSAO_SSIL", "EnableInterior", true),
                .filterBluriness = static_cast<std::int32_t>(
                    loaded.series.floating(
                        "SSAO_SSIL", "FilterBluriness", 0.0F)),
                .resolutionScale = loaded.series.floating(
                    "SSAO_SSIL", "ResolutionScale", 0.5F),
                .sourceTexturesScale = loaded.series.floating(
                    "SSAO_SSIL", "SourceTexturesScale", 0.5F),
                .samplingQuality = static_cast<std::int32_t>(
                    loaded.series.floating(
                        "SSAO_SSIL", "SamplingQuality", 1.0F)),
                .samplingRange = loaded.series.floating(
                    "SSAO_SSIL", "SamplingRange", 1.0F),
                .aoIntensity = loaded.series.floating(
                    "SSAO_SSIL", "AOIntensity", 1.0F),
                .aoIntensityInterior = loaded.series.floating(
                    "SSAO_SSIL", "AOIntensityInterior", 1.0F),
                .aoAmount = loaded.series.floating(
                    "SSAO_SSIL", "AOAmount", 1.0F),
                .aoAmountInterior = loaded.series.floating(
                    "SSAO_SSIL", "AOAmountInterior", 1.0F),
                .ilAmount = loaded.series.floating(
                    "SSAO_SSIL", "ILAmount", 1.0F),
                .ilAmountInterior = loaded.series.floating(
                    "SSAO_SSIL", "ILAmountInterior", 1.0F),
                .aoMixingType = loaded.series.unsignedInteger(
                    "SSAO_SSIL", "AOMixingType", 0),
                .aoMixingTypeInterior = loaded.series.unsignedInteger(
                    "SSAO_SSIL", "AOMixingTypeInterior", 0),
            };
            if (loaded.ssaoSsill.enabled &&
                (!(loaded.ssaoSsill.resolutionScale > 0.0F) ||
                 loaded.ssaoSsill.resolutionScale > 1.0F ||
                 !(loaded.ssaoSsill.sourceTexturesScale > 0.0F) ||
                 loaded.ssaoSsill.sourceTexturesScale > 1.0F ||
                 !(loaded.ssaoSsill.samplingRange > 0.0F) ||
                 loaded.ssaoSsill.aoIntensity < 0.0F ||
                 loaded.ssaoSsill.aoIntensityInterior < 0.0F ||
                 loaded.ssaoSsill.aoAmount < 0.0F ||
                 loaded.ssaoSsill.aoAmountInterior < 0.0F ||
                 loaded.ssaoSsill.ilAmount < 0.0F ||
                 loaded.ssaoSsill.ilAmountInterior < 0.0F)) {
                diagnostic = "[SSAO_SSIL] contains an out-of-range value";
                return false;
            }
            loaded.ssaoSsill.sourceTexturesScale = std::min(
                loaded.ssaoSsill.sourceTexturesScale,
                loaded.ssaoSsill.resolutionScale);
            loaded.detailedShadow = {
                .enabled = loaded.series.boolean(
                    "EFFECT", "EnableDetailedShadow", false),
                .firstPersonModels = loaded.series.boolean(
                    "SHADOW", "DetailedShadowFirstPersonModels", true),
                .quality = static_cast<std::int32_t>(
                    loaded.series.floating(
                        "SHADOW", "DetailedShadowQuality", 1.0F)),
            };
            if (loaded.detailedShadow.enabled &&
                (loaded.detailedShadow.quality < -2 ||
                 loaded.detailedShadow.quality > 2)) {
                diagnostic =
                    "[SHADOW] DetailedShadowQuality must be between -2 and 2";
                return false;
            }
            loaded.skylighting = {
                .enabled = loaded.series.boolean(
                    "EFFECT", "EnableSkylighting", false),
                .skyAmbientCalculation = loaded.series.boolean(
                    "EFFECT", "EnableSkyAmbientCalculation", true),
            };
            loaded.complexParallax = {
                .enabled = loaded.series.boolean(
                    "EFFECT", "EnableComplexParallax", false),
                .quality = static_cast<std::int32_t>(
                    loaded.series.floating(
                        "COMPLEXPARALLAX", "Quality", 1.0F)),
            };
            if (loaded.complexParallax.enabled &&
                (loaded.complexParallax.quality < 0 ||
                 loaded.complexParallax.quality > 2)) {
                diagnostic =
                    "[COMPLEXPARALLAX] Quality must be between 0 and 2";
                return false;
            }
            loaded.reflections = {
                .enabled = loaded.series.boolean(
                    "EFFECT", "EnableReflections", false),
                .puddlesEnabled = loaded.series.boolean(
                    "EFFECT", "EnablePuddleReflections", false),
                .quality = static_cast<std::int32_t>(
                    loaded.series.floating("REFLECTIONS", "Quality", 1.0F)),
            };
            if (loaded.reflections.requested() &&
                (loaded.reflections.quality < 0 ||
                 loaded.reflections.quality > 2)) {
                diagnostic =
                    "[REFLECTIONS] Quality must be between 0 and 2";
                return false;
            }
            loaded.water = {
                .enabled = loaded.series.boolean(
                    "EFFECT", "EnableWater", false),
                .selfReflection = loaded.series.boolean(
                    "WATER", "EnableSelfReflection", false),
                .reflectionAmount = loaded.series.floating(
                    "WATER", "ReflectionAmount", 1.0F),
                .reflectionBlurring = loaded.series.floating(
                    "WATER", "ReflectionBlurring", 0.0F),
                .reflectionFlatness = loaded.series.floating(
                    "WATER", "ReflectionFlatness", 0.0F),
                .fresnelMultiplier = loaded.series.floating(
                    "WATER", "FresnelMultiplier", 1.0F),
            };
            if (loaded.water.enabled &&
                (!std::isfinite(loaded.water.reflectionAmount) ||
                 !std::isfinite(loaded.water.reflectionBlurring) ||
                 !std::isfinite(loaded.water.reflectionFlatness) ||
                 !std::isfinite(loaded.water.fresnelMultiplier) ||
                 loaded.water.reflectionAmount < 0.0F ||
                 loaded.water.reflectionBlurring < 0.0F ||
                 loaded.water.reflectionFlatness < 0.0F ||
                 loaded.water.fresnelMultiplier < 0.0F)) {
                diagnostic = "[WATER] contains an invalid reflection value";
                return false;
            }

            for (std::size_t index = 0;
                 index < loaded.effects.size();
                 ++index) {
                const auto slot = static_cast<EffectSlot>(index);
                auto& effect = loaded.effects[index];
                effect.path = loaded.effectsRoot /
                    kEffects11EffectFiles[index];
                effect.present = std::filesystem::is_regular_file(
                    effect.path,
                    error);
                effect.required = slot == EffectSlot::kEffect;
                const auto* key = enableKey(slot);
                effect.requestedEnabled = key ?
                    loaded.series.boolean("EFFECT", key, false) : true;
                effect.enabled = effect.requestedEnabled;
                if ((slot == EffectSlot::kBloom &&
                     loaded.hostPolicy.useOriginalBloom) ||
                    (slot == EffectSlot::kAdaptation &&
                     loaded.hostPolicy.useOriginalAdaptation)) {
                    effect.enabled = false;
                }

                IniDocument effectIni;
                const auto iniPath = std::filesystem::path(
                    effect.path.string() + ".ini");
                if (std::filesystem::is_regular_file(iniPath, error)) {
                    std::string iniDiagnostic;
                    if (!effectIni.load(iniPath, iniDiagnostic)) {
                        diagnostic = std::move(iniDiagnostic);
                        return false;
                    }
                    const auto sectionName =
                        IniDocument::normalize(kEffects11EffectFiles[index]);
                    if (const auto* section = effectIni.section(sectionName)) {
                        effect.settings = *section;
                    }
                    effect.technique = effectIni.unsignedInteger(
                        sectionName,
                        "TECHNIQUE",
                        1);
                }
            }

            const auto& main = loaded.effects[static_cast<std::size_t>(
                EffectSlot::kEffect)];
            if (!main.present) {
                diagnostic = "required enbeffect.fx is missing from " +
                    loaded.effectsRoot.string();
                return false;
            }
            if (!loadWeatherSettings(loaded, diagnostic)) {
                return false;
            }

            preset = std::move(loaded);
            diagnostic.clear();
            return true;
        } catch (const std::exception& error) {
            diagnostic = error.what();
            return false;
        } catch (...) {
            diagnostic = "unknown preset discovery failure";
            return false;
        }
    }

    std::filesystem::path discoverEffects11PresetRoot(
        const std::filesystem::path& gameDirectory,
        std::string& diagnostic) noexcept
    {
        diagnostic.clear();
        try {
            if (gameDirectory.empty()) {
                diagnostic = "the Fallout 4 VR game directory is empty";
                return {};
            }

            const auto presetDirectory = gameDirectory / "Data" / "F4SE" /
                "Plugins" / "effects_10.5" / "ENB";
            std::vector<std::filesystem::path> candidates;
            std::vector<std::wstring> candidateKeys;

            const auto normalize = [](
                                       const std::filesystem::path& path) {
                std::error_code error;
                auto normalized = std::filesystem::weakly_canonical(
                    path,
                    error);
                if (error) {
                    normalized = path.lexically_normal();
                }
                auto key = normalized.wstring();
                std::ranges::transform(
                    key,
                    key.begin(),
                    [](const wchar_t value) noexcept {
                        return static_cast<wchar_t>(std::towlower(value));
                    });
                return std::pair{ std::move(normalized), std::move(key) };
            };
            const auto consider = [
                                      &candidates,
                                      &candidateKeys,
                                      &normalize](
                                      const std::filesystem::path& root) {
                if (root.empty()) {
                    return;
                }
                std::error_code fileError;
                if (!std::filesystem::is_regular_file(
                        root / "enbseries.ini",
                        fileError) || fileError) {
                    return;
                }
                fileError.clear();
                if (!std::filesystem::is_directory(
                        root / "enbseries",
                        fileError) || fileError) {
                    return;
                }
                auto [normalized, key] = normalize(root);
                if (std::ranges::find(candidateKeys, key) !=
                    candidateKeys.end()) {
                    return;
                }
                candidateKeys.push_back(std::move(key));
                candidates.push_back(std::move(normalized));
            };

            std::error_code directoryError;
            if (!std::filesystem::is_directory(
                    presetDirectory,
                    directoryError) || directoryError) {
                diagnostic = "the Effects 10.5 ENB drop-in directory is unavailable: '" +
                    presetDirectory.string() + "'";
                return {};
            }

            // Accept either the preset contents directly in ENB or one named
            // preset directory below it. Enumeration occurs only at startup.
            consider(presetDirectory);
            std::error_code iteratorError;
            std::filesystem::recursive_directory_iterator iterator(
                presetDirectory,
                std::filesystem::directory_options::skip_permission_denied,
                iteratorError);
            const std::filesystem::recursive_directory_iterator end;
            while (!iteratorError && iterator != end) {
                std::error_code typeError;
                if (iterator->is_directory(typeError) && !typeError) {
                    consider(iterator->path());
                }
                iterator.increment(iteratorError);
            }
            if (iteratorError) {
                diagnostic = "could not enumerate the Effects 10.5 ENB drop-in directory '" +
                    presetDirectory.string() + "': " +
                    iteratorError.message();
                return {};
            }
            if (candidates.empty()) {
                diagnostic =
                    "no ENB preset was discovered; place one preset containing enbseries.ini and an enbseries directory inside Data\\F4SE\\Plugins\\effects_10.5\\ENB";
                return {};
            }
            if (candidates.size() != 1U) {
                diagnostic = "multiple ENB presets were discovered";
                for (const auto& candidate : candidates) {
                    diagnostic += " ['" + candidate.string() + "']";
                }
                diagnostic +=
                    "; leave exactly one preset inside Data\\F4SE\\Plugins\\effects_10.5\\ENB";
                return {};
            }
            return candidates.front();
        } catch (const std::exception& error) {
            diagnostic = std::string(
                "preset auto-discovery failed: ") + error.what();
        } catch (...) {
            diagnostic = "unknown preset auto-discovery failure";
        }
        return {};
    }
}
