#include "PCH.h"

#include "support/Logger.h"

#include <spdlog/sinks/rotating_file_sink.h>

namespace effects_10_5::logging
{
    namespace
    {
        std::shared_ptr<spdlog::logger>& loggerStorage() noexcept
        {
            // F4SE plugins are process-lifetime modules. Intentionally retaining
            // the logger avoids static destruction-order interactions with the
            // census reporter during ExitProcess.
            static auto* storage = new std::shared_ptr<spdlog::logger>();
            return *storage;
        }

        std::optional<std::filesystem::path> logPath() noexcept
        {
            PWSTR documentsPath = nullptr;
            if (FAILED(SHGetKnownFolderPath(
                    FOLDERID_Documents,
                    KF_FLAG_DEFAULT,
                    nullptr,
                    &documentsPath)) ||
                !documentsPath) {
                return std::nullopt;
            }

            std::filesystem::path path{ documentsPath };
            CoTaskMemFree(documentsPath);
            path /= L"My Games";
            path /= L"Fallout4VR";
            path /= L"F4SE";
            path /= L"effects_10.5.log";
            return path;
        }
    }

    bool init() noexcept
    {
        try {
            auto& storage = loggerStorage();
            if (storage) {
                return true;
            }

            const auto path = logPath();
            if (!path) {
                OutputDebugStringA(
                    "Effects 10.5: Documents path lookup failed.\n");
                return false;
            }

            std::filesystem::create_directories(path->parent_path());
            auto sink =
                std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                    path->string(),
                    5 * 1024 * 1024,
                    3,
                    true);
            storage = std::make_shared<spdlog::logger>(
                "Effects 10.5",
                std::move(sink));
            storage->set_pattern("%Y-%m-%d %H:%M:%S.%e [%l] %v");
            storage->set_level(spdlog::level::info);
            storage->flush_on(spdlog::level::info);
            return true;
        } catch (const std::exception& error) {
            char message[1024]{};
            std::snprintf(
                message,
                sizeof(message),
                "Effects 10.5 logger initialization failed: %s\n",
                error.what());
            OutputDebugStringA(message);
            return false;
        } catch (...) {
            OutputDebugStringA(
                "Effects 10.5 logger initialization failed.\n");
            return false;
        }
    }

    spdlog::logger* get() noexcept
    {
        return loggerStorage().get();
    }
}
