#include "profile/Effects11Preset.h"

#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include <process.h>

namespace
{
    void require(const bool condition, const char* message)
    {
        if (!condition) {
            throw std::runtime_error(message);
        }
    }

    effects_10_5::profile::Effects11Preset loadPreset(
        const std::filesystem::path& root)
    {
        effects_10_5::profile::Effects11Preset preset;
        std::string diagnostic;
        const auto loaded = effects_10_5::profile::loadEffects11Preset(
            root,
            preset,
            diagnostic);
        require(loaded,
            diagnostic.empty() ? "preset discovery failed" :
                                 diagnostic.c_str());
        require(preset.useEffect, "preset must enable UseEffect");
        const auto mainIndex = static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kEffect);
        require(preset.effects[mainIndex].present,
            "enbeffect.fx must be present");
        require(preset.effects[mainIndex].enabled,
            "enbeffect.fx must be enabled");
        require(preset.activeEffectCount() >= 1,
            "preset must expose an active effect graph");
        return preset;
    }

    void verifyNextGenPreset(const std::filesystem::path& root)
    {
        const auto preset = loadPreset(root);
        const auto& ssao = preset.ssaoSsill;
        require(ssao.enabled && ssao.useSelfIntersecting &&
                ssao.useIndirectLighting &&
                ssao.useComplexAmbientOcclusion &&
                ssao.enableComplexFilter && ssao.enableExterior &&
                ssao.enableInterior && ssao.filterBluriness == -2 &&
                std::fabs(ssao.resolutionScale - 0.35F) < 1.0e-6F &&
                std::fabs(ssao.sourceTexturesScale - 0.25F) < 1.0e-6F &&
                ssao.samplingQuality == -1 && ssao.sampleCount() == 20 &&
                ssao.filterRadius() == 2 &&
                std::fabs(ssao.samplingRange - 1.0F) < 1.0e-6F &&
                std::fabs(ssao.selectedAoIntensity(false) - 1.25F) <
                    1.0e-6F &&
                std::fabs(ssao.selectedAoIntensity(true) - 1.2F) <
                    1.0e-6F &&
                std::fabs(ssao.selectedAoAmount(false) - 0.8F) <
                    1.0e-6F &&
                std::fabs(ssao.selectedAoAmount(true) - 0.6F) <
                    1.0e-6F &&
                std::fabs(ssao.selectedIlAmount(false) - 5.0F) <
                    1.0e-6F &&
                std::fabs(ssao.selectedIlAmount(true) - 1.5F) <
                    1.0e-6F &&
                ssao.selectedMixingType(false) == 2 &&
                ssao.selectedMixingType(true) == 2,
            "typed Next-Gen Lighting SSAO/SSIL settings diverged");
        const auto& detailedShadow = preset.detailedShadow;
        require(detailedShadow.enabled &&
                !detailedShadow.firstPersonModels &&
                detailedShadow.quality == 0 &&
                detailedShadow.sampleCount() == 16 &&
                std::fabs(detailedShadow.resolutionScale() - 0.5F) <
                    1.0e-6F,
            "typed Next-Gen Lighting detailed-shadow settings diverged");
        require(preset.skylighting.enabled &&
                preset.skylighting.skyAmbientCalculation,
            "typed Next-Gen Lighting skylighting settings diverged");
        require(preset.complexParallax.enabled &&
                preset.complexParallax.quality == 1,
            "typed Next-Gen Lighting complex-parallax settings diverged");
        require(preset.reflections.enabled &&
                preset.reflections.puddlesEnabled &&
                preset.reflections.quality == 0 &&
                preset.reflections.sampleCount() == 12 &&
                preset.reflections.refinementCount() == 3,
            "typed Next-Gen Lighting reflection settings diverged");
    }

    class ScopedPresetFixture final
    {
    public:
        ScopedPresetFixture()
        {
            root_ = std::filesystem::temp_directory_path() /
                ("effects_10_5Preset-" + std::to_string(_getpid()));
            std::error_code error;
            std::filesystem::remove_all(root_, error);
            std::filesystem::create_directories(root_);
        }

        ~ScopedPresetFixture()
        {
            std::error_code error;
            std::filesystem::remove_all(root_, error);
        }

        void write(
            const std::filesystem::path& relativePath,
            const char* contents) const
        {
            const auto path = root_ / relativePath;
            std::filesystem::create_directories(path.parent_path());
            std::ofstream stream(path, std::ios::binary);
            stream << contents;
            stream.close();
            if (!stream) {
                throw std::runtime_error(
                    "could not write temporary preset fixture");
            }
        }

        [[nodiscard]] const std::filesystem::path& root() const noexcept
        {
            return root_;
        }

    private:
        std::filesystem::path root_;
    };

    void verifyWeatherDiscovery()
    {
        ScopedPresetFixture fixture;
        fixture.write(
            "enbseries.ini",
            "[GLOBAL]\nUseEffect=true\n"
            "[WEATHER]\nEnableMultipleWeathers=true\n");
        fixture.write("enbseries/enbeffect.fx", "// fixture\n");
        fixture.write(
            "enbseries/_weatherlist.ini",
            "[WEATHER01]\n"
            "FileName=Weather/Clear.ini\n"
            "WeatherIDs=00123456, FF654321\n"
            "[WEATHER499]\n"
            "FileName=\n");
        fixture.write(
            "enbseries/Weather/Clear.ini",
            "[BLOOM]\nAmountDay=0.75\n");

        effects_10_5::profile::Effects11Preset preset;
        std::string diagnostic;
        const auto loaded = effects_10_5::profile::loadEffects11Preset(
            fixture.root(), preset, diagnostic);
        require(loaded,
            diagnostic.empty() ? "weather preset discovery failed" :
                                 diagnostic.c_str());
        require(preset.multipleWeathers &&
                preset.weatherSettings.size() == 1 &&
                preset.weatherIndex.size() == 2,
            "weather list must retain one document for both local IDs");
        const auto* first = preset.weather(0xAA123456U);
        const auto* second = preset.weather(0x00654321U);
        require(first && first == second &&
                first->floating("BLOOM", "AmountDay", 0.0F) == 0.75F,
            "weather lookup must normalize plugin bytes and reuse settings");
        require(preset.weather(0x00111111U) == nullptr,
            "unknown weather IDs must fall back to base settings");
    }

    void verifyOriginalResourcePolicy()
    {
        ScopedPresetFixture fixture;
        fixture.write(
            "enbseries.ini",
            "[GLOBAL]\nUseEffect=true\n"
            "[EFFECT]\n"
            "UseOriginalObjectsProcessing=true\n"
            "UseOriginalPostProcessing=true\n"
            "UseOriginalColorFilter=false\n"
            "UseOriginalBloom=true\n"
            "UseOriginalAdaptation=true\n"
            "EnableBloom=true\n"
            "EnableAdaptation=true\n");
        fixture.write("enbseries/enbeffect.fx", "// fixture\n");
        fixture.write("enbseries/enbbloom.fx", "// fixture\n");
        fixture.write("enbseries/enbadaptation.fx", "// fixture\n");

        effects_10_5::profile::Effects11Preset preset;
        std::string diagnostic;
        require(effects_10_5::profile::loadEffects11Preset(
                    fixture.root(), preset, diagnostic),
            diagnostic.empty() ? "host-policy preset discovery failed" :
                                 diagnostic.c_str());
        require(preset.hostPolicy.useOriginalObjectsProcessing &&
                preset.hostPolicy.useOriginalPostProcessing &&
                !preset.hostPolicy.useOriginalColorFilter &&
                preset.hostPolicy.useOriginalBloom &&
                preset.hostPolicy.useOriginalAdaptation,
            "all five original-processing keys must be parsed explicitly");

        const auto bloomIndex = static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kBloom);
        const auto adaptationIndex = static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kAdaptation);
        require(preset.effects[bloomIndex].requestedEnabled &&
                !preset.effects[bloomIndex].enabled,
            "original bloom must suppress custom bloom execution");
        require(preset.effects[adaptationIndex].requestedEnabled &&
                !preset.effects[adaptationIndex].enabled,
            "original adaptation must suppress custom adaptation execution");
    }

    void verifyCustomResourcePolicy()
    {
        ScopedPresetFixture fixture;
        fixture.write(
            "enbseries.ini",
            "[GLOBAL]\nUseEffect=true\n"
            "[EFFECT]\n"
            "UseOriginalBloom=false\n"
            "UseOriginalAdaptation=false\n"
            "EnableBloom=true\n"
            "EnableAdaptation=true\n");
        fixture.write("enbseries/enbeffect.fx", "// fixture\n");
        fixture.write("enbseries/enbbloom.fx", "// fixture\n");
        fixture.write("enbseries/enbadaptation.fx", "// fixture\n");

        effects_10_5::profile::Effects11Preset preset;
        std::string diagnostic;
        require(effects_10_5::profile::loadEffects11Preset(
                    fixture.root(), preset, diagnostic),
            diagnostic.empty() ? "custom-policy preset discovery failed" :
                                 diagnostic.c_str());
        const auto bloomIndex = static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kBloom);
        const auto adaptationIndex = static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kAdaptation);
        require(preset.effects[bloomIndex].requestedEnabled &&
                preset.effects[bloomIndex].enabled,
            "custom bloom must remain active when original bloom is disabled");
        require(preset.effects[adaptationIndex].requestedEnabled &&
                preset.effects[adaptationIndex].enabled,
            "custom adaptation must remain active when original adaptation is disabled");
    }

    void verifyPresetRootDiscovery()
    {
        {
            ScopedPresetFixture fixture;
            fixture.write(
                "Data/F4SE/Plugins/effects_10.5/ENB/enbseries.ini",
                "[GLOBAL]\nUseEffect=true\n");
            fixture.write(
                "Data/F4SE/Plugins/effects_10.5/ENB/enbseries/enbeffect.fx",
                "// direct drop-in fixture\n");
            fixture.write(
                "Data/Unrelated ENB/enbseries.ini",
                "[GLOBAL]\nUseEffect=true\n");
            fixture.write(
                "Data/Unrelated ENB/enbseries/enbeffect.fx",
                "// must remain undiscovered\n");

            std::string diagnostic;
            const auto discovered =
                effects_10_5::profile::discoverEffects11PresetRoot(
                    fixture.root(), diagnostic);
            require(!discovered.empty() && diagnostic.empty() &&
                    discovered == std::filesystem::weakly_canonical(
                        fixture.root() /
                        "Data/F4SE/Plugins/effects_10.5/ENB"),
                "A preset placed directly in the Effects 10.5 ENB directory must be discovered without scanning unrelated Data content.");
        }

        {
            ScopedPresetFixture fixture;
            fixture.write(
                "Data/F4SE/Plugins/effects_10.5/ENB/REACTOR/enbseries.ini",
                "[GLOBAL]\nUseEffect=true\n");
            fixture.write(
                "Data/F4SE/Plugins/effects_10.5/ENB/REACTOR/enbseries/enbeffect.fx",
                "// named preset fixture\n");

            std::string diagnostic;
            const auto discovered =
                effects_10_5::profile::discoverEffects11PresetRoot(
                    fixture.root(), diagnostic);
            require(!discovered.empty() && diagnostic.empty() &&
                    discovered == std::filesystem::weakly_canonical(
                        fixture.root() /
                        "Data/F4SE/Plugins/effects_10.5/ENB/REACTOR"),
                "One named directory below the Effects 10.5 ENB directory must be discovered.");
        }

        {
            ScopedPresetFixture fixture;
            for (const auto* name : { "REACTOR", "Second Preset" }) {
                const auto relative = std::filesystem::path(
                    "Data/F4SE/Plugins/effects_10.5/ENB") / name;
                fixture.write(
                    relative / "enbseries.ini",
                    "[GLOBAL]\nUseEffect=true\n");
                fixture.write(
                    relative / "enbseries/enbeffect.fx",
                    "// ambiguous fixture\n");
            }

            std::string diagnostic;
            const auto ambiguous =
                effects_10_5::profile::discoverEffects11PresetRoot(
                    fixture.root(), diagnostic);
            require(ambiguous.empty() &&
                    diagnostic.find("multiple ENB presets") !=
                        std::string::npos,
                "Multiple presets in the Effects 10.5 ENB directory must fail deterministic discovery.");
        }
    }
}

int main(int argc, char** argv)
{
    try {
        verifyNextGenPreset(
            std::filesystem::path(EFFECTS_10_5_PROFILE_ROOT));
        for (int index = 1; index < argc; ++index) {
            (void)loadPreset(std::filesystem::path(argv[index]));
        }

        effects_10_5::profile::IniDocument document;
        require(
            effects_10_5::profile::IniDocument::normalize(
                "  ENBEFFECT.FX  ") == "enbeffect.fx",
            "INI names must be case-insensitive and trimmed");
        verifyWeatherDiscovery();
        verifyOriginalResourcePolicy();
        verifyCustomResourcePolicy();
        verifyPresetRootDiscovery();
        std::cout << "Effects11 preset tests passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
