function(effects_10_5_verify_render_target_probe
    probe_source layout_header dispatcher_source plugin_source)
  foreach(required_file IN ITEMS
      "${probe_source}"
      "${layout_header}"
      "${dispatcher_source}"
      "${plugin_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Render-target probe contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${probe_source}" probe_text)
  foreach(required_text IN ITEMS
      "kAccessorSignatureRva = 0x01DBAD50"
      "0x48, 0x63, 0xC2, 0x8B, 0x94, 0x81, 0xBC, 0x13"
      "kCreationWitnessRva = 0x01D99666"
      "0x4D, 0x8D, 0x8D, 0x68, 0x0A"
      "kCleanupWitnessRva = 0x01D99E04"
      "0xFF, 0x50, 0x10"
      "kAdaptationLightWitnessRva = 0x02883868"
      "0xB6, 0x0E,"
      "kAdaptationCompositeWitnessRva ="
      "0x03, 0x0C,"
      "kAdaptedLightTargetOffset = 0x10"
      "decodeRipRelativeWitness"
      "kAdaptationWitnessDisagreement"
      "RenderTargetRole::kNativeAdaptedLight"
      "acquireTargetResources"
      "acquireAdaptedLightResources"
      "borrowedShaderResource->AddRef()"
      "borrowedRenderTarget->AddRef()"
      "hasExpectedBytes"
      "hasExecutableComMethod"
      "texture->GetDesc"
      "shaderResource->GetDesc"
      "renderTarget->GetDesc")
    string(FIND "${probe_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Render-target probe regression: '${required_text}' is absent from ${probe_source}")
    endif()
  endforeach()

  foreach(forbidden_text IN ITEMS
      "ID3D11DeviceContext"
      "->Draw("
      "->Dispatch("
      "CopyResource("
      "CopySubresourceRegion("
      "OMSetRenderTargets("
      "PSSetShaderResources("
      "CSSetShaderResources(")
    string(FIND "${probe_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Render-target probe must remain read-only: forbidden token '${forbidden_text}' appears in ${probe_source}")
    endif()
  endforeach()

  file(READ "${layout_header}" layout_text)
  foreach(required_text IN ITEMS
      "kRenderTargetRegistryRva = 0x038AC010"
      "kRendererResourcePoolRva = 0x06239340"
      "kTargetResourceIndexOffset = 0x13BC"
      "kResourceRecordStride = 0x30"
      "kPrimaryTextureOffset = 0x0A68"
      "kRenderTargetViewOffset = 0x0A78"
      "kShaderResourceViewOffset = 0x0A80")
    string(FIND "${layout_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Render-target layout regression: '${required_text}' is absent from ${layout_header}")
    endif()
  endforeach()

  file(READ "${dispatcher_source}" dispatcher_text)
  string(FIND "${dispatcher_text}" "original(" stock_call_at)
  string(FIND "${dispatcher_text}"
    "RenderTargetProbe::get().captureAfterHdrDispatch" capture_at)
  if(stock_call_at EQUAL -1 OR capture_at EQUAL -1 OR
      capture_at LESS stock_call_at)
    message(FATAL_ERROR
      "Render-target probe must remain after the stock dispatcher call")
  endif()

  file(READ "${plugin_source}" plugin_text)
  string(FIND "${plugin_text}"
    "RenderTargetProbe::get().initialize()" initialize_at)
  if(initialize_at EQUAL -1)
    message(FATAL_ERROR
      "Render-target probe initialization disappeared from ${plugin_source}")
  endif()
endfunction()

if(DEFINED RENDER_TARGET_PROBE_SOURCE)
  effects_10_5_verify_render_target_probe(
    "${RENDER_TARGET_PROBE_SOURCE}"
    "${RENDER_TARGET_LAYOUT_HEADER}"
    "${DISPATCHER_HOOK_SOURCE}"
    "${PLUGIN_SOURCE}")
endif()
