function(effects_10_5_verify_runtime_control
    control_source control_header model_header profile_source plugin_source
    default_ini build_source)
  foreach(required_file IN ITEMS
      "${control_source}"
      "${control_header}"
      "${model_header}"
      "${profile_source}"
      "${plugin_source}"
      "${default_ini}"
      "${build_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Runtime-control contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${control_source}" control_text)
  file(READ "${control_header}" control_header_text)
  file(READ "${model_header}" model_text)
  foreach(required_text IN ITEMS
      "effects_10.5.ini"
      "SHGetKnownFolderPath"
      "FOLDERID_Documents"
      "L\"My Games\""
      "L\"Fallout4VR\""
      "L\"effects_10.5.ini\""
      "kRuntimeControlPollInterval"
      "std::chrono::milliseconds(250)"
      "last_write_time"
      "[General] EnableEffects"
      "[General] EnableSSAO"
      "[General] EnableDetailedShadows"
      "[General] EnableSkylighting"
      "[General] EnableComplexParallax"
      "[General] EnableReflections"
      "[General] EnablePuddleReflections"
      "EnableStableScreenSpaceReflections"
      "EnableSurfaceAnchoredCubemaps"
      "EnableWaterWorldReflections"
      "[Performance] EnableStereoSSAOReuse"
      "[Performance] EnableStereoContactShadowReuse"
      "[Performance] EnableStereoSkylightingReuse"
      "[Performance] EnableFoveatedReflections"
      "effectsEnabled_.exchange"
      "ssaoEnabled_.exchange"
      "detailedShadowsEnabled_.exchange"
      "skylightingEnabled_.exchange"
      "complexParallaxEnabled_.exchange"
      "reflectionsEnabled_.exchange"
      "puddleReflectionsEnabled_.exchange"
      "stableScreenSpaceReflectionsEnabled_.exchange"
      "surfaceAnchoredCubemapsEnabled_.exchange"
      "EnableNativeScreenSpaceMaterialPipeline"
      "nativeScreenSpaceMaterialPipelineEnabled_.exchange"
      "waterWorldReflectionsEnabled_.exchange"
      "stereoSsaoReuseEnabled_.exchange"
      "stereoContactShadowReuseEnabled_.exchange"
      "stereoSkylightingReuseEnabled_.exchange"
      "foveatedReflectionsEnabled_.exchange"
      "std::jthread"
      "the last valid feature and reflection-control values remain active")
    string(FIND "${control_text}\n${control_header_text}\n${model_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Runtime-control regression: '${required_text}' is absent")
    endif()
  endforeach()
  foreach(forbidden_text IN ITEMS
      "GetModuleFileNameW"
      "GetModuleHandleExW")
    string(FIND "${control_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Runtime-control path regression: '${forbidden_text}' must not resolve the active INI")
    endif()
  endforeach()

  file(READ "${profile_source}" profile_text)
  string(FIND "${profile_text}" "void ProfileRuntime::observeFrame(" observe_at)
  if(observe_at EQUAL -1)
    message(FATAL_ERROR
      "Runtime-control regression: observeFrame is absent")
  endif()
  string(SUBSTRING "${profile_text}" ${observe_at} -1 observe_text)
  string(FIND "${observe_text}"
    "RuntimeControl::get().snapshot()" enabled_at)
  string(FIND "${observe_text}"
    "RenderTargetProbe::get().acquireTargetResources" resource_at)
  if(enabled_at EQUAL -1 OR resource_at EQUAL -1 OR
      resource_at LESS enabled_at)
    message(FATAL_ERROR
      "Runtime-control regression: the hot-path switch must bypass before resource acquisition")
  endif()

  file(READ "${plugin_source}" plugin_text)
  string(FIND "${plugin_text}" "F4SE::Init(a_f4se, false)" init_at)
  string(FIND "${plugin_text}" "RuntimeControl::get().start()" start_at)
  string(FIND "${plugin_text}"
    "SceneDepthProvider::get().install()" hook_at)
  if(init_at EQUAL -1 OR start_at EQUAL -1 OR hook_at EQUAL -1 OR
      start_at LESS init_at OR hook_at LESS start_at)
    message(FATAL_ERROR
      "Runtime-control regression: monitoring must start after F4SE initialization and before hook installation")
  endif()

  file(READ "${default_ini}" ini_text)
  foreach(required_text IN ITEMS
      "[Performance]"
      "EnableStereoSSAOReuse=true"
      "EnableStereoContactShadowReuse=true"
      "EnableStereoSkylightingReuse=true"
      "EnableFoveatedReflections=false"
      "[Reflections]"
      "EnableStableScreenSpaceReflections=true"
      "EnableSurfaceAnchoredCubemaps=true"
      "EnableWaterWorldReflections=false")
    string(FIND "${ini_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Runtime-control performance default regression: '${required_text}' is absent")
    endif()
  endforeach()
  if(NOT ini_text MATCHES
      "\\[General\\][\r\n]+EnableEffects=true[\r\n]+EnableSSAO=true[\r\n]+EnableDetailedShadows=true[\r\n]+EnableSkylighting=true[\r\n]+EnableComplexParallax=true[\r\n]+EnableReflections=true[\r\n]+EnablePuddleReflections=true")
    message(FATAL_ERROR
      "Runtime-control default INI must enable effects")
  endif()
  string(FIND "${ini_text}" "[Preset]" preset_section_at)
  if(NOT preset_section_at EQUAL -1)
    message(FATAL_ERROR
      "Runtime-control default INI must not select an ENB preset path")
  endif()

  file(READ "${build_source}" build_text)
  foreach(required_text IN ITEMS "ensureDefaultControlFile" "Mods_Config" "std::ios::noreplace")
    string(FIND "${control_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR "Runtime INI creation regression: '${required_text}' is absent")
    endif()
  endforeach()
  string(FIND "${build_text}"
    "F4SE/Plugins/effects_10.5.ini" legacy_ini_at)
  if(NOT legacy_ini_at EQUAL -1)
    message(FATAL_ERROR
      "Runtime-control deployment regression: the active INI must not be staged beside the plugin")
  endif()
endfunction()

if(DEFINED RUNTIME_CONTROL_SOURCE AND DEFINED BUILD_SOURCE)
  effects_10_5_verify_runtime_control(
    "${RUNTIME_CONTROL_SOURCE}"
    "${RUNTIME_CONTROL_HEADER}"
    "${RUNTIME_CONTROL_MODEL_HEADER}"
    "${PROFILE_RUNTIME_SOURCE}"
    "${PLUGIN_SOURCE}"
    "${RUNTIME_CONTROL_DEFAULT_INI}"
    "${BUILD_SOURCE}")
endif()
