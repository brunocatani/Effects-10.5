function(effects_10_5_verify_skylighting
    capture_source capture_header hook_source preset_source preset_header
    executor_source executor_header shader_header profile_source
    control_source control_header test_source)
  foreach(required_file IN ITEMS
      "${capture_source}" "${capture_header}" "${hook_source}"
      "${preset_source}" "${preset_header}" "${executor_source}"
      "${executor_header}" "${shader_header}" "${profile_source}"
      "${control_source}" "${control_header}" "${test_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Skylighting contract source is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${capture_source}" capture_text)
  file(READ "${capture_header}" capture_header_text)
  foreach(required_text IN ITEMS
      "kVerifiedDFLightPacketIdentities"
      "std::array<DxbcIdentity, 31>"
      "static_assert(kVerifiedDFLightPacketIdentities.size() == 31)"
      "DxbcIdentity{ 26152, 0x0C11A5D287072812ULL, 0x4846C85137430F82ULL }"
      "DxbcIdentity{ 13136, 0xF44BB149E2D75300ULL, 0xDC35C7AC9074E50CULL }"
      "DxbcIdentity{ 26860, 0x57169399F02E45A4ULL, 0xCA4BF938A7AA112BULL }"
      "DxbcIdentity{ 8832, 0xB7153000BF1F11FFULL, 0x5CAA14DF35378A08ULL }"
      "for (const auto& identity : kVerifiedDFLightPacketIdentities)"
      "kGBufferFirstSlot = 0"
      "kCapturedResourceCount = 6"
      "kShadowSamplerSlot = 5"
      "kDFLightConstantBufferSlot = 2"
      "kStereoConstantBufferSlot = 8"
      "kCameraConstantBufferSlot = 12"
      "PSGetShaderResources("
      "PSGetSamplers(kShadowSamplerSlot"
      "PSGetConstantBuffers("
      "description.Width == 8192"
      "description.Height == 8192"
      "description.ArraySize == 4"
      "46U * 16U"
      "51U * 16U"
      "description.ByteWidth >= minimumBytes"
      "(description.ByteWidth % 16U) == 0"
      "D3D11_DECODE_IS_COMPARISON_FILTER"
      "Rejected verified FO4VR DFLight skylighting packet"
      "DFLightCaptureStage::kReady")
    string(FIND "${capture_text}\n${capture_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Exact DFLight capture regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${hook_source}" hook_text)
  foreach(required_text IN ITEMS
      "DFLightCapture::get().observeShaderCreated"
      "DFLightCapture::get().observeShaderBound"
      "DFLightCapture::get().captureBoundState")
    string(FIND "${hook_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "DFLight render-hook observation regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${preset_source}" preset_text)
  file(READ "${preset_header}" preset_header_text)
  foreach(required_text IN ITEMS
      "SkylightingPreset"
      "EnableSkylighting"
      "EnableSkyAmbientCalculation")
    string(FIND "${preset_text}\n${preset_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Typed skylighting preset regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${executor_source}" executor_text)
  file(READ "${executor_header}" executor_header_text)
  foreach(required_text IN ITEMS
      "skylightingRequested"
      "depthResource->epoch == options.camera->epoch"
      "options.dflight->accepted()"
      "graph_.skylighting.visibility"
      "std::array<Texture, 3> visibility"
      "graph_.lightingComposite"
      "DXGI_FORMAT_R16_FLOAT"
      "executeSkylightingEye("
      "enableStereoSkylightingReuse"
      "drawSkylightingPass("
      "dflight.shadowArray.Get()"
      "dflight.dflightConstants.Get()"
      "dflight.stereoConstants.Get()"
      "dflight.cameraConstants.Get()"
      "SkylightingPassBindings::kShadowProjection"
      "executeLightingCompositeEye("
      "usesShadowProjection ? dflight.shadowSampler.Get()"
      "execution.skylightingExecuted = skylightingActive")
    string(FIND "${executor_text}\n${executor_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo skylighting executor regression: '${required_text}' is absent")
    endif()
  endforeach()
  string(FIND "${executor_text}" "executeSkylightingEye(" skylight_at)
  string(FIND "${executor_text}"
    "auto& main = slot(profile::EffectSlot::kEffect);" main_at)
  if(skylight_at EQUAL -1 OR main_at EQUAL -1 OR main_at LESS skylight_at)
    message(FATAL_ERROR
      "Skylighting must replace ambient light in HDR before public grading")
  endif()

  file(READ "${shader_header}" shader_text)
  foreach(required_text IN ITEMS
      "kSkylightingEvaluatePixelShaderSource"
      "kSkylightingBlurPixelShaderSource"
      "kLightingCompositePixelShaderSource"
      "cbuffer NativeDFLight : register(b2)"
      "cbuffer NativeStereo : register(b8)"
      "cbuffer NativeCamera : register(b12)"
      "Texture2DArray<float> DirectionalShadow"
      "Texture2D<float> LeftVisibility"
      "Texture2D<float> LeftSceneDepth"
      "stereoSurfaceMatches("
      "rightShadow.xy - leftShadow.xy"
      "SampleCmpLevelZero"
      "static const float2 nativeShadowJitter[16]"
      "const float filterRadius = NativeLight[37].z * 3.0"
      "coordinate.xy + shadowUvOffset"
      "return visibility * 0.0625"
      "saturate(lerp(visibility, 1.0, Parameters.x))"
      "static const float2 directions[8]"
      "BlurParameters.w < 1.5 ? 4u : 8u"
      "geometricSkyWeight("
      "cross(right - center, down - center)"
      "const float ambientShare = 0.65"
      "lerp(1.0, targetScale, ambientShare)"
      "scene.rgb * hdrScale")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Skylighting shader regression: '${required_text}' is absent")
    endif()
  endforeach()
  foreach(forbidden_text IN ITEMS
      "position + float3(offset, 0.0)"
      "offsets[sampleIndex] * 170.0"
      "albedoSample.rgb * nativeAmbient"
      "const float skyWeight = saturate(normal.z"
      "dot(NativeLight[8]"
      "dot(NativeLight[9]"
      "dot(NativeLight[10]"
      "nativeAmbient"
      "estimatedAmbient"
      "removableAmbient"
      "replacementAmbient"
      "bindNativeProjection ? dflight.shadowSampler.Get()")
    string(FIND "${shader_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Skylighting must filter native shadow-map coordinates, not offset reconstructed world positions: '${forbidden_text}'")
    endif()
  endforeach()

  file(READ "${profile_source}" profile_text)
  foreach(required_text IN ITEMS
      "interpolateEffects11WeatherTimeValue("
      "\"AmbientMinLevel\""
      "\"AmbientLightingIntensity\""
      "\"SkyAmbientTopIntensity\""
      "\"SkyAmbientBottomIntensity\""
      "DFLightCapture::get().snapshot()"
      ".enableSkylighting = controls.skylightingEnabled"
      ".enableStereoSkylightingReuse ="
      "skylightingFrames_.fetch_add"
      "skylightingBypasses_.fetch_add"
      "skylightingFailures_.fetch_add")
    string(FIND "${profile_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Skylighting frame ownership regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${control_source}" control_text)
  file(READ "${control_header}" control_header_text)
  foreach(required_text IN ITEMS
      "EnableSkylighting"
      "EnableStereoSkylightingReuse"
      "skylightingEnabled_.exchange"
      "stereoSkylightingReuseEnabled_.exchange"
      "skylightingEnabled()")
    string(FIND "${control_text}\n${control_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Independent skylighting hot control regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${test_source}" test_text)
  foreach(required_text IN ITEMS
      "kSkylightingEvaluatePixelShaderSource"
      "DFLightCaptureSnapshot dflight"
      "skylightingExecution.drawSubmissions == 32"
      "skylightingExecution.expectedDrawSubmissions == 32"
      "Skylighting did not bypass safely before DFLight capture"
      "Skylighting did not bypass safely before stereo camera capture"
      "Projection-sensitive skylighting filter did not remain attached to the reconstructed surface"
      "Synthetic DFLight visibility did not replace ambient light in only the shadowed eye"
      "nativeStereoSkylightingOptions.enableStereoSkylightingReuse = false"
      "Stereo skylighting reuse diverged from native evaluation when shadow projections disagreed"
      "Hue-preserving skylighting still consumed unverified DFLight ambient rows")
    string(FIND "${test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo skylighting WARP regression coverage is absent: '${required_text}'")
    endif()
  endforeach()
endfunction()

if(DEFINED DFLIGHT_CAPTURE_SOURCE)
  effects_10_5_verify_skylighting(
    "${DFLIGHT_CAPTURE_SOURCE}" "${DFLIGHT_CAPTURE_HEADER}"
    "${RGAME_LUT_HOOK_SOURCE}" "${EFFECTS11_PRESET_SOURCE}"
    "${EFFECTS11_PRESET_HEADER}" "${EFFECTS_EXECUTOR_SOURCE}"
    "${EFFECTS_EXECUTOR_HEADER}" "${EFFECTS_HELPER_SHADERS_HEADER}"
    "${PROFILE_RUNTIME_SOURCE}" "${RUNTIME_CONTROL_SOURCE}"
    "${RUNTIME_CONTROL_HEADER}" "${PROFILE_CONTRACT_TEST_SOURCE}")
endif()
