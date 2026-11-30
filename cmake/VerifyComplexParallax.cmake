function(effects_10_5_require_text FILE_PATH REQUIRED_TEXT DESCRIPTION)
  if(NOT EXISTS "${FILE_PATH}")
    message(FATAL_ERROR "Missing ${DESCRIPTION}: ${FILE_PATH}")
  endif()
  file(READ "${FILE_PATH}" contents)
  string(FIND "${contents}" "${REQUIRED_TEXT}" match)
  if(match EQUAL -1)
    message(FATAL_ERROR
      "${DESCRIPTION} does not contain required contract '${REQUIRED_TEXT}'")
  endif()
endfunction()

function(effects_10_5_verify_complex_parallax
    HLSL_SOURCE MODEL_HEADER RUNTIME_SOURCE HOOK_SOURCE PRESET_SOURCE
    CONTROL_SOURCE CONTROL_HEADER DEFAULT_INI TEST_SOURCE)
  effects_10_5_require_text("${HLSL_SOURCE}"
    "Texture2D<float4> TexSpecular0 : register(t8)"
    "complex-parallax shader")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "TexSpecularLayers : register(t2)"
    "complex-parallax shader")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "EFFECTS_10_5_PARALLAX_QUALITY"
    "compile-time parallax quality contract")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "dot(cb12[0].xyz, input.currentPosition.xyz)"
    "stereo eye-relative parallax ray")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "NormalizeLandscapeWeights(input.layerWeights)"
    "blend-consistent landscape height")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "return 1.0 - dot(height, weights);"
    "elevation-to-depth polarity conversion")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "const float distanceSquared = dot("
    "squared-distance fade optimization")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "previousDepth = sampledDepth;"
    "cached parallax ray sample")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "input.tangent.x,"
    "transposed tangent axis")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "input.bitangent.x,"
    "transposed tangent axis")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "input.normal.x));"
    "transposed tangent axis")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "EFFECTS_10_5_MESH_PARALLAX"
    "mesh parallax shader family")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "MeshSpecularHeight.SampleLevel"
    "mesh height-map qualification")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "MeshParallaxWarpingFlatten"
    "curved-surface parallax correction")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "uv + projectedView * (scaledDepth * 0.5)"
    "centered mesh height traversal")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "float SampleMeshDepth("
    "mesh depth-map sampling")
  effects_10_5_require_text("${HLSL_SOURCE}"
    "float sampledDepth = SampleMeshDepth("
    "direct mesh depth intersection")
  effects_10_5_require_text("${MODEL_HEADER}"
    "kOriginalParallaxShaderIdentities"
    "exact shader identity model")
  effects_10_5_require_text("${MODEL_HEADER}"
    ".bytecodeLength = 5632"
    "base landscape shader identity")
  effects_10_5_require_text("${MODEL_HEADER}"
    ".bytecodeLength = 7020"
    "LOD landscape shader identity")
  effects_10_5_require_text("${MODEL_HEADER}"
    ".bytecodeLength = 7204"
    "instanced landscape shader identity")
  effects_10_5_require_text("${MODEL_HEADER}"
    ".bytecodeLength = 4448"
    "mesh parallax shader identity")
  effects_10_5_require_text("${MODEL_HEADER}"
    ".bytecodeLength = 4524"
    "vertex-color mesh parallax shader identity")
  effects_10_5_require_text("${RUNTIME_SOURCE}"
    "kReplacementBytecode"
    "compile-time quality variants")
  effects_10_5_require_text("${RUNTIME_SOURCE}"
    "kUnclassifiedParallaxContract"
    "cached shader classification fast path")
  file(READ "${HLSL_SOURCE}" hlsl_text)
  file(READ "${RUNTIME_SOURCE}" runtime_text)
  foreach(forbidden IN ITEMS
      "cbuffer ComplexParallaxFrame : register(b5)"
      "PSGetConstantBuffers(5, 1"
      "PSSetConstantBuffers(5, 1")
    string(FIND "${hlsl_text}${runtime_text}" "${forbidden}" match)
    if(NOT match EQUAL -1)
      message(FATAL_ERROR
        "Complex-parallax hot path restored forbidden '${forbidden}'")
    endif()
  endforeach()
  effects_10_5_require_text("${HOOK_SOURCE}"
    "ComplexParallaxRuntime::get().observeShaderCreated"
    "D3D11 shader interception")
  effects_10_5_require_text("${HOOK_SOURCE}"
    "beginComplexParallaxDraw("
    "draw-scoped constant binding")
  effects_10_5_require_text("${PRESET_SOURCE}"
    "\"EnableComplexParallax\""
    "typed preset feature switch")
  effects_10_5_require_text("${PRESET_SOURCE}"
    "\"COMPLEXPARALLAX\", \"Quality\""
    "typed preset quality")
  effects_10_5_require_text("${CONTROL_SOURCE}"
    "complexParallaxEnabled_.exchange"
    "hot-reloadable parallax switch")
  effects_10_5_require_text("${CONTROL_HEADER}"
    "complexParallaxEnabled() const noexcept"
    "runtime parallax access")
  effects_10_5_require_text("${DEFAULT_INI}"
    "EnableComplexParallax=true"
    "default parallax switch")
  effects_10_5_require_text("${TEST_SOURCE}"
    "altered DXBC checksum was accepted"
    "exact-identity regression")
  effects_10_5_require_text("${TEST_SOURCE}"
    "FO4VR TBN rows were used without the required transpose"
    "tangent-space transpose regression")
  effects_10_5_require_text("${TEST_SOURCE}"
    "landscape elevation alpha was not inverted into ray depth"
    "height polarity regression")
endfunction()

function(effects_10_5_verify_compiled_mesh_parallax_shader
    FXC_EXECUTABLE SHADER_BINARY DESCRIPTION VERTEX_COLOR)
  if(NOT EXISTS "${SHADER_BINARY}")
    message(FATAL_ERROR "Missing ${DESCRIPTION}: ${SHADER_BINARY}")
  endif()
  execute_process(
    COMMAND "${FXC_EXECUTABLE}" /dumpbin "${SHADER_BINARY}"
    RESULT_VARIABLE dump_result
    OUTPUT_VARIABLE dump
    ERROR_VARIABLE dump_error)
  if(NOT dump_result EQUAL 0)
    message(FATAL_ERROR
      "Could not inspect ${DESCRIPTION}: ${dump_error}")
  endif()
  foreach(required IN ITEMS
      "dcl_constantbuffer CB0[1]"
      "dcl_constantbuffer CB2[6]"
      "dcl_constantbuffer CB12[71]"
      "dcl_resource_texture2d (float,float,float,float) t0"
      "dcl_resource_texture2d (float,float,float,float) t1"
      "dcl_resource_texture2d (float,float,float,float) t2"
      "dcl_resource_texture2d (float,float,float,float) t13"
      "dcl_resource_texture2d (float,float,float,float) t15"
      "dcl_output o0.xyzw"
      "dcl_output o1.xy"
      "dcl_output o2.xyzw"
      "dcl_output o3.xyzw"
      "dcl_output o4.xyz"
      "dcl_output o5.xy"
      "EYEINDEX")
    string(FIND "${dump}" "${required}" match)
    if(match EQUAL -1)
      message(FATAL_ERROR
        "Compiled ${DESCRIPTION} lost '${required}'")
    endif()
  endforeach()
  if(VERTEX_COLOR)
    string(FIND "${dump}" "COLOR" color_match)
    if(color_match EQUAL -1)
      message(FATAL_ERROR
        "Compiled ${DESCRIPTION} lost its vertex-color input")
    endif()
  endif()
endfunction()

function(effects_10_5_verify_compiled_parallax_shader
    FXC_EXECUTABLE SHADER_BINARY DESCRIPTION INSTANCED)
  if(NOT EXISTS "${SHADER_BINARY}")
    message(FATAL_ERROR "Missing compiled ${DESCRIPTION}: ${SHADER_BINARY}")
  endif()
  execute_process(
    COMMAND "${FXC_EXECUTABLE}" /dumpbin "${SHADER_BINARY}"
    RESULT_VARIABLE dump_result
    OUTPUT_VARIABLE dump
    ERROR_VARIABLE dump_error)
  if(NOT dump_result EQUAL 0)
    message(FATAL_ERROR
      "Could not inspect ${DESCRIPTION}: ${dump_error}")
  endif()
  foreach(required IN ITEMS
      "dcl_constantbuffer CB12[71]"
      "dcl_output o0.xyzw"
      "dcl_output o1.xy"
      "dcl_output o2.xyzw"
      "dcl_output o3.xyzw"
      "dcl_output o4.xyz"
      "dcl_output o5.xy"
      "EYEINDEX")
    string(FIND "${dump}" "${required}" match)
    if(match EQUAL -1)
      message(FATAL_ERROR
        "Compiled ${DESCRIPTION} lost '${required}'")
    endif()
  endforeach()
  string(FIND "${dump}" "dcl_constantbuffer CB5" b5_match)
  if(NOT b5_match EQUAL -1)
    message(FATAL_ERROR
      "Compiled ${DESCRIPTION} unexpectedly owns constant buffer b5")
  endif()
  if(INSTANCED)
    foreach(required IN ITEMS
        "dcl_resource_texture2darray (float,float,float,float) t0"
        "dcl_resource_texture2darray (float,float,float,float) t1"
        "dcl_resource_texture2darray (float,float,float,float) t2"
        "dcl_resource_structured t4, 76")
      string(FIND "${dump}" "${required}" match)
      if(match EQUAL -1)
        message(FATAL_ERROR
          "Compiled ${DESCRIPTION} lost '${required}'")
      endif()
    endforeach()
  else()
    foreach(slot RANGE 0 11)
      string(FIND "${dump}"
        "dcl_resource_texture2d (float,float,float,float) t${slot}" match)
      if(match EQUAL -1)
        message(FATAL_ERROR
          "Compiled ${DESCRIPTION} lost texture t${slot}")
      endif()
    endforeach()
  endif()
endfunction()

if(CMAKE_SCRIPT_MODE_FILE AND DEFINED COMPLEX_PARALLAX_HLSL_SOURCE)
  effects_10_5_verify_complex_parallax(
    "${COMPLEX_PARALLAX_HLSL_SOURCE}"
    "${COMPLEX_PARALLAX_MODEL_HEADER}"
    "${COMPLEX_PARALLAX_RUNTIME_SOURCE}"
    "${RGAME_LUT_HOOK_SOURCE}"
    "${EFFECTS11_PRESET_SOURCE}"
    "${RUNTIME_CONTROL_SOURCE}"
    "${RUNTIME_CONTROL_HEADER}"
    "${RUNTIME_CONTROL_DEFAULT_INI}"
    "${COMPLEX_PARALLAX_TEST_SOURCE}")
  effects_10_5_verify_compiled_parallax_shader(
    "${FXC_EXECUTABLE}"
    "${COMPLEX_PARALLAX_BASE_BINARY}"
    "base landscape complex-parallax shader"
    FALSE)
  effects_10_5_verify_compiled_parallax_shader(
    "${FXC_EXECUTABLE}"
    "${COMPLEX_PARALLAX_LOD_BINARY}"
    "LOD landscape complex-parallax shader"
    FALSE)
  effects_10_5_verify_compiled_parallax_shader(
    "${FXC_EXECUTABLE}"
    "${COMPLEX_PARALLAX_INSTANCED_BINARY}"
    "instanced LOD landscape complex-parallax shader"
    TRUE)
  effects_10_5_verify_compiled_mesh_parallax_shader(
    "${FXC_EXECUTABLE}"
    "${COMPLEX_PARALLAX_MESH_BINARY}"
    "mesh complex-parallax shader"
    FALSE)
  effects_10_5_verify_compiled_mesh_parallax_shader(
    "${FXC_EXECUTABLE}"
    "${COMPLEX_PARALLAX_MESH_VERTEX_COLOR_BINARY}"
    "vertex-color mesh complex-parallax shader"
    TRUE)
endif()
