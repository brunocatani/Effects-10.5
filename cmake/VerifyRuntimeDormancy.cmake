function(effects_10_5_verify_runtime_dormancy
    activity_source activity_header control_source dispatcher_source
    rgame_source parallax_source parallax_header test_source)
  foreach(required_file IN ITEMS
      "${activity_source}"
      "${activity_header}"
      "${control_source}"
      "${dispatcher_source}"
      "${rgame_source}"
      "${parallax_source}"
      "${parallax_header}"
      "${test_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Runtime-dormancy contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${activity_source}" activity_text)
  file(READ "${activity_header}" activity_header_text)
  foreach(required_text IN ITEMS
      "kRuntimeActivityEffects"
      "kRuntimeActivityDFLight"
      "kRuntimeActivityComplexParallax"
      "makeRuntimeActivityMask"
      "std::atomic<std::uint32_t>::is_always_lock_free"
      "alignas(64)"
      "runtimeActivityState.load(std::memory_order_acquire)"
      "current.transitions | changed"
      "consumeRuntimeActivityTransitions"
      "SceneDepthProvider::get().setCaptureRequired(false)")
    string(FIND
      "${activity_text}\n${activity_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Runtime-dormancy activity regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${control_source}" control_text)
  string(FIND "${control_text}"
    "puddleReflectionsEnabled_.exchange" controls_at)
  string(FIND "${control_text}"
    "renderer::publishRuntimeActivity(" publish_at)
  if(controls_at EQUAL -1 OR publish_at EQUAL -1 OR
      publish_at LESS controls_at)
    message(FATAL_ERROR
      "Runtime-dormancy mask must publish after one complete INI transaction")
  endif()

  file(READ "${dispatcher_source}" dispatcher_text)
  string(FIND "${dispatcher_text}"
    "runtimeActivitySnapshot().allows(" dispatcher_gate_at)
  string(FIND "${dispatcher_text}"
    "CensusRuntime::get().record" dispatcher_census_at)
  if(dispatcher_gate_at EQUAL -1 OR dispatcher_census_at EQUAL -1 OR
      dispatcher_census_at LESS dispatcher_gate_at)
    message(FATAL_ERROR
      "Disabled dispatcher calls must bypass before census and provider work")
  endif()

  file(READ "${rgame_source}" rgame_text)
  foreach(required_text IN ITEMS
      "synchronizeRuntimeActivity("
      "consumeRuntimeActivityTransitions()"
      "DFLightCapture::get().observeShaderBound(nullptr)"
      "ComplexParallaxRuntime::get().suspend("
      "activity.transitions == 0"
      "activity.allows(kRuntimeActivityDFLight)"
      "activity.allows(kRuntimeActivityComplexParallax)")
    string(FIND "${rgame_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Runtime-dormancy D3D11 regression: '${required_text}' is absent")
    endif()
  endforeach()
  string(REGEX MATCHALL
    "if \\(!activity\\.allows\\(kRuntimeActivityEffects\\)\\)"
    dormant_draw_gates "${rgame_text}")
  list(LENGTH dormant_draw_gates dormant_draw_gate_count)
  if(NOT dormant_draw_gate_count EQUAL 4)
    message(FATAL_ERROR
      "All four D3D11 draw families require a dormant direct-original gate")
  endif()

  file(READ "${parallax_source}" parallax_text)
  file(READ "${parallax_header}" parallax_header_text)
  foreach(required_text IN ITEMS
      "void ComplexParallaxRuntime::suspend("
      "replacementActuallyBound_.load"
      "setPixelShader(context, originalShader, nullptr, 0)"
      "requestedShader_.Reset()"
      "requestedContract_.store(-1"
      "void suspend(")
    string(FIND
      "${parallax_text}\n${parallax_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Runtime-dormancy parallax transition regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${test_source}" test_text)
  foreach(required_text IN ITEMS
      "The master switch did not make every render provider dormant"
      "Base Effects11 work was not isolated from optional providers"
      "Puddle reflections did not request DFLight capture"
      "The complete runtime activity mask lost a provider")
    string(FIND "${test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Runtime-dormancy deterministic coverage is absent: '${required_text}'")
    endif()
  endforeach()
endfunction()

if(DEFINED RUNTIME_ACTIVITY_SOURCE AND DEFINED RUNTIME_CONTROL_TEST_SOURCE)
  effects_10_5_verify_runtime_dormancy(
    "${RUNTIME_ACTIVITY_SOURCE}"
    "${RUNTIME_ACTIVITY_HEADER}"
    "${RUNTIME_CONTROL_SOURCE}"
    "${DISPATCHER_HOOK_SOURCE}"
    "${RGAME_LUT_HOOK_SOURCE}"
    "${COMPLEX_PARALLAX_RUNTIME_SOURCE}"
    "${COMPLEX_PARALLAX_RUNTIME_HEADER}"
    "${RUNTIME_CONTROL_TEST_SOURCE}")
endif()
