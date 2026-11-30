function(effects_10_5_verify_scene_depth_provider
    provider_source profile_source executor_source plugin_source)
  foreach(required_file IN ITEMS
      "${provider_source}"
      "${profile_source}"
      "${executor_source}"
      "${plugin_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "Scene-depth contract source is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${provider_source}" provider_text)
  foreach(required_text IN ITEMS
      "kCommitGraphicsStateRva = 0x1D9B5D0"
      "kCaptureCallsiteRva = 0x1D8E84A"
      "0xE8, 0x81, 0xCD, 0x00, 0x00"
      "0x88, 0x54, 0x24, 0x10"
      "0x48, 0x83, 0xEC, 0x50"
      "0x33, 0xD2, 0x33, 0xC9"
      "0x80, 0x7B, 0x2A, 0x00"
      "REL::Module::IsVR()"
      "REL::Module::get().version() != F4SE::RUNTIME_VR_1_2_72"
      "callTargets(provider.callsite, provider.target)"
      "F4SE::GetTrampoline().write_call<5>"
      "provider.original(firstMode, secondMode)"
      "captureBoundDepth()"
      "context->OMGetRenderTargets"
      "D3D11_DSV_DIMENSION_TEXTURE2D"
      "DXGI_FORMAT_R24_UNORM_X8_TYPELESS"
      "knownSubmittedTarget")
    string(FIND "${provider_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Scene-depth provider regression: '${required_text}' is absent from ${provider_source}")
    endif()
  endforeach()

  string(FIND "${provider_text}"
    "provider.original(firstMode, secondMode)" original_at)
  string(FIND "${provider_text}"
    "captureBoundDepth();" capture_at)
  if(original_at EQUAL -1 OR capture_at EQUAL -1 OR
      capture_at LESS original_at)
    message(FATAL_ERROR
      "Scene-depth provider regression: OM depth must be captured after the original graphics-state commit")
  endif()

  file(READ "${profile_source}" profile_text)
  foreach(required_text IN ITEMS
      "setContext(executor_.context())"
      "executor_.requiresDepth("
      "controls.detailedShadowsEnabled"
      "noteSubmittedTarget(sourceResources.texture.Get())"
      "depthProvider.acquire("
      "ScopedSceneDepthFrame"
      "provider_.advanceFrame()"
      ".depth = executor_.requiresDepth(")
    string(FIND "${profile_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Scene-depth frame-lifetime regression: '${required_text}' is absent from ${profile_source}")
    endif()
  endforeach()

  file(READ "${executor_source}" executor_text)
  foreach(required_text IN ITEMS
      "sequenceUsesResource("
      "\"TextureDepth\""
      "ensureDepthSourceView("
      "drawDepthExtract("
      "graph_.depthInputs[eyeIndex].rtv"
      "depthResource->texture"
      "depthExtractPixelShader_"
      "kEffectsDepthDrawsPerCommittedFrame"
      "!bind(effect.textureDepth, graph.depthInputs[0].srv.Get())"
      "graph_.depthInputs[eyeIndex].srv.Get()")
    string(FIND "${executor_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Stereo depth execution regression: '${required_text}' is absent from ${executor_source}")
    endif()
  endforeach()

  string(FIND "${executor_text}"
    "graph_.depthInputs[eyeIndex].texture.Get()"
    partial_depth_copy_at)
  if(NOT partial_depth_copy_at EQUAL -1)
    message(FATAL_ERROR
      "Depth-stencil atlases must be extracted by shader, not partial copy")
  endif()

  file(READ "${plugin_source}" plugin_text)
  string(FIND "${plugin_text}"
    "SceneDepthProvider::get().install()" install_at)
  if(install_at EQUAL -1)
    message(FATAL_ERROR
      "Scene-depth bootstrap regression: the guarded provider is not installed from F4SEPlugin_Load")
  endif()
endfunction()

if(DEFINED SCENE_DEPTH_PROVIDER_SOURCE)
  effects_10_5_verify_scene_depth_provider(
    "${SCENE_DEPTH_PROVIDER_SOURCE}"
    "${PROFILE_RUNTIME_SOURCE}"
    "${EFFECTS_EXECUTOR_SOURCE}"
    "${PLUGIN_SOURCE}")
endif()
