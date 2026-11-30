#include "profile/Effects11Preset.h"
#include "profile/WorldStateBridge.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#include <process.h>

#ifndef EFFECTS_10_5_PROFILE_ROOT
#error EFFECTS_10_5_PROFILE_ROOT must identify the checked profile payload
#endif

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

    class ScopedWeatherFixture final
    {
    public:
        ScopedWeatherFixture()
        {
            root_ = std::filesystem::temp_directory_path() /
                ("effects_10_5WorldStateBridge-" +
                    std::to_string(_getpid()));
            std::error_code error;
            std::filesystem::remove_all(root_, error);
            std::filesystem::create_directories(root_);
        }

        ~ScopedWeatherFixture()
        {
            std::error_code error;
            std::filesystem::remove_all(root_, error);
        }

        [[nodiscard]] std::filesystem::path write(
            const char* name,
            const char* contents) const
        {
            const auto path = root_ / name;
            std::ofstream stream(path, std::ios::binary);
            stream << contents;
            stream.close();
            if (!stream) {
                throw std::runtime_error(
                    "could not write temporary weather fixture");
            }
            return path;
        }

    private:
        std::filesystem::path root_;
    };
}

int main()
{
    using effects_10_5::profile::buildEffects11WorldFrame;

    effects_10_5::profile::Effects11Preset preset;
    std::string diagnostic;
    if (!effects_10_5::profile::loadEffects11Preset(
            EFFECTS_10_5_PROFILE_ROOT,
            preset,
            diagnostic)) {
        std::cerr << diagnostic << '\n';
        return 1;
    }

    bool passed = true;
    const auto night = buildEffects11WorldFrame(
        1.0F, false, 0x1D670E, 0x1D6810, 0.25F,
        nullptr, nullptr, preset.series);
    passed &= expect(
        night.accepted() && night.frame.nightDayFactor == 0.0F &&
            night.frame.timeOfDay2.y == 1.0F,
        "the configured night anchor must produce pure night");
    passed &= expect(
        night.frame.interiorFactor == 0.0F &&
            night.frame.bloomAmount == 0.1F &&
            night.frame.enbParams01.x == 0.1F &&
            night.frame.enbParams01.y == 1.0F,
        "exterior ENB parameters must come from the preset");
    passed &= expect(
        night.frame.weather.x == static_cast<float>(0x1D670E) &&
            night.frame.weather.y == static_cast<float>(0x1D6810) &&
            night.frame.weather.z == 0.25F &&
            night.frame.weather.w == 1.0F,
        "Weather must expose current/outgoing local IDs, blend, and hour");

    const auto sunrise = buildEffects11WorldFrame(
        7.0F, false, 0, 0, 0.0F,
        nullptr, nullptr, preset.series);
    passed &= expect(
        sunrise.accepted() && sunrise.frame.timeOfDay1.y == 1.0F,
        "the configured sunrise anchor must produce pure sunrise");

    const auto day = buildEffects11WorldFrame(
        13.0F, false, 0, 0, 1.0F,
        nullptr, nullptr, preset.series);
    passed &= expect(
        day.accepted() && day.frame.nightDayFactor == 1.0F &&
            day.frame.timeOfDay1.z == 1.0F,
        "the configured day anchor must produce pure day");
    passed &= expect(
        nearlyEqual(
            buildEffects11WorldFrame(
                7.0F, false, 0, 0, 0.0F,
                nullptr, nullptr, preset.series).
                frame.nightDayFactor,
            0.5F) &&
            nearlyEqual(
                buildEffects11WorldFrame(
                    19.0F, false, 0, 0, 0.0F,
                    nullptr, nullptr, preset.series).
                frame.nightDayFactor,
                0.5F),
        "sunrise and sunset anchors must balance night and day");

    const auto interior = buildEffects11WorldFrame(
        13.0F, true, 0, 0, 0.0F,
        nullptr, nullptr, preset.series);
    passed &= expect(
        interior.accepted() &&
            interior.frame.interiorFactor == 1.0F &&
            interior.frame.timeOfDay2.z == 1.0F &&
            interior.frame.bloomAmount == 0.05F,
        "interior ENB parameters must come from the preset");
    passed &= expect(
        buildEffects11WorldFrame(-4.0F, false, 0, 0, -1.0F,
            nullptr, nullptr, preset.series).
                frame.gameHour == 0.0F &&
            buildEffects11WorldFrame(30.0F, false, 0, 0, 2.0F,
                nullptr, nullptr, preset.series).
                frame.gameHour == 24.0F,
        "finite engine hours must use the Effects11 clamp");
    passed &= expect(
        !buildEffects11WorldFrame(
            std::numeric_limits<float>::quiet_NaN(),
            false,
            0,
            0,
            0.0F,
            nullptr,
            nullptr,
            preset.series).
            accepted(),
        "non-finite engine time must fail closed");

    ScopedWeatherFixture weatherFixture;
    effects_10_5::profile::IniDocument weatherSeries;
    effects_10_5::profile::IniDocument currentWeather;
    effects_10_5::profile::IniDocument outgoingWeather;
    diagnostic.clear();
    passed &= expect(
        weatherSeries.load(
            weatherFixture.write(
                "series.ini",
                "[BLOOM]\n"
                "IgnoreWeatherSystem=false\n"
                "IgnoreWeatherSystemInterior=true\n"
                "AmountDay=0.1\n"
                "AmountInteriorDay=0.05\n"
                "AmountInteriorNight=0.05\n"),
            diagnostic),
        "base weather fixture must load");
    diagnostic.clear();
    passed &= expect(
        currentWeather.load(
            weatherFixture.write(
                "current.ini", "[BLOOM]\nAmountDay=0.8\n"),
            diagnostic),
        "current weather fixture must load");
    diagnostic.clear();
    passed &= expect(
        outgoingWeather.load(
            weatherFixture.write(
                "outgoing.ini", "[BLOOM]\nAmountDay=0.4\n"),
            diagnostic),
        "outgoing weather fixture must load");
    const auto blendedWeather = buildEffects11WorldFrame(
        13.0F,
        false,
        0x123456,
        0x654321,
        0.25F,
        &currentWeather,
        &outgoingWeather,
        weatherSeries);
    passed &= expect(
        blendedWeather.accepted() &&
            nearlyEqual(blendedWeather.frame.bloomAmount, 0.5F),
        "exterior weather must blend outgoing to current by the engine factor");
    const auto ignoredInteriorWeather = buildEffects11WorldFrame(
        13.0F,
        true,
        0x123456,
        0x654321,
        0.25F,
        &currentWeather,
        &outgoingWeather,
        weatherSeries);
    passed &= expect(
        ignoredInteriorWeather.accepted() &&
            nearlyEqual(ignoredInteriorWeather.frame.bloomAmount, 0.05F),
        "interior weather must honor IgnoreWeatherSystemInterior");

    if (!passed) {
        return 1;
    }
    std::cout << "World-state bridge tests passed\n";
    return 0;
}
