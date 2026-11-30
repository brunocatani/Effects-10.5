function(effects_10_5_verify_profile_runtime
    runtime_source preset_source preset_header plugin_source
    dispatcher_source reporter_source)
  foreach(required_file IN ITEMS
      "${runtime_source}"
      "${preset_source}"
      "${preset_header}"
      "${plugin_source}"
      "${dispatcher_source}"
      "${reporter_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Profile-runtime contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${runtime_source}" runtime_text)
  foreach(required_text IN ITEMS
      "loadEffects11Preset"
      "discoverEffects11PresetRoot"
      "Auto-discovered Effects11 preset"
      "preset_.effects"
      "preset_.effectsRoot"
      "kEffects11EffectFiles"
      "D3DCompile"
      "blendModesCompatibilityUsed"
      "include/blendmodes.fxh"
      "E_CC_PALETTE"
      "E_CC_PROCEDURAL"
      "loadPresetTexture"
      "std::filesystem::exists("
      "root enbpalette.bmp is not a regular file"
      "paletteIdentityFallback_"
      "root enbpalette.bmp is unreadable"
      "recursive_directory_iterator"
      "RenderTargetProbe::get().acquireTargetResources"
      "sourceResources.texture->GetDevice"
      "D3DX11CreateEffectFromMemory"
      "DirectX::CreateShaderResourceView"
      "HdrParameterProbe::get().readCurrent"
      "buildFalloutEffectFrame"
      "acquireAdaptedLightResources"
      "adaptedResources.texture->GetDevice"
      "isAdaptedLightDescription"
      "adaptedResources.shaderResourceView->GetDesc"
      "D3D11_SRV_DIMENSION_TEXTURE2D"
      "params01Variable_->SetRawValue"
      "screenSize->SetRawValue"
      "screenSizeVariables_"
      "adaptationVariables_"
      "timeOfDay1Variables_"
      "timeOfDay2Variables_"
      "timerVariables_"
      "weatherVariables_"
      "executor_.applyWeather"
      "adaptationView_.Get() !="
      "if (!wasReady)"
      "executor_.execute"
      "executor_.executeColorFilter"
      "replaceColorFilter("
      "preset_.hostPolicy.useOriginalColorFilter"
      "colorFilterReplacements_"
      "colorFilterFallbacks_"
      "publishRenderFailure"
      "deviceGenerations_"
      "frameInputsReady_"
      "program.effects[index]"
      "program.customTextures"
      "program.paletteTexture"
      "preset_.activeEffectCount()"
      "ProfileRuntimeState::kGpuPreparing"
      "compare_exchange_strong")
    string(FIND "${runtime_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Profile-runtime regression: '${required_text}' is absent from ${runtime_source}")
    endif()
  endforeach()

  foreach(required_text IN ITEMS
      "executor_.requiresNativeBloom() || captureNativeControl"
      "0x4AU"
      "EffectsNativeResources nativeResources"
      ".bloomAtlas = originalBloomResources.texture.Get()"
      "preset_.hostPolicy.useOriginalAdaptation")
    string(FIND "${runtime_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Original-resource integration regression: '${required_text}' is absent from ${runtime_source}")
    endif()
  endforeach()

  file(READ "${preset_source}" preset_text)
  file(READ "${preset_header}" preset_header_text)
  foreach(required_text IN ITEMS
      "enbeffectprepass.fx"
      "enbbloom.fx"
      "enblens.fx"
      "enbadaptation.fx"
      "enbeffect.fx"
      "enbeffectpostpass.fx"
      "EnablePrepass"
      "EnableBloom"
      "EnableLens"
      "EnableAdaptation"
      "EnablePostPassShader"
      "UseOriginalObjectsProcessing"
      "UseOriginalPostProcessing"
      "UseOriginalColorFilter"
      "UseOriginalBloom"
      "UseOriginalAdaptation"
      "requestedEnabled"
      "technique"
      "recursive_directory_iterator"
      "Plugins\" / \"effects_10.5\" / \"ENB"
      "Effects 10.5 ENB drop-in directory"
      "no ENB preset was discovered"
      "multiple ENB presets were discovered"
      "leave exactly one preset inside")
    string(FIND "${preset_text}\n${preset_header_text}"
      "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects11 preset regression: '${required_text}' is absent")
    endif()
  endforeach()

  string(FIND "${preset_text}" "NextGenLighting" legacy_preset_at)
  if(NOT legacy_preset_at EQUAL -1)
    message(FATAL_ERROR
      "Effects11 preset resolution must not retain the hidden NextGenLighting fallback")
  endif()

  foreach(forbidden_text IN ITEMS
      "enbdepthoffield.fx"
      "ID3D11DeviceContext"
      "->Draw("
      "->Dispatch("
      "CopyResource("
      "CopySubresourceRegion("
      "OMSetRenderTargets("
      "PSSetShader("
      "CSSetShader("
      "RSSetViewports(")
    string(FIND "${runtime_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Profile-runtime preparation must not render: forbidden token '${forbidden_text}' appears in ${runtime_source}")
    endif()
  endforeach()

  string(FIND "${runtime_text}"
    "!wasReady || viewChanged" noisy_rebind_status_at)
  if(NOT noisy_rebind_status_at EQUAL -1)
    message(FATAL_ERROR
      "Normal adaptation ping-pong must not publish a status transition every frame")
  endif()

  file(READ "${plugin_source}" plugin_text)
  string(FIND "${plugin_text}" "F4SE::Init(a_f4se, false)" init_at)
  string(FIND "${plugin_text}"
    "ProfileRuntime::get()." profile_start_at)
  string(FIND "${plugin_text}" "startCompilation()" compilation_at)
  if(init_at EQUAL -1 OR profile_start_at EQUAL -1 OR
      compilation_at EQUAL -1 OR profile_start_at LESS init_at OR
      compilation_at LESS profile_start_at)
    message(FATAL_ERROR
      "Profile compilation must start after F4SE initialization")
  endif()

  file(READ "${dispatcher_source}" dispatcher_text)
  string(FIND "${dispatcher_text}" "original(" stock_call_at)
  string(FIND "${dispatcher_text}"
    "ProfileRuntime::get().observeFrame" observe_at)
  if(stock_call_at EQUAL -1 OR observe_at EQUAL -1 OR
      observe_at LESS stock_call_at)
    message(FATAL_ERROR
      "Profile frame preparation must remain after the stock HDR dispatcher")
  endif()
  string(FIND "${dispatcher_text}"
    "effectKind == EffectKind::kHdrRaster" raster_gate_at)
  if(raster_gate_at EQUAL -1 OR observe_at LESS raster_gate_at)
    message(FATAL_ERROR
      "Profile frame preparation must remain raster-HDR-only")
  endif()

  file(READ "${reporter_source}" reporter_text)
  string(FIND "${reporter_text}"
    "ProfileRuntime::get().reportStatus()" report_at)
  if(report_at EQUAL -1)
    message(FATAL_ERROR
      "Profile preparation status must remain on the out-of-band reporter")
  endif()
endfunction()

if(DEFINED PROFILE_RUNTIME_SOURCE)
  effects_10_5_verify_profile_runtime(
    "${PROFILE_RUNTIME_SOURCE}"
    "${EFFECTS11_PRESET_SOURCE}"
    "${EFFECTS11_PRESET_HEADER}"
    "${PLUGIN_SOURCE}"
    "${DISPATCHER_HOOK_SOURCE}"
    "${CENSUS_RUNTIME_SOURCE}")
endif()
