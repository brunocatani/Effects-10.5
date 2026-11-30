#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace effects_10_5::profile
{
    enum class EffectSlot : std::size_t
    {
        kPrePass,
        kBloom,
        kLens,
        kAdaptation,
        kEffect,
        kPostPass,
        kCount
    };

    inline constexpr std::array<const char*,
        static_cast<std::size_t>(EffectSlot::kCount)>
        kEffects11EffectFiles{
            "enbeffectprepass.fx",
            "enbbloom.fx",
            "enblens.fx",
            "enbadaptation.fx",
            "enbeffect.fx",
            "enbeffectpostpass.fx",
        };

    struct IniSection final
    {
        std::unordered_map<std::string, std::string> values;
    };

    class IniDocument final
    {
    public:
        [[nodiscard]] bool load(
            const std::filesystem::path& path,
            std::string& diagnostic) noexcept;
        [[nodiscard]] const IniSection* section(
            std::string_view name) const noexcept;
        [[nodiscard]] std::optional<std::string_view> value(
            std::string_view section,
            std::string_view key) const noexcept;
        [[nodiscard]] bool boolean(
            std::string_view section,
            std::string_view key,
            bool fallback) const noexcept;
        [[nodiscard]] std::uint32_t unsignedInteger(
            std::string_view section,
            std::string_view key,
            std::uint32_t fallback) const noexcept;
        [[nodiscard]] float floating(
            std::string_view section,
            std::string_view key,
            float fallback) const noexcept;
        [[nodiscard]] const std::unordered_map<
            std::string,
            IniSection>& sections() const noexcept
        {
            return sections_;
        }

        [[nodiscard]] static std::string normalize(
            std::string_view text);

    private:
        std::unordered_map<std::string, IniSection> sections_;
    };

    struct EffectPreset final
    {
        std::filesystem::path path;
        IniSection settings;
        std::uint32_t technique{ 1 };
        bool present{};
        bool requestedEnabled{};
        bool enabled{};
        bool required{};
    };

    struct Effects11HostPolicy final
    {
        bool useOriginalObjectsProcessing{};
        bool useOriginalPostProcessing{};
        bool useOriginalColorFilter{ true };
        bool useOriginalBloom{ true };
        bool useOriginalAdaptation{ true };
    };

    struct SsaoSsillPreset final
    {
        bool enabled{};
        bool useSelfIntersecting{};
        bool useIndirectLighting{};
        bool useComplexAmbientOcclusion{};
        bool enableComplexFilter{};
        bool enableExterior{ true };
        bool enableInterior{ true };
        std::int32_t filterBluriness{};
        float resolutionScale{ 0.5F };
        float sourceTexturesScale{ 0.5F };
        std::int32_t samplingQuality{ 1 };
        float samplingRange{ 1.0F };
        float aoIntensity{ 1.0F };
        float aoIntensityInterior{ 1.0F };
        float aoAmount{ 1.0F };
        float aoAmountInterior{ 1.0F };
        float ilAmount{ 1.0F };
        float ilAmountInterior{ 1.0F };
        std::uint32_t aoMixingType{};
        std::uint32_t aoMixingTypeInterior{};

        [[nodiscard]] bool activeFor(bool interior) const noexcept;
        [[nodiscard]] std::uint32_t sampleCount() const noexcept;
        [[nodiscard]] std::uint32_t filterRadius() const noexcept;
        [[nodiscard]] float selectedAoIntensity(bool interior) const noexcept;
        [[nodiscard]] float selectedAoAmount(bool interior) const noexcept;
        [[nodiscard]] float selectedIlAmount(bool interior) const noexcept;
        [[nodiscard]] std::uint32_t selectedMixingType(
            bool interior) const noexcept;
    };

    struct DetailedShadowPreset final
    {
        bool enabled{};
        bool firstPersonModels{ true };
        std::int32_t quality{ 1 };

        [[nodiscard]] std::uint32_t sampleCount() const noexcept;
        [[nodiscard]] float resolutionScale() const noexcept;
    };

    struct SkylightingPreset final
    {
        bool enabled{};
        bool skyAmbientCalculation{ true };
    };

    struct ComplexParallaxPreset final
    {
        bool enabled{};
        std::int32_t quality{ 1 };
    };

    struct ReflectionPreset final
    {
        bool enabled{};
        bool puddlesEnabled{};
        std::int32_t quality{ 1 };

        [[nodiscard]] bool requested() const noexcept
        {
            return enabled || puddlesEnabled;
        }

        [[nodiscard]] std::uint32_t sampleCount() const noexcept;
        [[nodiscard]] std::uint32_t refinementCount() const noexcept;
    };

    struct WaterPreset final
    {
        bool enabled{};
        bool selfReflection{};
        float reflectionAmount{ 1.0F };
        float reflectionBlurring{};
        float reflectionFlatness{};
        float fresnelMultiplier{ 1.0F };
    };

    struct Effects11Preset final
    {
        struct WeatherSettings final
        {
            std::filesystem::path path;
            IniDocument document;
        };

        std::filesystem::path root;
        std::filesystem::path effectsRoot;
        IniDocument series;
        Effects11HostPolicy hostPolicy;
        SsaoSsillPreset ssaoSsill;
        DetailedShadowPreset detailedShadow;
        SkylightingPreset skylighting;
        ComplexParallaxPreset complexParallax;
        ReflectionPreset reflections;
        WaterPreset water;
        std::array<EffectPreset,
            static_cast<std::size_t>(EffectSlot::kCount)>
            effects{};
        bool useEffect{};
        bool multipleWeathers{};
        std::vector<WeatherSettings> weatherSettings;
        std::unordered_map<std::uint32_t, std::size_t> weatherIndex;

        [[nodiscard]] std::size_t activeEffectCount() const noexcept;
        [[nodiscard]] const IniDocument* weather(
            std::uint32_t localWeatherId) const noexcept;
    };

    [[nodiscard]] bool loadEffects11Preset(
        const std::filesystem::path& root,
        Effects11Preset& preset,
        std::string& diagnostic) noexcept;

    [[nodiscard]] std::filesystem::path discoverEffects11PresetRoot(
        const std::filesystem::path& gameDirectory,
        std::string& diagnostic) noexcept;
}
