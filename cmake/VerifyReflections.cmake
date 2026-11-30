function(effects_10_5_verify_reflections
    preset_source preset_header executor_source executor_header
    helper_shaders profile_source control_source control_header
    profile_contract_test default_ini native_sslr_raytrace
    native_sslr_world_radiance native_sslr_runtime native_visual_control)
  foreach(required_file IN ITEMS
      "${preset_source}"
      "${preset_header}"
      "${executor_source}"
      "${executor_header}"
      "${helper_shaders}"
      "${profile_source}"
      "${control_source}"
      "${control_header}"
      "${profile_contract_test}"
      "${default_ini}"
      "${native_sslr_raytrace}"
      "${native_sslr_world_radiance}"
      "${native_sslr_runtime}"
      "${native_visual_control}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Stereo-reflection contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${preset_source}" preset_text)
  file(READ "${preset_header}" preset_header_text)
  foreach(required_text IN ITEMS
      "EnableReflections"
      "EnablePuddleReflections"
      "REFLECTIONS"
      "ReflectionPreset::sampleCount()"
      "ReflectionPreset::refinementCount()")
    string(FIND "${preset_text}\n${preset_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Typed reflection preset regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${helper_shaders}" shader_text)
  foreach(required_text IN ITEMS
      "kReflectionTracePixelShaderSource"
      "kReflectionCompositePixelShaderSource"
      "column_major float4x4 Composite"
      "column_major float4x4 InverseComposite"
      "float4 TraceSize"
      "const float2 packedUv = float2((uv.x + (float)eye) * 0.5, uv.y)"
      "Texture2D<float4> PackedNormalAtlas"
      "material.z * material.z * 50.0"
      "reflectionMask * smoothness * smoothness"
      "step < 32u && step < maximumSteps"
      "reconstructAtDepth(uv, 0.0, nearPosition)"
      "const float puddleWeight = smoothstep(0.45, 0.85, normal.z)"
      "separation <= thickness"
      "const float hitFacing = saturate"
      "centerReflectionMask * centerSmoothness * centerSmoothness"
      "abs(sampleRoughness - centerRoughness) * 16.0"
      "centerMaterialResponse))"
      "accumulatedConfidence / eligibleWeight")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo-reflection shader regression: '${required_text}' is absent")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "(Flags.w & 4u) != 0u"
      "const float2 lensPosition = abs(uv * 2.0 - 1.0)"
      "smoothstep(0.55, 1.05, superellipse)"
      "const uint minimumSteps = max(4u"
      "const uint minimumRefinementSteps = 2u")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Foveated reflection shader regression: '${required_text}' is absent")
    endif()
  endforeach()

  foreach(forbidden_text IN ITEMS
      "lerp(0.3, 1.0, smoothness)"
      "const float generalWeight = 1.0 - puddleWeight")
    string(FIND "${shader_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo-reflection material regression: legacy response '${forbidden_text}' remains")
    endif()
  endforeach()

  file(READ "${executor_source}" executor_text)
  file(READ "${executor_header}" executor_header_text)
  foreach(required_text IN ITEMS
      "reflectionTracePixelShader_"
      "reflectionCompositePixelShader_"
      "reflectionConstantsBuffer_"
      "graph_.reflections.trace"
      "graph_.reflections.composite"
      "textureViewMatchesSource(options.dflight->packedNormal.Get())"
      "textureViewMatchesSource(options.dflight->material.Get())"
      "executeReflectionEye("
      "execution.reflectionsExecuted = reflectionActive"
      "enablePuddleReflections")
    string(FIND "${executor_text}\n${executor_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo-reflection executor regression: '${required_text}' is absent")
    endif()
  endforeach()
  string(FIND "${executor_text}" "enableFoveatedReflections ? 4U : 0U"
    foveated_flag_at)
  if(foveated_flag_at EQUAL -1)
    message(FATAL_ERROR
      "Foveated reflection executor flag regression is absent")
  endif()

  file(READ "${profile_source}" profile_text)
  foreach(required_text IN ITEMS
      "reflectionRequested"
      ".enableReflections = controls.reflectionsEnabled"
      ".enablePuddleReflections ="
      ".enableFoveatedReflections ="
      "reflectionFrames_.fetch_add"
      "reflectionBypasses_.fetch_add"
      "reflectionFailures_.fetch_add")
    string(FIND "${profile_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo-reflection runtime regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${control_source}" control_text)
  file(READ "${control_header}" control_header_text)
  foreach(required_text IN ITEMS
      "reflectionsEnabled_.exchange"
      "puddleReflectionsEnabled_.exchange"
      "reflectionsEnabled()"
      "puddleReflectionsEnabled()")
    string(FIND "${control_text}\n${control_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Independent reflection hot-control regression: '${required_text}' is absent")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "EnableFoveatedReflections"
      "foveatedReflectionsEnabled_.exchange"
      "foveatedReflectionsEnabled()")
    string(FIND "${control_text}\n${control_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Foveated reflection hot-control regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${profile_contract_test}" test_text)
  foreach(required_text IN ITEMS
      "kReflectionTracePixelShaderSource"
      "kReflectionCompositePixelShaderSource"
      "reflectionExecution.drawSubmissions == 26"
      "reflectionExecution.expectedDrawSubmissions == 26"
      "Stereo reflection WARP transaction is incomplete")
    string(FIND "${test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo-reflection WARP regression coverage is absent: '${required_text}'")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "foveatedReflectionOptions.enableFoveatedReflections = true"
      "foveatedReflectionExecution.reflectionsExecuted")
    string(FIND "${test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Foveated reflection WARP coverage is absent: '${required_text}'")
    endif()
  endforeach()

  file(READ "${default_ini}" ini_text)
  foreach(required_text IN ITEMS
      "EnableReflections=true"
      "EnablePuddleReflections=true")
    string(FIND "${ini_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Reflection default-control regression: '${required_text}' is absent")
    endif()
  endforeach()
  string(FIND "${ini_text}" "EnableFoveatedReflections=false"
    foveated_default_at)
  if(foveated_default_at EQUAL -1)
    message(FATAL_ERROR
      "Foveated reflections must remain opt-in by default")
  endif()

  file(READ "${native_sslr_raytrace}" native_sslr_raytrace_text)
  foreach(required_text IN ITEMS
      "float4 CameraData[85]"
      "CameraData[80u + (rightEye ? 1u : 0u)]"
      "receiverWorldPosition("
      "correctHistoryDirection("
      "persistentMidpointOrigin(")
    string(FIND "${native_sslr_raytrace_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stable native SSR coordinate regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${native_sslr_world_radiance}" world_radiance_text)
  foreach(required_text IN ITEMS
      "float4 Scene[85]"
      "Scene[80u + eye]"
      "persistentEyeOrigin("
      "persistentMidpointOrigin(")
    string(FIND "${world_radiance_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Persistent cubemap-history coordinate regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${native_sslr_runtime}" native_sslr_runtime_text)
  foreach(required_text IN ITEMS
      "stableScreenSpaceReflectionsEnabled()"
      "surfaceAnchoredCubemapsEnabled()"
      "SslrShaderKind::kReflectionCompositePixel")
    string(FIND "${native_sslr_runtime_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Independent native reflection selection regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${native_visual_control}" native_visual_control_text)
  foreach(required_text IN ITEMS
      "tasks->AddTask"
      "applyScreenSpacePolicyOnMainThread"
      "effect + 0x120U"
      "refreshNativeShaderProperties()"
      "kNativeScreenSpaceMaterialPipelinePolicyBit")
    string(FIND "${native_visual_control_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Native SSR/material-policy coordination regression: '${required_text}' is absent")
    endif()
  endforeach()
endfunction()

if(DEFINED EFFECTS11_PRESET_SOURCE AND DEFINED
    PROFILE_CONTRACT_TEST_SOURCE AND DEFINED NATIVE_SSLR_RAYTRACE_SOURCE)
  effects_10_5_verify_reflections(
    "${EFFECTS11_PRESET_SOURCE}"
    "${EFFECTS11_PRESET_HEADER}"
    "${EFFECTS_EXECUTOR_SOURCE}"
    "${EFFECTS_EXECUTOR_HEADER}"
    "${EFFECTS_HELPER_SHADERS_HEADER}"
    "${PROFILE_RUNTIME_SOURCE}"
    "${RUNTIME_CONTROL_SOURCE}"
    "${RUNTIME_CONTROL_HEADER}"
    "${PROFILE_CONTRACT_TEST_SOURCE}"
    "${RUNTIME_CONTROL_DEFAULT_INI}"
    "${NATIVE_SSLR_RAYTRACE_SOURCE}"
    "${NATIVE_SSLR_WORLD_RADIANCE_SOURCE}"
    "${NATIVE_SSLR_RUNTIME_SOURCE}"
    "${NATIVE_VISUAL_CONTROL_SOURCE}")
endif()
