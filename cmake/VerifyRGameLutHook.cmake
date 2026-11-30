macro(effects_10_5_verify_rgame_lut_draw_order
    hook_text start_marker end_marker label)
  string(FIND "${hook_text}" "${start_marker}" draw_start_at)
  string(FIND "${hook_text}" "${end_marker}" draw_end_at)
  if(draw_start_at EQUAL -1 OR draw_end_at EQUAL -1 OR
      draw_end_at LESS draw_start_at)
    message(FATAL_ERROR "RGameLUT ${label} hook boundary is missing")
  endif()
  math(EXPR draw_length "${draw_end_at} - ${draw_start_at}")
  string(SUBSTRING "${hook_text}"
    ${draw_start_at} ${draw_length} draw_text)
  string(FIND "${draw_text}" "original(" native_draw_at)
  string(FIND "${draw_text}"
    "completeTargetDraw(capture)" replacement_at)
  if(native_draw_at EQUAL -1 OR replacement_at EQUAL -1 OR
      replacement_at LESS native_draw_at)
    message(FATAL_ERROR
      "RGameLUT ${label} replacement must follow the native draw")
  endif()
endmacro()

function(effects_10_5_verify_rgame_lut_hook
    hook_source model_header model_test_source runtime_source
    plugin_source dispatcher_source)
  foreach(required_file IN ITEMS
      "${hook_source}"
      "${model_header}"
      "${model_test_source}"
      "${runtime_source}"
      "${plugin_source}"
      "${dispatcher_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "RGameLUT boundary contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${model_header}" model_text)
  foreach(required_text IN ITEMS
      "kRGameLutShaderKey = 0x7F7FD19F"
      "kLegacyRGameLutShaderKey = 0x137DC1C8"
      "polynomial = 0xEDB88320"
      "std::uint32_t key = 0xFFFFFFFF"
      "isRGameLutShaderKey")
    string(FIND "${model_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "RGameLUT shader-identity regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${model_test_source}" model_test_text)
  foreach(required_text IN ITEMS
      "0x340BC6D9U"
      "0x7F7FD19FU"
      "0x137DC1C8U"
      "Unrelated shader key was accepted")
    string(FIND "${model_test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "RGameLUT shader-key test regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${hook_source}" hook_text)
  foreach(required_text IN ITEMS
      "D3D11CreateDeviceAndSwapChain"
      "kCreatePixelShaderVtableIndex = 15"
      "kPSSetShaderVtableIndex = 9"
      "kDrawIndexedVtableIndex = 12"
      "kDrawVtableIndex = 13"
      "kDrawIndexedInstancedVtableIndex = 20"
      "kDrawInstancedVtableIndex = 21"
      "addressBelongsToModule"
      "MH_ERROR_ALREADY_INITIALIZED"
      "captureMinHookPatchIdentity"
      "calculateEnbShaderKey"
      "class ShaderClassificationCache final"
      "shaderClassifications.record(*shader, classification)"
      "shaderClassifications.lookup(shader)"
      "classification.found ?"
      "classification.parallaxContract()"
      "observeShaderClassification("
      "SetPrivateData"
      "GetPrivateData"
      "PSGetShaderResources(0, 1"
      "OMGetRenderTargets(1"
      "insideRGameLutReplacement"
      "rGameLutDrawPending.exchange("
      "beginTargetDraw("
      "completeTargetDraw("
      "hookDrawIndexed("
      "hookDraw("
      "hookDrawIndexedInstanced("
      "hookDrawInstanced("
      "ProfileRuntime::get().replaceColorFilter"
      "ColorFilterReplacementResult::kBypassed"
      "ColorFilterReplacementResult::kReplaced"
      "ColorFilterReplacementResult::kFallback")
    string(FIND "${hook_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "RGameLUT D3D11 boundary regression: '${required_text}' is absent")
    endif()
  endforeach()
  string(FIND "${hook_text}" "MH_Uninitialize" uninitialize_at)
  if(NOT uninitialize_at EQUAL -1)
    message(FATAL_ERROR
      "RGameLUT must not uninitialize the process-shared MinHook runtime")
  endif()

  effects_10_5_verify_rgame_lut_draw_order(
    "${hook_text}"
    "void STDMETHODCALLTYPE hookDrawIndexed("
    "void STDMETHODCALLTYPE hookDraw("
    "DrawIndexed")
  effects_10_5_verify_rgame_lut_draw_order(
    "${hook_text}"
    "void STDMETHODCALLTYPE hookDraw("
    "void STDMETHODCALLTYPE hookDrawIndexedInstanced("
    "Draw")
  effects_10_5_verify_rgame_lut_draw_order(
    "${hook_text}"
    "void STDMETHODCALLTYPE hookDrawIndexedInstanced("
    "void STDMETHODCALLTYPE hookDrawInstanced("
    "DrawIndexedInstanced")
  effects_10_5_verify_rgame_lut_draw_order(
    "${hook_text}"
    "void STDMETHODCALLTYPE hookDrawInstanced("
    "[[nodiscard]] bool disableHook("
    "DrawInstanced")

  file(READ "${runtime_source}" runtime_text)
  foreach(required_text IN ITEMS
      "ColorFilterReplacementResult ProfileRuntime::replaceColorFilter"
      "preset_.hostPolicy.useOriginalColorFilter"
      "RuntimeControl::get().effectsEnabled()"
      "ColorFilterReplacementResult::kBypassed"
      "ColorFilterReplacementResult::kReplaced"
      "ColorFilterReplacementResult::kFallback"
      "executor_.executeColorFilter(")
    string(FIND "${runtime_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "RGameLUT profile integration regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${plugin_source}" plugin_text)
  string(FIND "${plugin_text}" "F4SE::Init(a_f4se, false)" f4se_init_at)
  string(FIND "${plugin_text}" "installEarlyRGameLutHook()" hook_install_at)
  string(FIND "${plugin_text}" "startCompilation()" compilation_at)
  if(f4se_init_at EQUAL -1 OR hook_install_at EQUAL -1 OR
      compilation_at EQUAL -1 OR hook_install_at LESS f4se_init_at OR
      compilation_at LESS hook_install_at)
    message(FATAL_ERROR
      "RGameLUT D3D11 import hook must install immediately after F4SE initialization")
  endif()

  file(READ "${dispatcher_source}" dispatcher_text)
  foreach(forbidden_text IN ITEMS
      "EffectKind::kColorFilter"
      "ProfileRuntime::get().replaceColorFilter")
    string(FIND "${dispatcher_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Superseded registry-entry color-filter path remains: '${forbidden_text}'")
    endif()
  endforeach()
endfunction()

if(DEFINED RGAME_LUT_HOOK_SOURCE)
  effects_10_5_verify_rgame_lut_hook(
    "${RGAME_LUT_HOOK_SOURCE}"
    "${RGAME_LUT_MODEL_HEADER}"
    "${RGAME_LUT_MODEL_TEST_SOURCE}"
    "${PROFILE_RUNTIME_SOURCE}"
    "${PLUGIN_SOURCE}"
    "${DISPATCHER_HOOK_SOURCE}")
endif()
