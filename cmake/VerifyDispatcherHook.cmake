function(effects_10_5_verify_dispatcher_hook source_path)
  if(NOT EXISTS "${source_path}")
    message(FATAL_ERROR "Dispatcher hook source is missing: ${source_path}")
  endif()

  file(READ "${source_path}" hook_source)
  foreach(required_text IN ITEMS
      "kDispatcherRva = 0x027B01A0"
      "0x4C, 0x8B, 0xDC"
      "0x41, 0x56, 0x48, 0x83, 0xEC, 0x70"
      "inspectDispatcherHook()"
      "MH_CreateHook"
      "MH_EnableHook"
      "CensusRuntime::get().record"
      "original(")
    string(FIND "${hook_source}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Dispatcher hook contract regression: '${required_text}' is absent from ${source_path}")
    endif()
  endforeach()
endfunction()

if(DEFINED DISPATCHER_HOOK_SOURCE)
  effects_10_5_verify_dispatcher_hook("${DISPATCHER_HOOK_SOURCE}")
endif()
