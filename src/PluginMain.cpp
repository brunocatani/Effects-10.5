#include "PCH.h"

#include "control/RuntimeControl.h"
#include "native_visuals/NativeVisualController.h"
#include "profile/ProfileRuntime.h"
#include "profile/WorldStateProbe.h"
#include "renderer/CensusRuntime.h"
#include "renderer/DispatcherHook.h"
#include "renderer/HdrParameterProbe.h"
#include "renderer/RGameLutHook.h"
#include "renderer/RenderTargetProbe.h"
#include "renderer/SceneDepthProvider.h"
#include "support/Logger.h"

extern "C" __declspec(dllexport) constinit F4SE::PluginVersionData
    F4SEPlugin_Version = []() noexcept {
        F4SE::PluginVersionData version{};
        version.PluginName("effects_10.5");
        version.PluginVersion(REL::Version(0, 1, 0));
        version.AuthorName("Effects 10.5");
        return version;
    }();

namespace
{
    constexpr std::size_t kSceneDepthTrampolineBytes = 0xE;

    void reportPluginBoundaryFailure(
        const char* boundary,
        const char* detail) noexcept
    {
        char message[1024]{};
        if (detail) {
            std::snprintf(
                message,
                sizeof(message),
                "Effects 10.5: %s failed: %s\n",
                boundary,
                detail);
        } else {
            std::snprintf(
                message,
                sizeof(message),
                "Effects 10.5: %s failed with an unknown exception.\n",
                boundary);
        }
        OutputDebugStringA(message);
        effects_10_5::logging::critical("{}", message);
    }
}

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Query(
    const F4SE::QueryInterface* a_f4se,
    F4SE::PluginInfo* a_info) noexcept
{
    try {
        if (!a_f4se || !a_info) {
            return false;
        }

        const auto loggerReady = effects_10_5::logging::init();
        if (!loggerReady) {
            OutputDebugStringA(
                "Effects 10.5: file logging is unavailable during Query.\n");
        }
        effects_10_5::logging::info("=== Effects 10.5 v0.1.0 query ===");

        a_info->infoVersion = F4SE::PluginInfo::kVersion;
        a_info->name = "effects_10.5";
        a_info->version = 100;

        if (a_f4se->IsEditor()) {
            effects_10_5::logging::critical(
                "Editor runtime is unsupported.");
            return false;
        }
        if (!REL::Module::IsVR()) {
            effects_10_5::logging::critical(
                "Fallout 4 VR runtime is required.");
            return false;
        }

        // F4SEVR 0.6.21 compiles its QueryInterface compatibility field as
        // 1.10.138.0. This is deliberately separate from Fallout4VR.exe's
        // 1.2.72.0 file-version and layout domain.
        const auto requiredRuntime = F4SE::RUNTIME_1_10_138;
        if (a_f4se->RuntimeVersion() < requiredRuntime) {
            effects_10_5::logging::critical(
                "Unsupported F4SE compatibility runtime {} (need >= {}).",
                a_f4se->RuntimeVersion().string(),
                requiredRuntime.string());
            return false;
        }

        const auto executableVersion = REL::Module::get().version();
        if (executableVersion != F4SE::RUNTIME_VR_1_2_72) {
            effects_10_5::logging::critical(
                "Only Fallout4VR.exe 1.2.72.0 is supported; executable={}, F4SE compatibility runtime={}.",
                executableVersion.string(),
                a_f4se->RuntimeVersion().string());
            return false;
        }

        effects_10_5::logging::info(
            "Runtime gate passed: Fallout4VR.exe {}, F4SE compatibility runtime {}.",
            executableVersion.string(),
            a_f4se->RuntimeVersion().string());
        return true;
    } catch (const std::exception& error) {
        reportPluginBoundaryFailure("F4SEPlugin_Query", error.what());
        return false;
    } catch (...) {
        reportPluginBoundaryFailure("F4SEPlugin_Query", nullptr);
        return false;
    }
}

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Load(
    const F4SE::LoadInterface* a_f4se) noexcept
{
    try {
        if (!a_f4se) {
            return false;
        }
        F4SE::Init(a_f4se, false);
        const auto rGameLutHook =
            effects_10_5::renderer::installEarlyRGameLutHook();
        if (!rGameLutHook.accepted()) {
            effects_10_5::logging::critical(
                "Verified ENB RGameLUT D3D11 boundary is unavailable: verdict={}, importCell=0x{:X}; native color filtering remains active.",
                effects_10_5::renderer::rGameLutHookVerdictName(
                    rGameLutHook.verdict),
                rGameLutHook.importCell);
        }
        if (!effects_10_5::control::RuntimeControl::get().start()) {
            effects_10_5::logging::warn(
                "Runtime EnableEffects hot reload is unavailable; the last accepted value remains active.");
        }
        if (!effects_10_5::native_visuals::startNativeVisualController()) {
            effects_10_5::logging::critical(
                "Verified non-SSR native visual gates are unavailable; native state remains untouched while independent Effects11 features continue.");
        }
        F4SE::AllocTrampoline(kSceneDepthTrampolineBytes);
        effects_10_5::logging::info(
            "Allocated {} bytes of F4SE branch trampoline storage for the guarded scene-depth call hook.",
            kSceneDepthTrampolineBytes);

        if (!effects_10_5::profile::initializeWorldStateProbe()) {
            effects_10_5::logging::critical(
                "Verified FO4VR sky/weather contract is unavailable; Effects11 world-state updates will fail closed.");
        } else {
            effects_10_5::logging::info(
                "Verified FO4VR sky/weather bridge initialized with executable and GetFormID identities.");
        }

        const auto depthProvider =
            effects_10_5::renderer::SceneDepthProvider::get().install();
        if (!depthProvider.accepted()) {
            effects_10_5::logging::warn(
                "Verified FO4VR scene-depth provider unavailable: verdict={}, callsite=0x{:X}, target=0x{:X}; presets that require TextureDepth will fail closed while depth-independent presets remain available.",
                effects_10_5::renderer::sceneDepthInstallVerdictName(
                    depthProvider.verdict),
                depthProvider.callsite,
                depthProvider.target);
        } else {
            effects_10_5::logging::info(
                "Guarded FO4VR scene-depth capture installed at callsite 0x{:X}, target 0x{:X}; capture remains dormant until the active Effects11 graph requests TextureDepth.",
                depthProvider.callsite,
                depthProvider.target);
        }

        if (!effects_10_5::profile::ProfileRuntime::get().
                startCompilation()) {
            effects_10_5::logging::warn(
                "Effects11 preset background preparation could not start; rendering remains stock.");
        }

        const auto targetProbe =
            effects_10_5::renderer::RenderTargetProbe::get().initialize();
        if (!targetProbe.accepted()) {
            effects_10_5::logging::critical(
                "Verified render-target resource contract unavailable: verdict={}, image=0x{:X}; descriptor capture is disabled and rendering remains stock.",
                effects_10_5::renderer::renderTargetProbeVerdictName(
                    targetProbe.verdict),
                targetProbe.imageBase);
        } else {
            effects_10_5::logging::info(
                "Read-only render-target descriptor probe accepted for image 0x{:X}; independently verified native adapted-light wrapper=0x{:X}.",
                targetProbe.imageBase,
                targetProbe.adaptedLightWrapper);
        }

        const auto parameterProbe =
            effects_10_5::renderer::HdrParameterProbe::get().initialize();
        if (!parameterProbe.accepted()) {
            effects_10_5::logging::critical(
                "Verified native HDR parameter contract unavailable: verdict={}, image=0x{:X}; parameter capture is disabled and rendering remains stock.",
                effects_10_5::renderer::hdrParameterProbeVerdictName(
                    parameterProbe.verdict),
                parameterProbe.imageBase);
        } else {
            effects_10_5::logging::info(
                "Read-only native HDR parameter probe accepted for image 0x{:X}; the wrapper is sampled only on verified raster HDR dispatches.",
                parameterProbe.imageBase);
        }

        const auto inspection =
            effects_10_5::renderer::inspectDispatcherHook();
        if (!inspection.accepted()) {
            effects_10_5::logging::critical(
                "Verified image-space dispatcher unavailable: verdict={}, target=0x{:X}; plugin remains loaded without modifying rendering.",
                effects_10_5::renderer::dispatcherHookVerdictName(
                    inspection.verdict),
                inspection.target);
            return true;
        }

        const auto installation =
            effects_10_5::renderer::installDispatcherHook();
        if (!installation.accepted()) {
            effects_10_5::logging::critical(
                "Image-space census hook installation failed: verdict={}, target=0x{:X}; plugin remains loaded without modifying rendering.",
                effects_10_5::renderer::dispatcherHookVerdictName(
                    installation.verdict),
                installation.target);
            return true;
        }

        constexpr auto reportInterval = std::chrono::seconds(5);
        if (!effects_10_5::renderer::CensusRuntime::get().startReporter(
                reportInterval)) {
            effects_10_5::logging::warn(
                "Renderer census installed, but the out-of-band reporter could not start; rendering remains stock.");
        }

        effects_10_5::logging::info(
            "Stock-preserving FO4VR image-space detour installed at 0x{:X}; verified raster HDR dispatches retain Bethesda's result unless the complete private two-eye Effects11 transaction succeeds.",
            installation.target);
        effects_10_5::logging::info(
            "Effects 10.5 load complete; the selected Effects11 preset compiles outside render callbacks and activates its isolated two-eye executor only after verified raster-HDR frame inputs are ready.");
        return true;
    } catch (const std::exception& error) {
        reportPluginBoundaryFailure("F4SEPlugin_Load", error.what());
        return false;
    } catch (...) {
        reportPluginBoundaryFailure("F4SEPlugin_Load", nullptr);
        return false;
    }
}
