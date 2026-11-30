function(effects_10_5_verify_contact_shadows
    light_source light_header stereo_source stereo_header preset_source
    preset_header executor_source executor_header shader_header
    profile_source control_source control_header test_source)
  foreach(required_file IN ITEMS
      "${light_source}" "${light_header}" "${stereo_source}"
      "${stereo_header}" "${preset_source}" "${preset_header}"
      "${executor_source}" "${executor_header}" "${shader_header}"
      "${profile_source}" "${control_source}" "${control_header}"
      "${test_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Contact-shadow contract source is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${light_source}" light_text)
  foreach(required_text IN ITEMS
      "kShadowManagerPointerRva = 0x6879520"
      "kManagerSelectionIdentityRva = 0x284412A"
      "kShadowRendererOffset = 0x248"
      "kCascadeDirectionIdentityRva = 0x290DD97"
      "std::array<std::uint8_t, 53>"
      "kLightPointerOffset = 0xB8"
      "kCascadeDirectionOffset = 0x70"
      "kDirectionWitnessIdentityRva = 0x27EDB79"
      "std::array<std::uint8_t, 38>"
      "kDirectionOwnerOffset = 0x238"
      "kNiDirectionOffset = 0x1B0"
      "GetModuleHandleW(nullptr)"
      "ReadProcessMemory"
      "matchesBytes("
      "managerIdentityMatches"
      "cascadeIdentityMatches"
      "directionIdentityMatches"
      "std::fabs(agreement) < kMinimumCascadeAgreement"
      "-niDirection[0]"
      "DirectionalLightCaptureStage::kReady")
    string(FIND "${light_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "FO4VR directional-light regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${stereo_source}" stereo_text)
  file(READ "${stereo_header}" stereo_header_text)
  foreach(required_text IN ITEMS
      "std::array<std::array<float, 16>, 2> composite"
      "result.composite[0]"
      "result.composite[1]")
    string(FIND "${stereo_text}\n${stereo_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo projection preservation regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${preset_source}" preset_text)
  file(READ "${preset_header}" preset_header_text)
  foreach(required_text IN ITEMS
      "DetailedShadowPreset"
      "EnableDetailedShadow"
      "DetailedShadowFirstPersonModels"
      "DetailedShadowQuality"
      "quality < -2"
      "quality > 2"
      "DetailedShadowPreset::sampleCount"
      "DetailedShadowPreset::resolutionScale")
    string(FIND "${preset_text}\n${preset_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Typed detailed-shadow preset regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${executor_source}" executor_text)
  file(READ "${executor_header}" executor_header_text)
  foreach(required_text IN ITEMS
      "contactShadowRequested"
      "depthResource->epoch == options.camera->epoch"
      "depthResource->epoch == options.directionalLight->epoch"
      "graph_.contactShadows.visibility"
      "graph_.depthInputs[eyeIndex]"
      "enableStereoReuse && eyeIndex == 1"
      "graph_.lightingComposite"
      "DXGI_FORMAT_R16_FLOAT"
      "executeContactShadowEye("
      "camera.composite[eyeIndex]"
      "camera.inverseComposite[eyeIndex]"
      "directionalLight.surfaceToLight"
      "contactShadowEvaluatePixelShader_"
      "lightingCompositePixelShader_"
      "execution.detailedShadowsExecuted = contactShadowActive")
    string(FIND "${executor_text}\n${executor_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo contact-shadow executor regression: '${required_text}' is absent")
    endif()
  endforeach()
  string(FIND "${executor_text}"
    "executeContactShadowEye(" contact_at)
  string(FIND "${executor_text}"
    "auto& main = slot(profile::EffectSlot::kEffect);" main_at)
  if(contact_at EQUAL -1 OR main_at EQUAL -1 OR main_at LESS contact_at)
    message(FATAL_ERROR
      "Contact shadows must compose in HDR before the public main grading stage")
  endif()

  file(READ "${shader_header}" shader_text)
  foreach(required_text IN ITEMS
      "kContactShadowEvaluatePixelShaderSource"
      "kLightingCompositePixelShaderSource"
      "column_major float4x4 ContactComposite"
      "column_major float4x4 ContactInverseComposite"
      "Texture2D<float> SceneDepth : register(t0)"
      "const uint sampleCount = clamp(Flags.x, 8u, 32u)"
      "const float depthDelta = rayDepth - submittedDepth"
      "const float separation = length(submittedPosition - rayPosition)"
      "edgeDistancePixels"
      "relativeDepth * 128.0")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Contact-shadow shader regression: '${required_text}' is absent")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "Texture2D<float> LeftVisibility : register(t1)"
      "Texture2D<float> LeftSceneDepth : register(t2)"
      "contactStereoSurfaceMatches("
      "contactStereoRayWitnessMatches("
      "witness < 4u && matchingRay"
      "return LeftVisibility.SampleLevel(PointClamp, leftUv, 0.0)")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo contact-shadow reuse regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${profile_source}" profile_text)
  foreach(required_text IN ITEMS
      "initializeDirectionalLightReader()"
      "captureDirectionalLightSnapshot(capturedDepth.epoch)"
      ".directionalLight = contactShadowRequested ?"
      ".enableDetailedShadows = controls.detailedShadowsEnabled"
      "contactShadowFrames_.fetch_add"
      "contactShadowBypasses_.fetch_add"
      "contactShadowFailures_.fetch_add"
      "no verified first-person stencil contract")
    string(FIND "${profile_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Contact-shadow frame ownership regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${control_source}" control_text)
  file(READ "${control_header}" control_header_text)
  foreach(required_text IN ITEMS
      "EnableDetailedShadows"
      "detailedShadowsEnabled_.exchange"
      "EnableStereoContactShadowReuse"
      "stereoContactShadowReuseEnabled_.exchange"
      "detailedShadowsEnabled()")
    string(FIND "${control_text}\n${control_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Independent contact-shadow hot control regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${test_source}" test_text)
  foreach(required_text IN ITEMS
      "kContactShadowEvaluatePixelShaderSource"
      "kLightingCompositePixelShaderSource"
      "DirectionalLightSnapshot directionalLight"
      "contactShadowExecution.drawSubmissions == 26"
      "contactShadowExecution.expectedDrawSubmissions == 26"
      "Flat synthetic depth was not neutral through contact shadows"
      "Synthetic directional occluder did not produce a bounded left-eye contact shadow")
    string(FIND "${test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Contact-shadow WARP regression coverage is absent: '${required_text}'")
    endif()
  endforeach()
endfunction()

if(DEFINED DIRECTIONAL_LIGHT_SOURCE)
  effects_10_5_verify_contact_shadows(
    "${DIRECTIONAL_LIGHT_SOURCE}" "${DIRECTIONAL_LIGHT_HEADER}"
    "${STEREO_CAMERA_SOURCE}" "${STEREO_CAMERA_HEADER}"
    "${EFFECTS11_PRESET_SOURCE}" "${EFFECTS11_PRESET_HEADER}"
    "${EFFECTS_EXECUTOR_SOURCE}" "${EFFECTS_EXECUTOR_HEADER}"
    "${EFFECTS_HELPER_SHADERS_HEADER}" "${PROFILE_RUNTIME_SOURCE}"
    "${RUNTIME_CONTROL_SOURCE}" "${RUNTIME_CONTROL_HEADER}"
    "${PROFILE_CONTRACT_TEST_SOURCE}")
endif()
