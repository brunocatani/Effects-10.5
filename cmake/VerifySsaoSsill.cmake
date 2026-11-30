function(effects_10_5_verify_ssao_ssill
    stereo_source stereo_header preset_source preset_header executor_source
    executor_header shader_header profile_source control_source test_source)
  foreach(required_file IN ITEMS
      "${stereo_source}" "${stereo_header}" "${preset_source}"
      "${preset_header}" "${executor_source}" "${executor_header}"
      "${shader_header}" "${profile_source}" "${control_source}"
      "${test_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR "SSAO/SSIL contract source is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${stereo_source}" stereo_text)
  foreach(required_text IN ITEMS
      "kRuntimeRootPointerRva = 0x6235AC8"
      "kUploadIdentityRva = 0x1D939AF"
      "kPrimaryInverseIdentityRva = 0x1D93C65"
      "kFirstOriginOffset = 0x2590"
      "kRecordsPointerOffset = 0x25D0"
      "kRecordStride = 0x210"
      "kCompositeOffset = 0xD0"
      "GetModuleHandleW(nullptr)"
      "ReadProcessMemory"
      "matchesBytes(moduleBase + kUploadIdentityRva"
      "DirectX::XMMatrixInverse"
      "result.stage = StereoCameraCaptureStage::kReady")
    string(FIND "${stereo_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "FO4VR stereo reconstruction regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${preset_source}" preset_text)
  file(READ "${preset_header}" preset_header_text)
  foreach(required_text IN ITEMS
      "SsaoSsillPreset"
      "EnableSSAO"
      "UseSelfIntersecting"
      "UseIndirectLighting"
      "UseComplexAmbientOcclusion"
      "EnableComplexFilter"
      "FilterBluriness"
      "ResolutionScale"
      "SourceTexturesScale"
      "SamplingQuality"
      "SamplingRange"
      "AOIntensityInterior"
      "AOAmountInterior"
      "ILAmountInterior"
      "AOMixingTypeInterior"
      "sourceTexturesScale = std::min")
    string(FIND "${preset_text}\n${preset_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Typed SSAO preset regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${executor_source}" executor_text)
  file(READ "${executor_header}" executor_header_text)
  file(READ "${shader_header}" shader_text)
  foreach(required_text IN ITEMS
      "depthResource->epoch != options.camera->epoch"
      "executeSsaoSsillEye("
      "graph_.ssao.sourceColor"
      "ssaoPreset_.useIndirectLighting ?"
      "graph_.ssao.normalDepth"
      "graph_.ssao.occlusion"
      "graph_.depthInputs[eyeIndex]"
      "enableStereoReuse && eyeIndex == 1"
      "graph_.ssao.fullFilter"
      "graph_.lightingComposite"
      "ssaoNormalDepthPixelShader_"
      "ssaoEvaluatePixelShader_"
      "ssaoFilterPixelShader_"
      "lightingCompositePixelShader_"
      "scheduleSsaoSignalProbe(eyeIndex, filterOutputIndex)"
      "D3D11_ASYNC_GETDATA_DONOTFLUSH"
      "readSsaoSignalProbe("
      "aoSignal = graph_.ssao.fullFilter[filterOutputIndex].srv.Get()"
      "ssaoSignalProbe_.state == SsaoSignalProbeState::kReady"
      "finalFilterInComposite = true"
      "execution.ssaoExecuted = ssaoActive")
    string(FIND "${executor_text}\n${executor_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo SSAO executor regression: '${required_text}' is absent")
    endif()
  endforeach()
  string(FIND "${executor_text}" "executeSsaoSsillEye(" ssao_at)
  string(FIND "${executor_text}"
    "auto& main = slot(profile::EffectSlot::kEffect);" main_at)
  if(ssao_at EQUAL -1 OR main_at EQUAL -1 OR main_at LESS ssao_at)
    message(FATAL_ERROR
      "SSAO/SSIL must compose in HDR before the public main grading stage")
  endif()
  foreach(required_text IN ITEMS
      "depth >= 0.999999"
      "InverseComposite"
      "worldPerPixel * radiusPixels * 2.0"
      "stablePixelRotation"
      "uint horizonMask = 0u"
      "float sideOcclusion[2]"
      "const float thicknessConfidence = smoothstep"
      "const float sampleAngularThickness = atan2"
      "const float horizonBias = Pi * (1.0 / 128.0)"
      "(uint)ceil(horizonFraction * 16.0)"
      "const float weightedNewCoverage"
      "countbits(sideMasks[0]) + countbits(sideMasks[1])"
      "normalizedOcclusion"
      "1.0 - pow(1.0 - normalizedOcclusion, 1.75)"
      "const float occlusionScale = complexAo ? 1.0 : 0.8"
      "min(centerDistance, sampleDistance) * 0.01"
      "Texture2D<float4> NormalDepth : register(t2)"
      "smoothstep(0.65, 0.98, normalAgreement)"
      "kDepthExtractPixelShaderSource"
      "kSsaoNormalDepthPixelShaderSource"
      "kSsaoEvaluatePixelShaderSource"
      "kSsaoFilterPixelShaderSource"
      "kLightingCompositePixelShaderSource"
      "Texture2D<float4> SsaoNormalDepth : register(t5)"
      "ssaoFinalVerticalFilter("
      "quantizeHalf(ssaoFinalVerticalFilter(uv))"
      "scene = quantizeHalf")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "SSAO shader contract regression: '${required_text}' is absent")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "Texture2D<float4> LeftAoIl : register(t3)"
      "Texture2D<float> LeftSceneDepth : register(t4)"
      "stereoSurfaceMatches("
      "StereoWitnessOffsets[8]"
      "reconstruct(witnessUv, witnessPosition)"
      "length(submittedLeftPosition - rightPosition)"
      "return LeftAoIl.SampleLevel(PointClamp, leftUv, 0.0)")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo SSAO reuse regression: '${required_text}' is absent")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "EFFECTS_10_5_SSAO_SAMPLE_BUDGET"
      "EFFECTS_10_5_SSAO_SELF_INTERSECTING"
      "EFFECTS_10_5_SSAO_INDIRECT"
      "EFFECTS_10_5_SSAO_COMPLEX")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Preset-specialized SSAO shader regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${profile_source}" profile_text)
  foreach(required_text IN ITEMS
      "captureStereoCameraSnapshot(capturedDepth.epoch)"
      "const std::array<D3D_SHADER_MACRO, 5> helperMacros"
      "helperMacros.data()"
      "executor_.requiresDepth("
      "const auto ssaoRequested ="
      ".camera = ssaoRequested || contactShadowRequested ||"
      ".enableSsao = controls.ssaoEnabled"
      "publishSsaoSignalProbe(execution.ssaoSignalProbe)"
      "SSAO signal classification:"
      "ssaoFrames_.fetch_add"
      "ssaoFailures_.fetch_add")
    string(FIND "${profile_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "SSAO frame-ownership regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${control_source}" control_text)
  string(FIND "${control_text}" "EnableSSAO" control_at)
  string(FIND "${control_text}" "EnableStereoSSAOReuse" reuse_control_at)
  if(control_at EQUAL -1 OR reuse_control_at EQUAL -1)
    message(FATAL_ERROR "Independent SSAO hot A/B control is absent")
  endif()

  file(READ "${test_source}" test_text)
  foreach(required_text IN ITEMS
      "missingCamera"
      "failedStage == 321"
      "ssaoExecution.drawSubmissions == 35"
      "ssaoExecution.copySubmissions == 2"
      "ssaoExecution.directAtlasCommit"
      "kSsaoSignalProbeMaxPolls"
      "ssaoSignalCapture.succeeded()"
      "Fused SSAO final filter diverged from the materialized fp16 path"
      "Discontinuous synthetic depth did not produce visible contact occlusion"
      "Flat synthetic depth was not neutral")
    string(FIND "${test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "SSAO WARP regression coverage is absent: '${required_text}'")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "aoOnlyPreset.ssaoSsill.useIndirectLighting = false"
      "aoOnlyExecution.drawSubmissions == 33")
    string(FIND "${test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "AO-only execution regression coverage is absent: '${required_text}'")
    endif()
  endforeach()
endfunction()

if(DEFINED STEREO_CAMERA_SOURCE)
  effects_10_5_verify_ssao_ssill(
    "${STEREO_CAMERA_SOURCE}" "${STEREO_CAMERA_HEADER}"
    "${EFFECTS11_PRESET_SOURCE}" "${EFFECTS11_PRESET_HEADER}"
    "${EFFECTS_EXECUTOR_SOURCE}" "${EFFECTS_EXECUTOR_HEADER}"
    "${EFFECTS_HELPER_SHADERS_HEADER}" "${PROFILE_RUNTIME_SOURCE}"
    "${RUNTIME_CONTROL_SOURCE}" "${PROFILE_CONTRACT_TEST_SOURCE}")
endif()
