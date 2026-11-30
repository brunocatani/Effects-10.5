#include "PCH.h"

#include "control/RuntimeControl.h"

#include "control/RuntimeControlModel.h"
#include "profile/Effects11Preset.h"
#include "renderer/RuntimeActivity.h"
#include "support/Logger.h"

#include <fstream>

namespace effects_10_5::control
{
    namespace
    {
        [[nodiscard]] std::filesystem::path resolveControlPath() noexcept
        {
            try {
                PWSTR documentsPath = nullptr;
                if (FAILED(SHGetKnownFolderPath(
                        FOLDERID_Documents,
                        KF_FLAG_DEFAULT,
                        nullptr,
                        &documentsPath)) ||
                    !documentsPath) {
                    return {};
                }

                const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>
                    documents{ documentsPath, &CoTaskMemFree };
                return std::filesystem::path(documents.get()) /
                    L"My Games" / L"Fallout4VR" / L"Mods_Config" / L"effects_10.5" / L"effects_10.5.ini";
            } catch (...) {
                return {};
            }
        }

        [[nodiscard]] bool ensureDefaultControlFile(const std::filesystem::path& path) noexcept
        {
            try {
                if (std::filesystem::exists(path)) return std::filesystem::is_regular_file(path);
                std::filesystem::create_directories(path.parent_path());
                std::ofstream output(path, std::ios::out | std::ios::binary | std::ios::noreplace);
                if (!output) return std::filesystem::is_regular_file(path);
                const RuntimeControlSnapshot defaults{};
                output << std::boolalpha;
                output << "[General]\n";
                output << "EnableEffects=" << defaults.effectsEnabled << '\n';
                output << "EnableSSAO=" << defaults.ssaoEnabled << '\n';
                output << "EnableDetailedShadows=" << defaults.detailedShadowsEnabled << '\n';
                output << "EnableSkylighting=" << defaults.skylightingEnabled << '\n';
                output << "EnableComplexParallax=" << defaults.complexParallaxEnabled << '\n';
                output << "EnableReflections=" << defaults.reflectionsEnabled << '\n';
                output << "EnablePuddleReflections=" << defaults.puddleReflectionsEnabled << '\n';
                output << "[Reflections]\n";
                output << "EnableStableScreenSpaceReflections=" << defaults.stableScreenSpaceReflectionsEnabled << '\n';
                output << "EnableSurfaceAnchoredCubemaps=" << defaults.surfaceAnchoredCubemapsEnabled << '\n';
                output << "EnableWaterWorldReflections=" << defaults.waterWorldReflectionsEnabled << '\n';
                output << "[Performance]\n";
                output << "EnableStereoSSAOReuse=" << defaults.stereoSsaoReuseEnabled << '\n';
                output << "EnableStereoContactShadowReuse=" << defaults.stereoContactShadowReuseEnabled << '\n';
                output << "EnableStereoSkylightingReuse=" << defaults.stereoSkylightingReuseEnabled << '\n';
                output << "EnableFoveatedReflections=" << defaults.foveatedReflectionsEnabled << '\n';
                output << "[NativeVisuals]\n";
                output << "EnableNativeSAO=" << defaults.nativeSaoEnabled << '\n';
                output << "EnableFocusShadows=" << defaults.focusShadowsEnabled << '\n';
                output << "EnableExtendedWorldFarPlane=" << defaults.extendedWorldFarPlaneEnabled << '\n';
                output << "EnablePrecipitationOcclusion=" << defaults.precipitationOcclusionEnabled << '\n';
                output << "EnableImageSpaceModifiers=" << defaults.imageSpaceModifiersEnabled << '\n';
                output << "EnableNativeScreenSpaceMaterialPipeline=" << defaults.nativeScreenSpaceMaterialPipelineEnabled << '\n';
                output << "EnableLensFlare=" << defaults.lensFlareEnabled << '\n';
                output << "EnableSunbeams=" << defaults.sunbeamsEnabled << '\n';
                output.flush();
                if (output.good()) return true;
                output.close();
                std::error_code error;
                std::filesystem::remove(path, error);
            } catch (const std::exception& error) {
                logging::warn("Could not create Effects 10.5 configuration: {}", error.what());
            }
            return false;
        }

        [[nodiscard]] bool optionalSwitch(
            const profile::IniDocument& document,
            const std::string_view section,
            const std::string_view key,
            const bool fallback,
            bool& output,
            std::string& diagnostic) noexcept
        {
            const auto value = document.value(section, key);
            if (!value) {
                output = fallback;
                return true;
            }
            const auto parsed = parseEffectsSwitch(*value);
            if (parsed == EffectsSwitchValue::kInvalid) {
                diagnostic = "[" + std::string(section) + "] " +
                    std::string(key) + " has invalid value '" +
                    std::string(*value) + "'";
                return false;
            }
            output = parsed == EffectsSwitchValue::kEnabled;
            return true;
        }
    }

    RuntimeControl& RuntimeControl::get() noexcept
    {
        static auto* control = new RuntimeControl();
        return *control;
    }

    bool RuntimeControl::start() noexcept
    {
        auto expected = false;
        if (!monitorStarted_.compare_exchange_strong(
                expected,
                true,
                std::memory_order_acq_rel)) {
            return true;
        }

        configPath_ = resolveControlPath();
        if (configPath_.empty()) {
            monitorStarted_.store(false, std::memory_order_release);
            logging::warn(
                "Runtime control could not resolve effects_10.5.ini; effects remain enabled without hot reload.");
            return false;
        }

        if (!ensureDefaultControlFile(configPath_)) {
            logging::warn("Effects 10.5 configuration is unavailable; compiled defaults remain active until a readable file appears.");
        }
        reloadIfChanged(true);
        try {
            monitor_ = std::jthread(
                [this](const std::stop_token stopToken) noexcept {
                    monitorMain(stopToken);
                });
            return true;
        } catch (...) {
            monitorStarted_.store(false, std::memory_order_release);
            logging::warn(
                "Runtime control monitor could not start; the initial EnableEffects value remains active.");
            return false;
        }
    }

    bool RuntimeControl::effectsEnabled() const noexcept
    {
        return effectsEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::ssaoEnabled() const noexcept
    {
        return ssaoEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::detailedShadowsEnabled() const noexcept
    {
        return detailedShadowsEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::skylightingEnabled() const noexcept
    {
        return skylightingEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::complexParallaxEnabled() const noexcept
    {
        return complexParallaxEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::reflectionsEnabled() const noexcept
    {
        return reflectionsEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::puddleReflectionsEnabled() const noexcept
    {
        return puddleReflectionsEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::stableScreenSpaceReflectionsEnabled() const noexcept
    {
        return stableScreenSpaceReflectionsEnabled_.load(
            std::memory_order_acquire);
    }

    bool RuntimeControl::surfaceAnchoredCubemapsEnabled() const noexcept
    {
        return surfaceAnchoredCubemapsEnabled_.load(
            std::memory_order_acquire);
    }

    bool RuntimeControl::waterWorldReflectionsEnabled() const noexcept
    {
        return waterWorldReflectionsEnabled_.load(
            std::memory_order_acquire);
    }

    bool RuntimeControl::stereoSsaoReuseEnabled() const noexcept
    {
        return stereoSsaoReuseEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::stereoContactShadowReuseEnabled() const noexcept
    {
        return stereoContactShadowReuseEnabled_.load(
            std::memory_order_acquire);
    }

    bool RuntimeControl::stereoSkylightingReuseEnabled() const noexcept
    {
        return stereoSkylightingReuseEnabled_.load(
            std::memory_order_acquire);
    }

    bool RuntimeControl::foveatedReflectionsEnabled() const noexcept
    {
        return foveatedReflectionsEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::nativeSaoEnabled() const noexcept
    {
        return nativeSaoEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::focusShadowsEnabled() const noexcept
    {
        return focusShadowsEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::extendedWorldFarPlaneEnabled() const noexcept
    {
        return extendedWorldFarPlaneEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::precipitationOcclusionEnabled() const noexcept
    {
        return precipitationOcclusionEnabled_.load(
            std::memory_order_acquire);
    }

    bool RuntimeControl::imageSpaceModifiersEnabled() const noexcept
    {
        return imageSpaceModifiersEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::nativeScreenSpaceMaterialPipelineEnabled()
        const noexcept
    {
        return nativeScreenSpaceMaterialPipelineEnabled_.load(
            std::memory_order_acquire);
    }

    bool RuntimeControl::lensFlareEnabled() const noexcept
    {
        return lensFlareEnabled_.load(std::memory_order_acquire);
    }

    bool RuntimeControl::sunbeamsEnabled() const noexcept
    {
        return sunbeamsEnabled_.load(std::memory_order_acquire);
    }

    RuntimeControlSnapshot RuntimeControl::snapshot() const noexcept
    {
        return {
            .monitorStarted =
                monitorStarted_.load(std::memory_order_acquire),
            .effectsEnabled = effectsEnabled(),
            .ssaoEnabled = ssaoEnabled(),
            .detailedShadowsEnabled = detailedShadowsEnabled(),
            .skylightingEnabled = skylightingEnabled(),
            .complexParallaxEnabled = complexParallaxEnabled(),
            .reflectionsEnabled = reflectionsEnabled(),
            .puddleReflectionsEnabled = puddleReflectionsEnabled(),
            .stableScreenSpaceReflectionsEnabled =
                stableScreenSpaceReflectionsEnabled(),
            .surfaceAnchoredCubemapsEnabled =
                surfaceAnchoredCubemapsEnabled(),
            .waterWorldReflectionsEnabled =
                waterWorldReflectionsEnabled(),
            .stereoSsaoReuseEnabled = stereoSsaoReuseEnabled(),
            .stereoContactShadowReuseEnabled =
                stereoContactShadowReuseEnabled(),
            .stereoSkylightingReuseEnabled =
                stereoSkylightingReuseEnabled(),
            .foveatedReflectionsEnabled = foveatedReflectionsEnabled(),
            .nativeSaoEnabled = nativeSaoEnabled(),
            .focusShadowsEnabled = focusShadowsEnabled(),
            .extendedWorldFarPlaneEnabled = extendedWorldFarPlaneEnabled(),
            .precipitationOcclusionEnabled =
                precipitationOcclusionEnabled(),
            .imageSpaceModifiersEnabled = imageSpaceModifiersEnabled(),
            .nativeScreenSpaceMaterialPipelineEnabled =
                nativeScreenSpaceMaterialPipelineEnabled(),
            .lensFlareEnabled = lensFlareEnabled(),
            .sunbeamsEnabled = sunbeamsEnabled(),
            .acceptedReloads =
                acceptedReloads_.load(std::memory_order_relaxed),
            .rejectedReloads =
                rejectedReloads_.load(std::memory_order_relaxed),
            .transitions = transitions_.load(std::memory_order_relaxed),
        };
    }

    void RuntimeControl::monitorMain(
        const std::stop_token stopToken) noexcept
    {
        std::unique_lock lock{ monitorMutex_ };
        while (!stopToken.stop_requested()) {
            monitorWake_.wait_for(
                lock,
                stopToken,
                kRuntimeControlPollInterval,
                []() noexcept { return false; });
            if (stopToken.stop_requested()) {
                break;
            }
            lock.unlock();
            reloadIfChanged(false);
            lock.lock();
        }
    }

    void RuntimeControl::reloadIfChanged(const bool force) noexcept
    {
        try {
            std::error_code timeError;
            const auto writeTime = std::filesystem::last_write_time(
                configPath_,
                timeError);
            if (timeError) {
                publishRejection(
                    "could not inspect " + configPath_.string() + ": " +
                    timeError.message());
                return;
            }
            if (!force && observedWriteTime_ &&
                *observedWriteTime_ == writeTime) {
                return;
            }
            observedWriteTime_ = writeTime;

            profile::IniDocument document;
            std::string diagnostic;
            if (!document.load(configPath_, diagnostic)) {
                publishRejection(diagnostic);
                return;
            }
            const auto value = document.value(
                "General",
                "EnableEffects");
            if (!value) {
                publishRejection(
                    "[General] EnableEffects is missing from " +
                    configPath_.string());
                return;
            }
            const auto parsed = parseEffectsSwitch(*value);
            if (parsed == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[General] EnableEffects has invalid value '" +
                    std::string(*value) + "'");
                return;
            }
            const auto ssaoValue = document.value(
                "General",
                "EnableSSAO");
            const auto parsedSsao = ssaoValue ?
                parseEffectsSwitch(*ssaoValue) :
                EffectsSwitchValue::kEnabled;
            if (parsedSsao == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[General] EnableSSAO has invalid value '" +
                    std::string(*ssaoValue) + "'");
                return;
            }
            const auto detailedShadowValue = document.value(
                "General",
                "EnableDetailedShadows");
            const auto parsedDetailedShadows = detailedShadowValue ?
                parseEffectsSwitch(*detailedShadowValue) :
                EffectsSwitchValue::kEnabled;
            if (parsedDetailedShadows == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[General] EnableDetailedShadows has invalid value '" +
                    std::string(*detailedShadowValue) + "'");
                return;
            }
            const auto skylightingValue = document.value(
                "General",
                "EnableSkylighting");
            const auto parsedSkylighting = skylightingValue ?
                parseEffectsSwitch(*skylightingValue) :
                EffectsSwitchValue::kEnabled;
            if (parsedSkylighting == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[General] EnableSkylighting has invalid value '" +
                    std::string(*skylightingValue) + "'");
                return;
            }
            const auto complexParallaxValue = document.value(
                "General",
                "EnableComplexParallax");
            const auto parsedComplexParallax = complexParallaxValue ?
                parseEffectsSwitch(*complexParallaxValue) :
                EffectsSwitchValue::kEnabled;
            if (parsedComplexParallax == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[General] EnableComplexParallax has invalid value '" +
                    std::string(*complexParallaxValue) + "'");
                return;
            }
            const auto reflectionsValue = document.value(
                "General",
                "EnableReflections");
            const auto parsedReflections = reflectionsValue ?
                parseEffectsSwitch(*reflectionsValue) :
                EffectsSwitchValue::kEnabled;
            if (parsedReflections == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[General] EnableReflections has invalid value '" +
                    std::string(*reflectionsValue) + "'");
                return;
            }
            const auto puddleReflectionsValue = document.value(
                "General",
                "EnablePuddleReflections");
            const auto parsedPuddleReflections = puddleReflectionsValue ?
                parseEffectsSwitch(*puddleReflectionsValue) :
                EffectsSwitchValue::kEnabled;
            if (parsedPuddleReflections == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[General] EnablePuddleReflections has invalid value '" +
                    std::string(*puddleReflectionsValue) + "'");
                return;
            }
            bool stableScreenSpaceReflectionsEnabled{ true };
            bool surfaceAnchoredCubemapsEnabled{ true };
            bool waterWorldReflectionsEnabled{};
            std::string reflectionDiagnostic;
            if (!optionalSwitch(
                    document,
                    "Reflections",
                    "EnableStableScreenSpaceReflections",
                    true,
                    stableScreenSpaceReflectionsEnabled,
                    reflectionDiagnostic) ||
                !optionalSwitch(
                    document,
                    "Reflections",
                    "EnableSurfaceAnchoredCubemaps",
                    true,
                    surfaceAnchoredCubemapsEnabled,
                    reflectionDiagnostic) ||
                !optionalSwitch(
                    document,
                    "Reflections",
                    "EnableWaterWorldReflections",
                    false,
                    waterWorldReflectionsEnabled,
                    reflectionDiagnostic)) {
                publishRejection(reflectionDiagnostic);
                return;
            }
            const auto stereoSsaoReuseValue = document.value(
                "Performance",
                "EnableStereoSSAOReuse");
            const auto parsedStereoSsaoReuse = stereoSsaoReuseValue ?
                parseEffectsSwitch(*stereoSsaoReuseValue) :
                EffectsSwitchValue::kEnabled;
            if (parsedStereoSsaoReuse == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[Performance] EnableStereoSSAOReuse has invalid value '" +
                    std::string(*stereoSsaoReuseValue) + "'");
                return;
            }
            const auto stereoContactShadowReuseValue = document.value(
                "Performance",
                "EnableStereoContactShadowReuse");
            const auto parsedStereoContactShadowReuse =
                stereoContactShadowReuseValue ?
                    parseEffectsSwitch(*stereoContactShadowReuseValue) :
                    EffectsSwitchValue::kEnabled;
            if (parsedStereoContactShadowReuse ==
                EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[Performance] EnableStereoContactShadowReuse has invalid value '" +
                    std::string(*stereoContactShadowReuseValue) + "'");
                return;
            }
            const auto stereoSkylightingReuseValue = document.value(
                "Performance",
                "EnableStereoSkylightingReuse");
            const auto parsedStereoSkylightingReuse =
                stereoSkylightingReuseValue ?
                    parseEffectsSwitch(*stereoSkylightingReuseValue) :
                    EffectsSwitchValue::kEnabled;
            if (parsedStereoSkylightingReuse ==
                EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[Performance] EnableStereoSkylightingReuse has invalid value '" +
                    std::string(*stereoSkylightingReuseValue) + "'");
                return;
            }
            const auto foveatedReflectionsValue = document.value(
                "Performance",
                "EnableFoveatedReflections");
            const auto parsedFoveatedReflections =
                foveatedReflectionsValue ?
                    parseEffectsSwitch(*foveatedReflectionsValue) :
                    EffectsSwitchValue::kDisabled;
            if (parsedFoveatedReflections == EffectsSwitchValue::kInvalid) {
                publishRejection(
                    "[Performance] EnableFoveatedReflections has invalid value '" +
                    std::string(*foveatedReflectionsValue) + "'");
                return;
            }
            bool nativeSaoEnabled{};
            bool focusShadowsEnabled{};
            bool extendedWorldFarPlaneEnabled{};
            bool precipitationOcclusionEnabled{};
            bool imageSpaceModifiersEnabled{};
            bool nativeScreenSpaceMaterialPipelineEnabled{};
            bool lensFlareEnabled{};
            bool sunbeamsEnabled{};
            std::string nativeVisualDiagnostic;
            if (!optionalSwitch(
                    document,
                    "NativeVisuals",
                    "EnableNativeSAO",
                    false,
                    nativeSaoEnabled,
                    nativeVisualDiagnostic) ||
                !optionalSwitch(
                    document,
                    "NativeVisuals",
                    "EnableFocusShadows",
                    false,
                    focusShadowsEnabled,
                    nativeVisualDiagnostic) ||
                !optionalSwitch(
                    document,
                    "NativeVisuals",
                    "EnableExtendedWorldFarPlane",
                    true,
                    extendedWorldFarPlaneEnabled,
                    nativeVisualDiagnostic) ||
                !optionalSwitch(
                    document,
                    "NativeVisuals",
                    "EnablePrecipitationOcclusion",
                    true,
                    precipitationOcclusionEnabled,
                    nativeVisualDiagnostic) ||
                !optionalSwitch(
                    document,
                    "NativeVisuals",
                    "EnableImageSpaceModifiers",
                    true,
                    imageSpaceModifiersEnabled,
                    nativeVisualDiagnostic) ||
                !optionalSwitch(
                    document,
                    "NativeVisuals",
                    "EnableNativeScreenSpaceMaterialPipeline",
                    true,
                    nativeScreenSpaceMaterialPipelineEnabled,
                    nativeVisualDiagnostic) ||
                !optionalSwitch(
                    document,
                    "NativeVisuals",
                    "EnableLensFlare",
                    true,
                    lensFlareEnabled,
                    nativeVisualDiagnostic) ||
                !optionalSwitch(
                    document,
                    "NativeVisuals",
                    "EnableSunbeams",
                    true,
                    sunbeamsEnabled,
                    nativeVisualDiagnostic)) {
                publishRejection(nativeVisualDiagnostic);
                return;
            }

            lastDiagnostic_.clear();
            const auto enabled = parsed == EffectsSwitchValue::kEnabled;
            const auto previous = effectsEnabled_.exchange(
                enabled,
                std::memory_order_acq_rel);
            const auto ssaoEnabled =
                parsedSsao == EffectsSwitchValue::kEnabled;
            const auto previousSsao = ssaoEnabled_.exchange(
                ssaoEnabled,
                std::memory_order_acq_rel);
            const auto detailedShadowsEnabled =
                parsedDetailedShadows == EffectsSwitchValue::kEnabled;
            const auto previousDetailedShadows =
                detailedShadowsEnabled_.exchange(
                    detailedShadowsEnabled,
                    std::memory_order_acq_rel);
            const auto skylightingEnabled =
                parsedSkylighting == EffectsSwitchValue::kEnabled;
            const auto previousSkylighting = skylightingEnabled_.exchange(
                skylightingEnabled,
                std::memory_order_acq_rel);
            const auto complexParallaxEnabled =
                parsedComplexParallax == EffectsSwitchValue::kEnabled;
            const auto previousComplexParallax =
                complexParallaxEnabled_.exchange(
                    complexParallaxEnabled,
                    std::memory_order_acq_rel);
            const auto reflectionsEnabled =
                parsedReflections == EffectsSwitchValue::kEnabled;
            const auto previousReflections = reflectionsEnabled_.exchange(
                reflectionsEnabled,
                std::memory_order_acq_rel);
            const auto puddleReflectionsEnabled =
                parsedPuddleReflections == EffectsSwitchValue::kEnabled;
            const auto previousPuddleReflections =
                puddleReflectionsEnabled_.exchange(
                    puddleReflectionsEnabled,
                    std::memory_order_acq_rel);
            const auto previousStableScreenSpaceReflections =
                stableScreenSpaceReflectionsEnabled_.exchange(
                    stableScreenSpaceReflectionsEnabled,
                    std::memory_order_acq_rel);
            const auto previousSurfaceAnchoredCubemaps =
                surfaceAnchoredCubemapsEnabled_.exchange(
                    surfaceAnchoredCubemapsEnabled,
                    std::memory_order_acq_rel);
            const auto previousWaterWorldReflections =
                waterWorldReflectionsEnabled_.exchange(
                    waterWorldReflectionsEnabled,
                    std::memory_order_acq_rel);
            const auto stereoSsaoReuseEnabled =
                parsedStereoSsaoReuse == EffectsSwitchValue::kEnabled;
            const auto previousStereoSsaoReuse =
                stereoSsaoReuseEnabled_.exchange(
                    stereoSsaoReuseEnabled,
                    std::memory_order_acq_rel);
            const auto stereoContactShadowReuseEnabled =
                parsedStereoContactShadowReuse ==
                    EffectsSwitchValue::kEnabled;
            const auto previousStereoContactShadowReuse =
                stereoContactShadowReuseEnabled_.exchange(
                    stereoContactShadowReuseEnabled,
                    std::memory_order_acq_rel);
            const auto stereoSkylightingReuseEnabled =
                parsedStereoSkylightingReuse ==
                    EffectsSwitchValue::kEnabled;
            const auto previousStereoSkylightingReuse =
                stereoSkylightingReuseEnabled_.exchange(
                    stereoSkylightingReuseEnabled,
                    std::memory_order_acq_rel);
            const auto foveatedReflectionsEnabled =
                parsedFoveatedReflections == EffectsSwitchValue::kEnabled;
            const auto previousFoveatedReflections =
                foveatedReflectionsEnabled_.exchange(
                    foveatedReflectionsEnabled,
                    std::memory_order_acq_rel);
            const auto previousNativeSao = nativeSaoEnabled_.exchange(
                nativeSaoEnabled,
                std::memory_order_acq_rel);
            const auto previousFocusShadows = focusShadowsEnabled_.exchange(
                focusShadowsEnabled,
                std::memory_order_acq_rel);
            const auto previousExtendedWorldFarPlane =
                extendedWorldFarPlaneEnabled_.exchange(
                    extendedWorldFarPlaneEnabled,
                    std::memory_order_acq_rel);
            const auto previousPrecipitationOcclusion =
                precipitationOcclusionEnabled_.exchange(
                    precipitationOcclusionEnabled,
                    std::memory_order_acq_rel);
            const auto previousImageSpaceModifiers =
                imageSpaceModifiersEnabled_.exchange(
                    imageSpaceModifiersEnabled,
                    std::memory_order_acq_rel);
            const auto previousNativeScreenSpaceMaterialPipeline =
                nativeScreenSpaceMaterialPipelineEnabled_.exchange(
                    nativeScreenSpaceMaterialPipelineEnabled,
                    std::memory_order_acq_rel);
            const auto previousLensFlare = lensFlareEnabled_.exchange(
                lensFlareEnabled,
                std::memory_order_acq_rel);
            const auto previousSunbeams = sunbeamsEnabled_.exchange(
                sunbeamsEnabled,
                std::memory_order_acq_rel);
            renderer::publishRuntimeActivity(
                renderer::makeRuntimeActivityMask(
                    enabled,
                    skylightingEnabled,
                    reflectionsEnabled,
                    puddleReflectionsEnabled,
                    complexParallaxEnabled));
            acceptedReloads_.fetch_add(1, std::memory_order_relaxed);
            if (hasAcceptedValue_ &&
                (previous != enabled || previousSsao != ssaoEnabled ||
                 previousDetailedShadows != detailedShadowsEnabled ||
                 previousSkylighting != skylightingEnabled ||
                 previousComplexParallax != complexParallaxEnabled ||
                 previousReflections != reflectionsEnabled ||
                 previousPuddleReflections != puddleReflectionsEnabled ||
                 previousStableScreenSpaceReflections !=
                    stableScreenSpaceReflectionsEnabled ||
                 previousSurfaceAnchoredCubemaps !=
                    surfaceAnchoredCubemapsEnabled ||
                 previousWaterWorldReflections !=
                    waterWorldReflectionsEnabled ||
                 previousStereoSsaoReuse != stereoSsaoReuseEnabled ||
                 previousStereoContactShadowReuse !=
                    stereoContactShadowReuseEnabled ||
                 previousStereoSkylightingReuse !=
                    stereoSkylightingReuseEnabled ||
                 previousFoveatedReflections !=
                    foveatedReflectionsEnabled ||
                 previousNativeSao != nativeSaoEnabled ||
                 previousFocusShadows != focusShadowsEnabled ||
                 previousExtendedWorldFarPlane !=
                    extendedWorldFarPlaneEnabled ||
                 previousPrecipitationOcclusion !=
                    precipitationOcclusionEnabled ||
                 previousImageSpaceModifiers !=
                    imageSpaceModifiersEnabled ||
                 previousNativeScreenSpaceMaterialPipeline !=
                    nativeScreenSpaceMaterialPipelineEnabled ||
                 previousLensFlare != lensFlareEnabled ||
                 previousSunbeams != sunbeamsEnabled)) {
                transitions_.fetch_add(1, std::memory_order_relaxed);
            }
            hasAcceptedValue_ = true;
            logging::info(
                "Runtime control applied: [General] EnableEffects={}, EnableSSAO={}, EnableDetailedShadows={}, EnableSkylighting={}, EnableComplexParallax={}, EnableReflections={}, EnablePuddleReflections={}; [Reflections] EnableStableScreenSpaceReflections={}, EnableSurfaceAnchoredCubemaps={}, EnableWaterWorldReflections={}; [Performance] EnableStereoSSAOReuse={}, EnableStereoContactShadowReuse={}, EnableStereoSkylightingReuse={}, EnableFoveatedReflections={}; visual output is now {}.",
                enabled,
                ssaoEnabled,
                detailedShadowsEnabled,
                skylightingEnabled,
                complexParallaxEnabled,
                reflectionsEnabled,
                puddleReflectionsEnabled,
                stableScreenSpaceReflectionsEnabled,
                surfaceAnchoredCubemapsEnabled,
                waterWorldReflectionsEnabled,
                stereoSsaoReuseEnabled,
                stereoContactShadowReuseEnabled,
                stereoSkylightingReuseEnabled,
                foveatedReflectionsEnabled,
                enabled ? "Effects11" : "stock FO4VR");
            logging::info(
                "Native visual controls: SAO={}, focusShadows={}, extendedWorldFarPlane={}, precipitationOcclusion={}, imageSpaceModifiers={}, nativeScreenSpaceMaterialPipeline={}, lensFlare={}, sunbeams={}; stableScreenSpaceReflections={}, surfaceAnchoredCubemaps={}, waterWorldReflections={}.",
                nativeSaoEnabled,
                focusShadowsEnabled,
                extendedWorldFarPlaneEnabled,
                precipitationOcclusionEnabled,
                imageSpaceModifiersEnabled,
                nativeScreenSpaceMaterialPipelineEnabled,
                lensFlareEnabled,
                sunbeamsEnabled,
                stableScreenSpaceReflectionsEnabled,
                surfaceAnchoredCubemapsEnabled,
                waterWorldReflectionsEnabled);
        } catch (const std::exception& error) {
            publishRejection(error.what());
        } catch (...) {
            publishRejection("unknown runtime-control reload failure");
        }
    }

    void RuntimeControl::publishRejection(
        const std::string& diagnostic) noexcept
    {
        if (diagnostic == lastDiagnostic_) {
            return;
        }
        lastDiagnostic_ = diagnostic;
        rejectedReloads_.fetch_add(1, std::memory_order_relaxed);
        logging::warn(
            "Runtime control rejected an INI reload: {}; the last valid feature and reflection-control values remain active.",
            diagnostic);
    }
}
