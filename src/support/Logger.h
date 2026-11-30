#pragma once

#include <spdlog/spdlog.h>

#include <utility>

namespace effects_10_5::logging
{
    [[nodiscard]] bool init() noexcept;
    [[nodiscard]] spdlog::logger* get() noexcept;

    template <class... Args>
    void info(
        spdlog::format_string_t<Args...> format,
        Args&&... args) noexcept
    {
        try {
            if (auto* logger = get()) {
                logger->info(format, std::forward<Args>(args)...);
            }
        } catch (...) {
        }
    }

    template <class... Args>
    void warn(
        spdlog::format_string_t<Args...> format,
        Args&&... args) noexcept
    {
        try {
            if (auto* logger = get()) {
                logger->warn(format, std::forward<Args>(args)...);
            }
        } catch (...) {
        }
    }

    template <class... Args>
    void critical(
        spdlog::format_string_t<Args...> format,
        Args&&... args) noexcept
    {
        try {
            if (auto* logger = get()) {
                logger->critical(format, std::forward<Args>(args)...);
            }
        } catch (...) {
        }
    }
}
