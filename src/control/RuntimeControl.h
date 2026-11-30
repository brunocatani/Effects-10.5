#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace effects_10_5::control
{
    inline constexpr auto kRuntimeControlPollInterval =
        std::chrono::milliseconds(250);

    struct RuntimeControlSnapshot final
    {
        bool monitorStarted{};
        bool effectsEnabled{ true };
        bool ssaoEnabled{ true };
        bool detailedShadowsEnabled{ true };
        bool skylightingEnabled{ true };
        bool complexParallaxEnabled{ true };
        bool reflectionsEnabled{ true };
        bool puddleReflectionsEnabled{ true };
        bool stableScreenSpaceReflectionsEnabled{ true };
        bool surfaceAnchoredCubemapsEnabled{ true };
        bool waterWorldReflectionsEnabled{};
        bool stereoSsaoReuseEnabled{ true };
        bool stereoContactShadowReuseEnabled{ true };
        bool stereoSkylightingReuseEnabled{ true };
        bool foveatedReflectionsEnabled{};
        bool nativeSaoEnabled{};
        bool focusShadowsEnabled{};
        bool extendedWorldFarPlaneEnabled{ true };
        bool precipitationOcclusionEnabled{ true };
        bool imageSpaceModifiersEnabled{ true };
        bool nativeScreenSpaceMaterialPipelineEnabled{ true };
        bool lensFlareEnabled{ true };
        bool sunbeamsEnabled{ true };
        std::uint64_t acceptedReloads{};
        std::uint64_t rejectedReloads{};
        std::uint64_t transitions{};
    };

    class RuntimeControl final
    {
    public:
        [[nodiscard]] static RuntimeControl& get() noexcept;

        [[nodiscard]] bool start() noexcept;
        [[nodiscard]] bool effectsEnabled() const noexcept;
        [[nodiscard]] bool ssaoEnabled() const noexcept;
        [[nodiscard]] bool detailedShadowsEnabled() const noexcept;
        [[nodiscard]] bool skylightingEnabled() const noexcept;
        [[nodiscard]] bool complexParallaxEnabled() const noexcept;
        [[nodiscard]] bool reflectionsEnabled() const noexcept;
        [[nodiscard]] bool puddleReflectionsEnabled() const noexcept;
        [[nodiscard]] bool stableScreenSpaceReflectionsEnabled()
            const noexcept;
        [[nodiscard]] bool surfaceAnchoredCubemapsEnabled() const noexcept;
        [[nodiscard]] bool waterWorldReflectionsEnabled() const noexcept;
        [[nodiscard]] bool stereoSsaoReuseEnabled() const noexcept;
        [[nodiscard]] bool stereoContactShadowReuseEnabled() const noexcept;
        [[nodiscard]] bool stereoSkylightingReuseEnabled() const noexcept;
        [[nodiscard]] bool foveatedReflectionsEnabled() const noexcept;
        [[nodiscard]] bool nativeSaoEnabled() const noexcept;
        [[nodiscard]] bool focusShadowsEnabled() const noexcept;
        [[nodiscard]] bool extendedWorldFarPlaneEnabled() const noexcept;
        [[nodiscard]] bool precipitationOcclusionEnabled() const noexcept;
        [[nodiscard]] bool imageSpaceModifiersEnabled() const noexcept;
        [[nodiscard]] bool nativeScreenSpaceMaterialPipelineEnabled()
            const noexcept;
        [[nodiscard]] bool lensFlareEnabled() const noexcept;
        [[nodiscard]] bool sunbeamsEnabled() const noexcept;
        [[nodiscard]] RuntimeControlSnapshot snapshot() const noexcept;

        RuntimeControl(const RuntimeControl&) = delete;
        RuntimeControl& operator=(const RuntimeControl&) = delete;

    private:
        RuntimeControl() = default;

        void monitorMain(std::stop_token stopToken) noexcept;
        void reloadIfChanged(bool force) noexcept;
        void publishRejection(const std::string& diagnostic) noexcept;

        std::filesystem::path configPath_;
        std::optional<std::filesystem::file_time_type> observedWriteTime_;
        std::string lastDiagnostic_;
        bool hasAcceptedValue_{};

        std::atomic_bool monitorStarted_{};
        std::atomic_bool effectsEnabled_{ true };
        std::atomic_bool ssaoEnabled_{ true };
        std::atomic_bool detailedShadowsEnabled_{ true };
        std::atomic_bool skylightingEnabled_{ true };
        std::atomic_bool complexParallaxEnabled_{ true };
        std::atomic_bool reflectionsEnabled_{ true };
        std::atomic_bool puddleReflectionsEnabled_{ true };
        std::atomic_bool stableScreenSpaceReflectionsEnabled_{ true };
        std::atomic_bool surfaceAnchoredCubemapsEnabled_{ true };
        std::atomic_bool waterWorldReflectionsEnabled_{};
        std::atomic_bool stereoSsaoReuseEnabled_{ true };
        std::atomic_bool stereoContactShadowReuseEnabled_{ true };
        std::atomic_bool stereoSkylightingReuseEnabled_{ true };
        std::atomic_bool foveatedReflectionsEnabled_{};
        std::atomic_bool nativeSaoEnabled_{};
        std::atomic_bool focusShadowsEnabled_{};
        std::atomic_bool extendedWorldFarPlaneEnabled_{ true };
        std::atomic_bool precipitationOcclusionEnabled_{ true };
        std::atomic_bool imageSpaceModifiersEnabled_{ true };
        std::atomic_bool nativeScreenSpaceMaterialPipelineEnabled_{ true };
        std::atomic_bool lensFlareEnabled_{ true };
        std::atomic_bool sunbeamsEnabled_{ true };
        std::atomic<std::uint64_t> acceptedReloads_{};
        std::atomic<std::uint64_t> rejectedReloads_{};
        std::atomic<std::uint64_t> transitions_{};

        std::mutex monitorMutex_;
        std::condition_variable_any monitorWake_;
        std::jthread monitor_;
    };
}
