function(effects_10_5_verify_effects11_frame_bridge
    bridge_header bridge_test_source runtime_source)
  foreach(required_file IN ITEMS
      "${bridge_header}"
      "${bridge_test_source}"
      "${runtime_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Effects11 frame-global contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${bridge_header}" bridge_text)
  foreach(required_text IN ITEMS
      "buildEffects11CommonFrame"
      "kEffects11TimerPhaseMilliseconds ="
      "0x01000000ULL"
      "kEffects11TimerFramePeriod = 10000U"
      "static_cast<double>(0.95F)"
      "static_cast<double>(0.05F)"
      "kEffects11MinimumFrameSeconds = 0.0001F"
      "kEffects11MaximumFrameSeconds = 10.0F"
      "absoluteMilliseconds &"
      "frameSequence % kEffects11TimerFramePeriod"
      "previousAverageFrameSeconds * kEffects11FrameAverageHistory"
      "frameDeltaSeconds * kEffects11FrameAverageSample"
      "1.0F / clampedAverageFrameSeconds"
      "result.frame.sourceSize = screenSize"
      "result.frame.dynamicScaling"
      "result.frame.adaptiveQuality = 0.0F"
      "std::isfinite(previousAverageFrameSeconds)"
      "std::isfinite(frameDeltaSeconds)")
    string(FIND "${bridge_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects11 frame bridge regression: '${required_text}' is absent")
    endif()
  endforeach()

  foreach(forbidden_text IN ITEMS
      "ID3D11DeviceContext"
      "SetRawValue("
      "SetResource("
      "Draw("
      "Dispatch("
      "GetTickCount64(")
    string(FIND "${bridge_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects11 frame bridge must remain pure; found '${forbidden_text}'")
    endif()
  endforeach()

  file(READ "${bridge_test_source}" bridge_test_text)
  foreach(required_text IN ITEMS
      "kEffects11TimerPhaseMilliseconds + halfPhase"
      "mapped.frame.timer.x, 0.5F"
      "static_cast<float>(mapped.nextAverageFrameSeconds)"
      "mapped.frame.timer.z == 9999.0F"
      "kEffects11TimerPhaseMilliseconds * 2ULL"
      "wrapped.frame.timer.z == 0.0F"
      "SourceSize must match ScreenSize exactly"
      "DynamicScaling must describe the unscaled per-eye target")
    string(FIND "${bridge_test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects11 frame bridge test regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${runtime_source}" runtime_text)
  foreach(required_text IN ITEMS
      "buildEffects11CommonFrame"
      "sourceSizeVariables_"
      "dynamicScalingVariables_"
      "adaptiveQualityVariables_"
      "std::chrono::steady_clock::now()"
      "frameDeltaSeconds"
      "\"SourceSize\""
      "\"DynamicScaling\""
      "\"AdaptiveQuality\"")
    string(FIND "${runtime_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects11 frame-global runtime regression: '${required_text}' is absent")
    endif()
  endforeach()
endfunction()

if(DEFINED EFFECTS11_FRAME_BRIDGE_HEADER)
  effects_10_5_verify_effects11_frame_bridge(
    "${EFFECTS11_FRAME_BRIDGE_HEADER}"
    "${EFFECTS11_FRAME_BRIDGE_TEST_SOURCE}"
    "${PROFILE_RUNTIME_SOURCE}")
endif()
