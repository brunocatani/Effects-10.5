function(effects_10_5_verify_fallout_parameter_bridge bridge_header)
  if(NOT EXISTS "${bridge_header}")
    message(FATAL_ERROR
      "Fallout parameter bridge is missing: ${bridge_header}")
  endif()

  file(READ "${bridge_header}" bridge_text)
  foreach(required_text IN ITEMS
      "buildFalloutEffectFrame"
      "NativeHdrParameterField"
      "native.get(Field::k10)"
      "native.get(Field::k14)"
      "native.get(Field::k20)"
      "native.get(Field::k04)"
      "native.get(Field::k24)"
      "native.get(Field::k2C)"
      "native.get(Field::k28)"
      "native.get(Field::k34)"
      "native.get(Field::k38)"
      "native.get(Field::k30)"
      "native.get(Field::k3C)"
      "native.get(Field::k5C)"
      "native.get(Field::k60)"
      "native.get(Field::k64)"
      "native.get(Field::k58)"
      "if (native.get(Field::k58) > 0.0F)"
      "if (p04 > 1.0F)"
      "p04 = 0.02F"
      "result.frame.params01[4]"
      "1.0F / width"
      "const auto aspect = width / height")
    string(FIND "${bridge_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Fallout parameter bridge regression: '${required_text}' is absent from ${bridge_header}")
    endif()
  endforeach()

  foreach(forbidden_text IN ITEMS
      "ID3D11DeviceContext"
      "SetResource("
      "SetRawValue("
      "Draw("
      "Dispatch("
      "CopyResource(")
    string(FIND "${bridge_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Fallout parameter bridge must remain a pure mapping model; found '${forbidden_text}'")
    endif()
  endforeach()
endfunction()

if(DEFINED FALLOUT_PARAMETER_BRIDGE_HEADER)
  effects_10_5_verify_fallout_parameter_bridge(
    "${FALLOUT_PARAMETER_BRIDGE_HEADER}")
endif()
