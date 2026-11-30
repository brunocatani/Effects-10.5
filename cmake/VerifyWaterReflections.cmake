if(NOT DEFINED FXC_EXECUTABLE OR
   NOT DEFINED SAMPLE_BINARY OR NOT DEFINED FAR_SAMPLE_BINARY OR
   NOT DEFINED BLEND_BINARY OR NOT DEFINED SHADER_SOURCE OR
   NOT DEFINED TRANSFORMER_SOURCE OR NOT DEFINED RUNTIME_SOURCE OR
   NOT DEFINED WORLD_RADIANCE_SOURCE)
  message(FATAL_ERROR
    "VerifyWaterReflections requires all water shader and runtime inputs")
endif()

foreach(required_file IN ITEMS
    "${FXC_EXECUTABLE}" "${SAMPLE_BINARY}" "${FAR_SAMPLE_BINARY}"
    "${BLEND_BINARY}" "${SHADER_SOURCE}" "${TRANSFORMER_SOURCE}"
    "${RUNTIME_SOURCE}" "${WORLD_RADIANCE_SOURCE}")
  if(NOT EXISTS "${required_file}")
    message(FATAL_ERROR "Water reflection input is missing: ${required_file}")
  endif()
endforeach()

file(READ "${SHADER_SOURCE}" shader)
file(READ "${TRANSFORMER_SOURCE}" transformer)
file(READ "${RUNTIME_SOURCE}" runtime)
file(READ "${WORLD_RADIANCE_SOURCE}" world_radiance)

foreach(required_text IN ITEMS
    "CameraData[61]"
    "WaterReflectionSettings : register(b13)"
    "WaterSceneColor : register(t1)"
    "WaterWorldRadiance : register(t3)"
    "WaterSceneDepth : register(t7)"
    "WaterSceneSampler : register(s1)"
    "WaterWorldSampler : register(s3)"
    "FarWaterData[7]"
    "stableWaterNormalView"
    "receiverViewFromScreen"
    "sharedDepthGap"
    "sampleWorldReflection"
    "maximumSteps = 32u"
    "refinementSteps = 5u"
    "RaytraceFarWaterReflectionPS"
    "return sampleWorldReflection(rayInput, rightEye, reflection)"
    "return input.correctedReflection")
  string(FIND "${shader}" "${required_text}" found_at)
  if(found_at EQUAL -1)
    message(FATAL_ERROR
      "Water reflection shader regression: '${required_text}' is absent")
  endif()
endforeach()

foreach(required_text IN ITEMS
    "kCloseWaterOriginalSize = 8228"
    "kFarWaterOriginalSize = 3948"
    "1958U"
    "942U"
    "1120U"
    "900U"
    "167U"
    "530U"
    "waterSettingsDeclarationWords"
    "worldRadianceDeclarationWords"
    "worldSamplerDeclarationWords"
    "transformFarWaterReflectionShader")
  string(FIND "${transformer}" "${required_text}" found_at)
  if(found_at EQUAL -1)
    message(FATAL_ERROR
      "Water transformer regression: '${required_text}' is absent")
  endif()
endforeach()

foreach(required_text IN ITEMS
    "WaterSurfaceContract::kClose"
    "WaterSurfaceContract::kFar"
    "tagWaterShader"
    "const auto farWorldReady"
    "farWater && !worldReady"
    "sslrWorldRadianceReady"
    "sslrWorldRadianceView"
    "worldFallbackRequested"
    "farWorldFallbacks"
    "worldResourceFallbacks")
  string(FIND "${runtime}" "${required_text}" found_at)
  if(found_at EQUAL -1)
    message(FATAL_ERROR
      "Water runtime regression: '${required_text}' is absent")
  endif()
endforeach()

foreach(required_text IN ITEMS
    "sslrWorldRadianceReady"
    "sslrWorldRadianceView"
    "ID3D11ShaderResourceView* radiance() const noexcept")
  string(FIND "${world_radiance}" "${required_text}" found_at)
  if(found_at EQUAL -1)
    message(FATAL_ERROR
      "Water source-radiance regression: '${required_text}' is absent")
  endif()
endforeach()

foreach(binary IN ITEMS "${SAMPLE_BINARY}" "${FAR_SAMPLE_BINARY}")
  execute_process(
    COMMAND "${FXC_EXECUTABLE}" /dumpbin /nologo "${binary}"
    RESULT_VARIABLE dump_result
    OUTPUT_VARIABLE dump
    ERROR_VARIABLE dump_error)
  if(NOT dump_result EQUAL 0)
    message(FATAL_ERROR "FXC could not inspect ${binary}: ${dump_error}")
  endif()
  foreach(pattern IN ITEMS
      "ps_5_0"
      "dcl_constantbuffer CB13\\[1\\], immediateIndexed"
      "dcl_sampler s3"
      "dcl_resource_texturecube.* t3")
    if(NOT dump MATCHES "${pattern}")
      message(FATAL_ERROR "Water template ${binary} is missing '${pattern}'")
    endif()
  endforeach()
endforeach()

execute_process(
  COMMAND "${FXC_EXECUTABLE}" /dumpbin /nologo "${SAMPLE_BINARY}"
  RESULT_VARIABLE close_dump_result
  OUTPUT_VARIABLE close_dump
  ERROR_VARIABLE close_dump_error)
foreach(pattern IN ITEMS
    "dcl_constantbuffer CB12\\[61\\], dynamicIndexed"
    "dcl_sampler s1"
    "dcl_resource_texture2d.* t1"
    "dcl_resource_texture2d.* t7")
  if(NOT close_dump_result EQUAL 0 OR NOT close_dump MATCHES "${pattern}")
    message(FATAL_ERROR
      "Close-water template is missing '${pattern}': ${close_dump_error}")
  endif()
endforeach()

execute_process(
  COMMAND "${FXC_EXECUTABLE}" /dumpbin /nologo "${FAR_SAMPLE_BINARY}"
  RESULT_VARIABLE far_dump_result
  OUTPUT_VARIABLE far_dump
  ERROR_VARIABLE far_dump_error)
if(NOT far_dump_result EQUAL 0)
  message(FATAL_ERROR "FXC could not inspect far water: ${far_dump_error}")
endif()
if(NOT far_dump MATCHES
    "dcl_constantbuffer CB12\\[40\\], dynamicIndexed")
  message(FATAL_ERROR
    "Far-water template lost its stereo camera constant contract")
endif()
foreach(pattern IN ITEMS
    "dcl_sampler s1"
    "dcl_resource_texture2d.* t1"
    "dcl_resource_texture2d.* t7")
  if(far_dump MATCHES "${pattern}")
    message(FATAL_ERROR
      "Far-water template retained unavailable near-water input '${pattern}'")
  endif()
endforeach()

execute_process(
  COMMAND "${FXC_EXECUTABLE}" /dumpbin /nologo "${BLEND_BINARY}"
  RESULT_VARIABLE blend_result
  OUTPUT_VARIABLE blend_dump
  ERROR_VARIABLE blend_error)
if(NOT blend_result EQUAL 0 OR
   NOT blend_dump MATCHES "dcl_input_ps linear v1.xyzw" OR
   NOT blend_dump MATCHES "mov o0.xyzw, v1.xyzw")
  message(FATAL_ERROR "Water reflection blend template changed: ${blend_error}")
endif()
