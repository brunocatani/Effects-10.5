function(effects_10_5_verify_world_state_bridge
    bridge_header probe_source runtime_source)
  foreach(required_file IN ITEMS
      "${bridge_header}"
      "${probe_source}"
      "${runtime_source}")
    if(NOT EXISTS "${required_file}")
      message(FATAL_ERROR
        "World-state contract file is missing: ${required_file}")
    endif()
  endforeach()

  file(READ "${bridge_header}" bridge_text)
  foreach(required_text IN ITEMS
      "buildEffects11WorldFrame"
      "NightTime\", 1.0F"
      "DayTime\", 13.0F"
      "distanceToNight / distanceSum"
      "interpolateEffects11TimeValue"
      "interpolateEffects11WeatherTimeValue"
      "IgnoreWeatherSystemInterior"
      "IgnoreWeatherSystem"
      "timeOfDay1"
      "timeOfDay2"
      "weather"
      "currentWeatherId"
      "outgoingWeatherId"
      "weatherBlend"
      "Amount"
      "std::isfinite(observedGameHour)"
      "std::clamp")
    string(FIND "${bridge_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "World-state bridge regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${probe_source}" probe_text)
  foreach(required_text IN ITEMS
      "initializeWorldStateProbe()"
      "kSkySingletonCellRva = 0x5A3D000"
      "kSkyTimeIdentityRva = 0x63E628"
      "kSkyCurrentWeatherIdentityRva = 0x63E64C"
      "kSkyBlendIdentityRva = 0x63E6B6"
      "kSkyOutgoingWeatherIdentityRva = 0x63E7E0"
      "kGetFormIdCallbackRva = 0x1473A10"
      "kSkyCurrentWeatherOffset = 0x48"
      "kSkyOutgoingWeatherOffset = 0x50"
      "kSkyGameHourOffset = 0x348"
      "kSkyWeatherBlendOffset = 0x350"
      "kFormIdOffset = 0x14"
      "kLocalFormIdMask = 0x00FFFFFF"
      "kGetFormIdCallbackIdentity"
      "ReadProcessMemory"
      "RE::PlayerCharacter::GetSingleton()"
      "player->parentCell"
      "parentCell->IsInterior()"
      "offsetof(RE::TESObjectREFR, parentCell) == 0xB8"
      "offsetof(RE::TESObjectCELL, cellFlags) == 0x40")
    string(FIND "${probe_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Verified FO4VR world-state access regression: '${required_text}' is absent")
    endif()
  endforeach()

  file(READ "${runtime_source}" runtime_text)
  foreach(required_text IN ITEMS
      "readCurrentWorldState()"
      "observedWorld.currentWeatherId"
      "observedWorld.outgoingWeatherId"
      "observedWorld.weatherBlend"
      "preset_.weather(observedWorld.currentWeatherId)"
      "preset_.weather(observedWorld.outgoingWeatherId)"
      "buildEffects11WorldFrame"
      "ENightDayFactor"
      "EInteriorFactor"
      "ENBParams01"
      "TimeOfDay1"
      "TimeOfDay2"
      "Timer"
      "Weather"
      "preset_.series")
    string(FIND "${runtime_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Runtime world-profile regression: '${required_text}' is absent")
    endif()
  endforeach()
endfunction()

if(DEFINED WORLD_STATE_BRIDGE_HEADER)
  effects_10_5_verify_world_state_bridge(
    "${WORLD_STATE_BRIDGE_HEADER}"
    "${WORLD_STATE_PROBE_SOURCE}"
    "${PROFILE_RUNTIME_SOURCE}")
endif()
