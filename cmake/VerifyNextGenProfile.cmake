function(effects_10_5_verify_next_gen_profile profile_root)
  if(NOT IS_DIRECTORY "${profile_root}")
    message(FATAL_ERROR
      "Next-Gen Lighting profile root is missing: ${profile_root}")
  endif()

  set(reference_files
    "enbseries.ini|9FE99054853924B7293D8D6E8F594EE204640A4A83CBA32AA3902377622F1366"
    "enbseries/_locationweather.ini|F882D26507D9E1F64CE76AC6CCD00D951FDE5F4F623C58E3044D6542E03138CB"
    "enbseries/_weatherlist.ini|7962585CF9DFA9AB7CAFC6B7D160551AEF40ECC8812F60EC8C71E667D813103A"
    "enbseries/enbadaptation.fx|3E786EFDDCBCECE7A7FD22E34B5555BDAB75AE28A34A02D186F6FA57BBB222C9"
    "enbseries/enbadaptation.fx.ini|69A60EA8C3B9BA2B1439A8F703EFD4A07FC5AFEF2BE889DB2A245FA704B532CF"
    "enbseries/enbbloom.fx|8A518220F8523AFBC530558A6D8334B041396429B0492E9E25EE71F5085CDE8F"
    "enbseries/enbbloom.fx.ini|E409BC84036B7310005F436A283E323F1CFCB08C90A4D50A67D2CCE81DB181F8"
    "enbseries/enbdepthoffield.fx|3FEDDBEB9BA18D4501E632AC52297E7D5EE5DBE5A8A9DE07B71B9D4DAA6FEB7C"
    "enbseries/enbdepthoffield.fx.ini|83DF3895F4C1E3D0C41957432272D4A1F9A7B7FFA367076EF9FC6FBE142556EE"
    "enbseries/enbeffect.fx|BF8BB590E8EE87420C85375869EBA8E168EBE8E5DAF976F26CC8E08A0F9C1699"
    "enbseries/enbeffect.fx.ini|5EB08C4CA3ABC3B6DB640618E220556FC393B43B516F1F95A9E21713E5A19332"
    "enbseries/enbeffectpostpass.fx|28157607F5712E5B29677F6D22D43A8B7DEFB0BB3EF9F824C913234624CF9157"
    "enbseries/enbeffectpostpass.fx.ini|D85887DC34DC364AAF581DF98FCC9EEFA918910F3BB387FAAC43246AE14F6537"
    "enbseries/enblens.fx|43EE4CECDC347041ED6AE764659E8617AE912E0FD40986F35D6ED1AA83968DEF"
    "enbseries/enblens.fx.ini|8783220DC36B9011D7417DBDC65EE5B9CD50CCE9669F1720A188E907860BEB22"
    "enbseries/lut_day.png|93E1260E981900359CB0C375FC7EA684183446AF68F8BBA2ADBE7210AC1ABED7"
    "enbseries/lut_interior.png|8E202DB8BC514D9AB954B67AA48C257E1162B848F79924BDDB789ED9BBCC0C25"
    "enbseries/lut_night.png|E062F429B518652BD37A88C5100C413807E7FB5B8E347EFD9424E552189938E4"
    "enbseries/LUT.fx|CC6DA0B71745D0A853ECD8F2E40E26B9D38F9634B86FC4F44F7982DD19FAA462")

  foreach(reference IN LISTS reference_files)
    string(REPLACE "|" ";" fields "${reference}")
    list(GET fields 0 relative_path)
    list(GET fields 1 expected_hash)
    set(absolute_path "${profile_root}/${relative_path}")
    if(NOT EXISTS "${absolute_path}")
      message(FATAL_ERROR
        "Next-Gen Lighting reference file is missing: ${absolute_path}")
    endif()
    file(SHA256 "${absolute_path}" actual_hash)
    string(TOUPPER "${actual_hash}" actual_hash)
    if(NOT actual_hash STREQUAL expected_hash)
      message(FATAL_ERROR
        "Next-Gen Lighting baseline changed: ${relative_path}\nExpected: ${expected_hash}\nActual:   ${actual_hash}")
    endif()
  endforeach()

  file(READ "${profile_root}/enbseries.ini" profile_text)
  foreach(required_text IN ITEMS
      "UseEffect=true"
      "UseOriginalPostProcessing=false"
      "UseOriginalAdaptation=true"
      "EnablePostPassShader=true"
      "EnableAdaptation=false"
      "EnableBloom=true"
      "EnableDepthOfField=true"
      "EnableLens=false"
      "UsePaletteTexture=true"
      "UseProceduralCorrection=true")
    string(FIND "${profile_text}" "${required_text}" found_at)
    if(found_at EQUAL -1)
      message(FATAL_ERROR
        "Next-Gen Lighting active contract changed: '${required_text}' is absent")
    endif()
  endforeach()
endfunction()

if(DEFINED NEXT_GEN_PROFILE_ROOT)
  effects_10_5_verify_next_gen_profile("${NEXT_GEN_PROFILE_ROOT}")
endif()
