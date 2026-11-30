#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOMMNOSOUND
#define UNICODE
#define _UNICODE

#include <F4SE/F4SE.h>
#include <REL/Relocation.h>
#include <RE/Bethesda/Calendar.h>
#include <RE/Bethesda/PlayerCharacter.h>
#include <RE/Bethesda/TESForms.h>
#include <RE/Bethesda/TESObjectREFRs.h>

#include <Windows.h>
#include <ShlObj.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <MinHook.h>
#include <spdlog/spdlog.h>
