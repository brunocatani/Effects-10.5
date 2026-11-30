function(effects_10_5_verify_effects_executor
    executor_source plan_header helper_header gpu_profiler_header
    packed_float_header
    plan_test_source contract_test_source runtime_source dispatcher_source)
  foreach(required_file IN ITEMS
      "${executor_source}"
      "${plan_header}"
      "${helper_header}"
      "${gpu_profiler_header}"
      "${packed_float_header}"
      "${plan_test_source}"
      "${contract_test_source}"
      "${runtime_source}"
      "${dispatcher_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Effects-executor contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${contract_test_source}" contract_test_text)
  foreach(required_text IN ITEMS
      "D3D_DRIVER_TYPE_WARP"
      "executor.execute("
      "executor.executeColorFilter("
      "RGameLUT WARP transaction did not replace both eyes"
      "RGameLUT WARP output did not apply ENB gamma encoding"
      "RGameLUT atlas transaction mixed or duplicated the eye inputs"
      "RGameLUT did not restore the caller device context"
      "!reusedColorFilterExecution.resourcesCreated"
      "execution.drawSubmissions == 20"
      "colorFilterExecution.copySubmissions == 1"
      "execution.copySubmissions == 2"
      "execution.expectedCopySubmissions == 2"
      "execution.directAtlasCommit"
      "fallbackExecution.copySubmissions == 4"
      "!fallbackExecution.directAtlasCommit"
      "originalResourceExecutor.requiresNativeBloom()"
      "originalExecution.expectedCopySubmissions == 4"
      "UseOriginalPostProcessing did not override"
      "customExecution.drawSubmissions == 24"
      "customExecution.expectedDrawSubmissions == 24"
      "timeSeparatedExecutor.applyWeather("
      "exposureValue == 5.0F"
      "exposureValue == 9.0F"
      "D3D11_PRIMITIVE_TOPOLOGY_LINELIST"
      "restoredTopology == D3D11_PRIMITIVE_TOPOLOGY_LINELIST"
      "left != 0 && left != sentinel"
      "right == left"
      "!reusedExecution.resourcesCreated"
      "reusedLeft == left"
      "distinctRight != reusedLeft"
      "missingTextureExecutor.missingTextureBindings()"
      "WARP executor did not zero-bind the omitted preset texture")
    string(FIND "${contract_test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "WARP executor regression: '${required_text}' is absent from ${contract_test_source}")
    endif()
  endforeach()
  foreach(required_text IN ITEMS
      "transferCapture.succeeded()"
      "published a startup-black capture"
      "did not rearm after startup black"
      "rejectedBlackCaptures == 1"
      "context->Flush();"
      "did not complete after harness submission"
      "did not capture stock before commit"
      "did not capture generated-bloom control"
      "did not capture pre-stock control"
      "did not capture scratch control"
      "captureNativeDestinationBeforeStock"
      "captureNativeScratchAfterStock"
      "transferCapture.adaptation == adaptationPacked"
      "decodeR11G11B10")
    string(FIND "${contract_test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Output-transfer WARP regression: '${required_text}' is absent from ${contract_test_source}")
    endif()
  endforeach()

  file(READ "${executor_source}" executor_text)
  foreach(required_text IN ITEMS
      "CreateDeviceContextState"
      "ScopedContextState"
      "SwapDeviceContextState"
      "inspectEffectsExecutionPlan"
      "DXGI_FORMAT_R11G11B10_FLOAT"
      "DXGI_FORMAT_R16G16B16A16_FLOAT"
      "DXGI_FORMAT_R10G10B10A2_UNORM"
      "D3D11_RESOURCE_MISC_GENERATE_MIPS"
      "buildEffects11EffectBinding"
      "applyWeather("
      "weatherVariables"
      "timeVariables"
      "timeWeights"
      "ExteriorWeather"
      "missingTextureBindings_"
      "texture.variable->SetResource(nullptr)"
      "executeTechniqueSequence"
      "executeNamedTechnique"
      "RenderTarget1024"
      "RenderTargetRGB32F"
      "ORIGINALPOSTPROCESS"
      "originalPostProcessing_ ?"
      "graph_.originalBloomInputs[eyeIndex].srv.Get()"
      "nativeResources.bloomAtlas"
      "kEffectsOriginalBloomCopiesPerCommittedFrame"
      "TexturePalette"
      "createNeutralPalette"
      "TextureDownsampled"
      "TextureAdaptation"
      "adaptationEyeCurrent"
      "finalizeCustomAdaptation"
      "adaptationAveragePixelShader_"
      "context_->GenerateMips"
      "finalSdrOutput = finalSdrTexture->srv.Get()"
      "gameTargetTransferPixelShader_"
      "drawGameTargetTransfer("
      "rGameLutPixelShader_"
      "executeColorFilter("
      "ensureColorFilterResources("
      "Both eye outputs are complete"
      "D3D11_USAGE_STAGING"
      "D3D11_QUERY_EVENT"
      "D3D11_ASYNC_GETDATA_DONOTFLUSH"
      "kOutputTransferProbeMaxPolls"
      "kOutputTransferProbeMaxBlackRejections"
      "sourceIsBlack && stockIsBlack"
      "context_->Map("
      "context_->Unmap("
      "adaptationStaging"
      "nativeDestinationBloom"
      "nativeScratch4ABloom"
      "renderOutputTransferControls()"
      "copyLeftEyeProbeGrid("
      "scheduleOutputTransferProbe("
      "pass->Apply(0, context_.Get())"
      "context_->Draw(4, 0)"
      "Both terminal eye images are complete"
      "validateDirectAtlasCommit("
      "graph_.stockOutputProbe.texture.Get()"
      "kEffectsFallbackCommitCopiesPerCommittedFrame"
      "destinationAtlas"
      "GetDeviceRemovedReason")
    string(FIND "${executor_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects-executor regression: '${required_text}' is absent from ${executor_source}")
    endif()
  endforeach()

  file(READ "${helper_header}" shader_text)
  foreach(required_text IN ITEMS
      "kLightingCompositePixelShaderSource"
      "f16tof32(f32tof16(value))")
    string(FIND "${shader_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Lossless composite regression: '${required_text}' is absent")
    endif()
  endforeach()
  foreach(forbidden_text IN ITEMS
      "kSsaoCompositePixelShaderSource"
      "kContactShadowCompositePixelShaderSource"
      "kSkylightingCompositePixelShaderSource")
    string(FIND "${shader_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Superseded composite shader remains: '${forbidden_text}'")
    endif()
  endforeach()

  file(READ "${gpu_profiler_header}" gpu_profiler_text)
  foreach(required_text IN ITEMS
      "kSampleInterval = 60"
      "D3D11_ASYNC_GETDATA_DONOTFLUSH"
      "if ((attempt % kSampleInterval) != 0)")
    string(FIND "${gpu_profiler_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Low-overhead GPU profiler regression: '${required_text}' is absent")
    endif()
  endforeach()

  foreach(forbidden_text IN ITEMS
      "enbdepthoffield"
      "RE::"
      "REL::"
      "std::async"
      "std::thread"
      "std::string(name)"
      "ERROR_FILE_NOT_FOUND"
      "Flush(")
    string(FIND "${executor_text}" "${forbidden_text}" found_at)
    if(NOT found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects-executor regression: forbidden token '${forbidden_text}' appears in ${executor_source}")
    endif()
  endforeach()

  string(FIND "${executor_text}"
    "ScopedContextState isolated" isolation_at)
  string(FIND "${executor_text}"
    "if (!isolated.active())" isolation_gate_at)
  string(FIND "${executor_text}"
    "if (!renderEye(" render_at)
  string(FIND "${executor_text}"
    "if (directAtlasCommit)" direct_commit_at)
  string(FIND "${executor_text}"
    "Both terminal eye images are complete" transaction_at)
  string(FIND "${executor_text}"
    "if (!drawGameTargetTransfer(\n                            finalSdrOutputs[eyeIndex],"
    direct_draw_at)
  string(FIND "${executor_text}"
    "context_->CopySubresourceRegion(\n                        destinationAtlas,"
    fallback_commit_at)
  if(isolation_at EQUAL -1 OR isolation_gate_at EQUAL -1 OR
      render_at EQUAL -1 OR direct_commit_at EQUAL -1 OR
      transaction_at EQUAL -1 OR direct_draw_at EQUAL -1 OR
      fallback_commit_at EQUAL -1 OR
      isolation_gate_at LESS isolation_at OR
      render_at LESS isolation_gate_at OR direct_commit_at LESS render_at OR
      transaction_at LESS direct_commit_at OR
      direct_draw_at LESS transaction_at OR
      fallback_commit_at LESS direct_draw_at)
    message(FATAL_ERROR
      "Effects executor lost isolated two-eye-before-commit ordering")
  endif()

  string(FIND "${executor_text}"
    "bool EffectsExecutor::renderEye(" render_eye_body_at)
  string(FIND "${executor_text}"
    "bool EffectsExecutor::finalizeCustomAdaptation(" finalize_body_at)
  if(render_eye_body_at EQUAL -1 OR finalize_body_at EQUAL -1 OR
      finalize_body_at LESS render_eye_body_at)
    message(FATAL_ERROR
      "Effects executor lost the render-eye/adaptation boundary")
  endif()
  math(EXPR render_eye_length
    "${finalize_body_at} - ${render_eye_body_at}")
  string(SUBSTRING "${executor_text}"
    ${render_eye_body_at} ${render_eye_length} render_eye_text)
  string(FIND "${render_eye_text}"
    "auto& post = slot(profile::EffectSlot::kPostPass);"
    post_pass_at)
  string(FIND "${render_eye_text}"
    "if (!graph_.directAtlasCommit)" fallback_transfer_gate_at)
  string(FIND "${render_eye_text}"
    "if (!drawGameTargetTransfer(\n                    finalSdrOutput,"
    game_transfer_at)
  string(FIND "${render_eye_text}"
    "            ++expectedDrawSubmissions;\n        }\n        return true;"
    draw_budget_at)
  if(post_pass_at EQUAL -1 OR fallback_transfer_gate_at EQUAL -1 OR
      game_transfer_at EQUAL -1 OR
      draw_budget_at EQUAL -1 OR game_transfer_at LESS post_pass_at OR
      game_transfer_at LESS fallback_transfer_gate_at OR
      draw_budget_at LESS game_transfer_at)
    message(FATAL_ERROR
      "Game-target linear transfer must follow the selected post sequence")
  endif()

  file(READ "${plan_header}" plan_text)
  foreach(required_text IN ITEMS
      "kEffectsEyeCount = 2"
      "kEffectsDownsampleSize = 1024"
      "kEffectsFixedTargetSizes"
      "kEffectsBaseCopiesPerCommittedFrame = 2"
      "kEffectsFallbackCommitCopiesPerCommittedFrame = 2"
      "kEffectsDepthDrawsPerCommittedFrame = 2"
      "kEffectsOriginalBloomCopiesPerCommittedFrame = 2"
      "inspectStereoLayout(source)"
      "inspectStereoLayout(destination)"
      "sourceLayout.leftEye"
      "sourceLayout.rightEye"
      "commitOffsetsX = { 0, sourceLayout.eyeWidth }")
    string(FIND "${plan_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects execution-plan regression: '${required_text}' is absent from ${plan_header}")
    endif()
  endforeach()

  file(READ "${packed_float_header}" packed_float_text)
  foreach(required_text IN ITEMS
      "decodeUnsignedFloat"
      "decodeR11G11B10"
      "linearLuminance"
      "std::ldexp")
    string(FIND "${packed_float_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Packed-float decoder regression: '${required_text}' is absent from ${packed_float_header}")
    endif()
  endforeach()

  file(READ "${plan_test_source}" plan_test_text)
  foreach(required_text IN ITEMS
      "packedOne"
      "packedHalf"
      "R11G11B10 unit decoding is incorrect"
      "Linear RGB luminance decoding is incorrect")
    string(FIND "${plan_test_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Packed-float decoder test regression: '${required_text}' is absent from ${plan_test_source}")
    endif()
  endforeach()

  file(READ "${helper_header}" helper_text)
  foreach(required_text IN ITEMS
      "kQuadVertexShaderSource"
      "kDownsamplePixelShaderSource"
      "kAdaptationAveragePixelShaderSource"
      "kGameTargetTransferPixelShaderSource"
      "kRGameLutPixelShaderSource"
      "Texture2D Source : register(t0)"
      "Source.SampleLevel(LinearClamp"
      "pow(saturate(encoded.rgb), 2.2)"
      "color.rgb = pow(color.rgb, 1.0 / 2.2)")
    string(FIND "${helper_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Effects helper-shader regression: '${required_text}' is absent from ${helper_header}")
    endif()
  endforeach()

  file(READ "${runtime_source}" runtime_text)
  foreach(required_text IN ITEMS
      "kQuadVertexShaderSource"
      "kDownsamplePixelShaderSource"
      "kGameTargetTransferPixelShaderSource"
      "kRGameLutPixelShaderSource"
      "EffectsExecutorProgram"
      "newExecutor.initialize"
      "executor_.execute"
      "executor_.executeColorFilter"
      "publishOutputTransferProbe(execution.outputTransferProbe)"
      "captureNativeInputsBeforeStock("
      "captureNativeScratchAfterStock("
      "adaptationTexture_.Get()"
      "destinationResources.texture.Get()"
      "destinationResources.renderTargetView.Get()"
      "directAtlasFrames_"
      "fallbackCommitFrames_"
      "lastFrameFailureStage_"
      "renderingReady_")
    string(FIND "${runtime_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Profile/executor integration regression: '${required_text}' is absent from ${runtime_source}")
    endif()
  endforeach()

  file(READ "${dispatcher_source}" dispatcher_text)
  string(FIND "${dispatcher_text}"
    "captureNativeInputsBeforeStock(destinationTarget)"
    pre_stock_capture_at)
  string(FIND "${dispatcher_text}" "original(" stock_call_at)
  string(FIND "${dispatcher_text}"
    "ProfileRuntime::get().observeFrame("
    observe_at)
  if(pre_stock_capture_at EQUAL -1 OR stock_call_at EQUAL -1 OR
      observe_at EQUAL -1 OR stock_call_at LESS pre_stock_capture_at OR
      observe_at LESS stock_call_at)
    message(FATAL_ERROR
      "Native-input capture and stereo execution lost stock-HDR ordering")
  endif()
endfunction()

if(DEFINED EFFECTS_EXECUTOR_SOURCE)
  effects_10_5_verify_effects_executor(
    "${EFFECTS_EXECUTOR_SOURCE}"
    "${EFFECTS_EXECUTION_PLAN_HEADER}"
    "${EFFECTS_HELPER_SHADERS_HEADER}"
    "${GPU_PROFILER_HEADER}"
    "${R11G11B10_HEADER}"
    "${EFFECTS_EXECUTION_PLAN_TEST_SOURCE}"
    "${PROFILE_CONTRACT_TEST_SOURCE}"
    "${PROFILE_RUNTIME_SOURCE}"
    "${DISPATCHER_HOOK_SOURCE}")
endif()
