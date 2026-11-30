function(effects_10_5_verify_hdr_parameter_probe
    probe_source layout_header dispatcher_source reporter_source plugin_source)
  foreach(required_file IN ITEMS
      "${probe_source}"
      "${layout_header}"
      "${dispatcher_source}"
      "${reporter_source}"
      "${plugin_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "HDR-parameter probe contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${probe_source}" probe_text)
  foreach(required_text IN ITEMS
      "kDispatcherPreserveRva = 0x027B01FB"
      "kDispatcherForwardRva = 0x027B02AB"
      "kRasterPreserveRva = 0x02883391"
      "kRasterUploadCallRva = 0x0288344F"
      "kUploadPreserveRva = 0x02883D2C"
      "kUploadDereferenceRva = 0x02883D7C"
      "kUploadPrimaryFieldsRva = 0x02883D8F"
      "kUploadOptionalFieldsRva = 0x02883E11"
      "kUploadZeroFieldRva = 0x02883F00"
      "kResolverRva = 0x027ADDA0"
      "0x48, 0x8B, 0xC1, 0xC3"
      "ReadProcessMemory"
      "inspectNativeHdrParameterBytes(bytes)"
      "HdrParameterProbe::readCurrent"
      "CaptureState::kCaptured")
    string(FIND "${probe_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "HDR-parameter probe regression: '${required_text}' is absent from ${probe_source}")
    endif()
  endforeach()

  foreach(forbidden_text IN ITEMS
      "ID3D11DeviceContext"
      "OMSetRenderTargets"
      "PSSetShaderResources"
      "CopyResource("
      "CopySubresourceRegion("
      "Draw("
      "DrawIndexed("
      "Dispatch(")
    string(FIND "${probe_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "HDR-parameter probe must remain read-only; found '${forbidden_text}' in ${probe_source}")
    endif()
  endforeach()

  file(READ "${layout_header}" layout_text)
  foreach(required_offset IN ITEMS
      "0x00" "0x04" "0x10" "0x14"
      "0x20" "0x24" "0x28" "0x2C"
      "0x30" "0x34" "0x38" "0x3C"
      "0x58" "0x5C" "0x60" "0x64")
    string(FIND "${layout_text}" "${required_offset}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Verified native HDR offset '${required_offset}' is absent from ${layout_header}")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "kNativeHdrParameterByteCount = 0x68"
      "std::isfinite(value)")
    string(FIND "${layout_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "HDR-parameter layout regression: '${required_text}' is absent from ${layout_header}")
    endif()
  endforeach()

  file(READ "${dispatcher_source}" dispatcher_text)
  string(FIND "${dispatcher_text}" "original(" stock_call_at)
  string(FIND "${dispatcher_text}"
    "HdrParameterProbe::get().observeHdrRaster" observe_at)
  if(stock_call_at EQUAL -1 OR observe_at EQUAL -1 OR
      observe_at LESS stock_call_at)
    message(FATAL_ERROR
      "Native HDR parameter capture must remain after the stock dispatcher")
  endif()
  string(FIND "${dispatcher_text}"
    "effectKind == EffectKind::kHdrRaster" raster_gate_at)
  if(raster_gate_at EQUAL -1 OR observe_at LESS raster_gate_at)
    message(FATAL_ERROR
      "Native HDR parameter capture must remain raster-HDR-only")
  endif()

  file(READ "${reporter_source}" reporter_text)
  string(FIND "${reporter_text}"
    "HdrParameterProbe::get().reportStatus()" report_at)
  if(report_at EQUAL -1)
    message(FATAL_ERROR
      "Native HDR parameter reporting must remain out-of-band")
  endif()

  file(READ "${plugin_source}" plugin_text)
  string(FIND "${plugin_text}"
    "HdrParameterProbe::get().initialize()" initialize_at)
  string(FIND "${plugin_text}"
    "installDispatcherHook()" install_at)
  if(initialize_at EQUAL -1 OR install_at EQUAL -1 OR
      install_at LESS initialize_at)
    message(FATAL_ERROR
      "Native HDR parameter signatures must be verified before hook installation")
  endif()
endfunction()

if(DEFINED HDR_PARAMETER_PROBE_SOURCE)
  effects_10_5_verify_hdr_parameter_probe(
    "${HDR_PARAMETER_PROBE_SOURCE}"
    "${HDR_PARAMETER_LAYOUT_HEADER}"
    "${DISPATCHER_HOOK_SOURCE}"
    "${CENSUS_RUNTIME_SOURCE}"
    "${PLUGIN_SOURCE}")
endif()
