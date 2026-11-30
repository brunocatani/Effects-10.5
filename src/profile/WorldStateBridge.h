#pragma once

#include "profile/Effects11Preset.h"
#include "profile/FalloutParameterBridge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace effects_10_5::profile
{
    enum class WorldStateBridgeVerdict : std::uint8_t
    {
        kAccepted,
        kInvalidGameHour,
    };

    struct Effects11WorldFrame final
    {
        float gameHour{};
        float nightDayFactor{};
        float interiorFactor{};
        float bloomAmount{};
        float lensAmount{};
        EffectFloat4 weather{};
        EffectFloat4 timeOfDay1{};
        EffectFloat4 timeOfDay2{};
        EffectFloat4 enbParams01{};
    };

    struct WorldStateBridgeInspection final
    {
        WorldStateBridgeVerdict verdict{
            WorldStateBridgeVerdict::kInvalidGameHour
        };
        Effects11WorldFrame frame{};

        [[nodiscard]] constexpr bool accepted() const noexcept
        {
            return verdict == WorldStateBridgeVerdict::kAccepted;
        }
    };

    [[nodiscard]] inline float interpolateEffects11TimeValue(
        const IniDocument& series,
        const char* section,
        const char* baseName,
        const EffectFloat4& timeOfDay1,
        const EffectFloat4& timeOfDay2,
        const float fallback) noexcept
    {
        const std::array<const char*, 8> suffixes{
            "Dawn",
            "Sunrise",
            "Day",
            "Sunset",
            "Dusk",
            "Night",
            "InteriorDay",
            "InteriorNight",
        };
        const std::array weights{
            timeOfDay1.x,
            timeOfDay1.y,
            timeOfDay1.z,
            timeOfDay1.w,
            timeOfDay2.x,
            timeOfDay2.y,
            timeOfDay2.z,
            timeOfDay2.w,
        };
        float value{};
        for (std::size_t index = 0; index < suffixes.size(); ++index) {
            std::string key = baseName;
            key += suffixes[index];
            value += weights[index] *
                series.floating(section, key, fallback);
        }
        return value;
    }

    [[nodiscard]] inline float interpolateEffects11WeatherTimeValue(
        const IniDocument& series,
        const IniDocument* currentWeather,
        const IniDocument* outgoingWeather,
        const float weatherBlend,
        const bool interior,
        const char* section,
        const char* baseName,
        const EffectFloat4& timeOfDay1,
        const EffectFloat4& timeOfDay2,
        const float fallback) noexcept
    {
        const auto baseValue = interpolateEffects11TimeValue(
            series,
            section,
            baseName,
            timeOfDay1,
            timeOfDay2,
            fallback);
        const auto ignoreWeather = series.boolean(
            section,
            interior ? "IgnoreWeatherSystemInterior" :
                       "IgnoreWeatherSystem",
            interior);
        if (ignoreWeather || (!currentWeather && !outgoingWeather)) {
            return baseValue;
        }
        const auto currentValue = currentWeather ?
            interpolateEffects11TimeValue(
                *currentWeather,
                section,
                baseName,
                timeOfDay1,
                timeOfDay2,
                baseValue) : baseValue;
        const auto outgoingValue = outgoingWeather ?
            interpolateEffects11TimeValue(
                *outgoingWeather,
                section,
                baseName,
                timeOfDay1,
                timeOfDay2,
                baseValue) : baseValue;
        const auto blend = std::clamp(weatherBlend, 0.0F, 1.0F);
        return outgoingValue + blend * (currentValue - outgoingValue);
    }

    [[nodiscard]] inline WorldStateBridgeInspection
        buildEffects11WorldFrame(
            const float observedGameHour,
            const bool interior,
            const std::uint32_t currentWeatherId,
            const std::uint32_t outgoingWeatherId,
            const float weatherBlend,
            const IniDocument* currentWeather,
            const IniDocument* outgoingWeather,
            const IniDocument& series) noexcept
    {
        WorldStateBridgeInspection result{};
        if (!std::isfinite(observedGameHour) ||
            !std::isfinite(weatherBlend)) {
            return result;
        }

        constexpr float hoursPerDay = 24.0F;
        constexpr float halfDay = hoursPerDay * 0.5F;
        const auto gameHour = std::clamp(
            observedGameHour,
            0.0F,
            hoursPerDay);
        const auto nightTime = series.floating(
            "TIMEOFDAY", "NightTime", 1.0F);
        const auto sunriseTime = series.floating(
            "TIMEOFDAY", "SunriseTime", 7.0F);
        const auto dawnDuration = series.floating(
            "TIMEOFDAY", "DawnDuration", 2.0F);
        const auto dayTime = series.floating(
            "TIMEOFDAY", "DayTime", 13.0F);
        const auto sunsetTime = series.floating(
            "TIMEOFDAY", "SunsetTime", 19.0F);
        const auto duskDuration = series.floating(
            "TIMEOFDAY", "DuskDuration", 2.0F);

        EffectFloat4 timeOfDay1{};
        EffectFloat4 timeOfDay2{};
        if (!interior) {
            const auto dawnStart = sunriseTime - dawnDuration;
            const auto dawnMid = sunriseTime - dawnDuration * 0.5F;
            const auto duskMid = sunsetTime + duskDuration * 0.5F;
            const auto duskEnd = sunsetTime + duskDuration;
            const std::array basePoints{
                nightTime,
                dawnStart,
                dawnMid,
                sunriseTime,
                dayTime,
                sunsetTime,
                duskMid,
                duskEnd,
            };
            std::array<float, 16> points{};
            for (std::size_t index = 0; index < basePoints.size(); ++index) {
                points[index] = basePoints[index];
                points[index + basePoints.size()] =
                    basePoints[index] + hoursPerDay;
            }
            std::size_t currentIndex{};
            std::size_t nextIndex{};
            float currentPoint{};
            float nextPoint{ hoursPerDay };
            for (std::size_t index = 0; index < points.size(); ++index) {
                const auto point = points[index];
                if (gameHour >= point && point >= currentPoint) {
                    currentIndex = index;
                    currentPoint = point;
                }
                if (point > gameHour && nextPoint >= point) {
                    nextIndex = index;
                    nextPoint = point;
                }
            }
            constexpr std::array<std::size_t, 8> factorMapping{
                5,
                5,
                0,
                1,
                2,
                3,
                4,
                5,
            };
            std::array<float, 6> factors{};
            const auto currentFactor = factorMapping[currentIndex % 8];
            const auto nextFactor = factorMapping[nextIndex % 8];
            const auto difference = std::max(
                std::abs(nextPoint - currentPoint),
                1.0F);
            const auto blend = std::clamp(
                std::abs(gameHour - currentPoint) / difference,
                0.0F,
                1.0F);
            if (currentFactor == nextFactor) {
                factors[currentFactor] = 1.0F;
            } else {
                factors[currentFactor] = 1.0F - blend;
                factors[nextFactor] = blend;
            }
            const auto curvedDay = std::clamp(
                std::pow(factors[2], 0.6F),
                0.0F,
                1.0F);
            if (curvedDay > 0.0F) {
                const auto complement = 1.0F - curvedDay;
                if (factors[1] > 0.0F) {
                    factors[1] = complement;
                }
                if (factors[3] > 0.0F) {
                    factors[3] = complement;
                }
            }
            factors[2] = curvedDay;
            timeOfDay1 = {
                factors[0],
                factors[1],
                factors[2],
                factors[3],
            };
            timeOfDay2.x = factors[4];
            timeOfDay2.y = factors[5];
        }

        auto distanceToNight = std::abs(gameHour - nightTime);
        if (distanceToNight > halfDay) {
            distanceToNight = hoursPerDay - distanceToNight;
        }
        auto distanceToDay = std::abs(gameHour - dayTime);
        if (distanceToDay > halfDay) {
            distanceToDay = hoursPerDay - distanceToDay;
        }
        const auto distanceSum = distanceToNight + distanceToDay;
        const auto nightDayFactor = distanceSum > 0.0F ?
            distanceToNight / distanceSum : 0.5F;
        const auto interiorFactor = interior ? 1.0F : 0.0F;
        timeOfDay2.z = interiorFactor * nightDayFactor;
        timeOfDay2.w = interiorFactor * (1.0F - nightDayFactor);

        const auto bloomAmount = interpolateEffects11WeatherTimeValue(
            series,
            currentWeather,
            outgoingWeather,
            weatherBlend,
            interior,
            "BLOOM",
            "Amount",
            timeOfDay1,
            timeOfDay2,
            0.1F);
        const auto lensAmount = interpolateEffects11WeatherTimeValue(
            series,
            currentWeather,
            outgoingWeather,
            weatherBlend,
            interior,
            "LENS",
            "Amount",
            timeOfDay1,
            timeOfDay2,
            1.0F);
        result.frame = {
            gameHour,
            nightDayFactor,
            interiorFactor,
            bloomAmount,
            lensAmount,
            {
                static_cast<float>(currentWeatherId),
                static_cast<float>(outgoingWeatherId),
                std::clamp(weatherBlend, 0.0F, 1.0F),
                gameHour,
            },
            timeOfDay1,
            timeOfDay2,
            {
                bloomAmount,
                lensAmount,
                0.0F,
                0.0F,
            },
        };
        result.verdict = WorldStateBridgeVerdict::kAccepted;
        return result;
    }
}
