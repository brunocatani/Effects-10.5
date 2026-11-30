#include "PCH.h"

#include "native_visuals/NativeVisualController.h"

#include "control/RuntimeControl.h"
#include "support/Logger.h"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <exception>
#include <mutex>
#include <optional>
#include <span>
#include <thread>

namespace effects_10_5::native_visuals
{
    namespace
    {
        constexpr auto kPollInterval = std::chrono::milliseconds(250);
        constexpr std::uintptr_t kIniSettingVtableRva = 0x02C81230;
        constexpr std::uintptr_t kIniPrefSettingVtableRva = 0x02C8C1B0;
        constexpr std::uintptr_t kRendererConfigRva = 0x068787F0;
        constexpr std::uintptr_t kImageSpaceManagerPointerRva = 0x068789E8;
        constexpr std::uintptr_t kSceneRootRegistryPointerRva = 0x06879520;
        constexpr std::uintptr_t kSunbeamsAvailabilityRva = 0x0689AC94;
        constexpr std::uintptr_t kSaoEffectVtableRva = 0x030B8FD8;
        constexpr std::uintptr_t kShaderPropertyRefreshRva = 0x027F5BC0;
        constexpr std::uintptr_t kRefreshSceneRootRva = 0x02804860;

        constexpr std::uint8_t kSaoPolicyBit = 1U << 0U;
        constexpr std::uint8_t kScreenSpaceReflectionsPolicyBit = 1U << 1U;
        constexpr std::uint8_t
            kNativeScreenSpaceMaterialPipelinePolicyBit = 1U << 2U;

        enum class PolicyField : std::uint8_t
        {
            kPrecipitationOcclusion,
            kImageSpaceModifiers,
            kSao,
            kScreenSpaceReflections,
            kNativeScreenSpaceMaterialPipeline,
            kLensFlare,
            kFocusShadows,
            kSunbeams
        };

        struct SettingDescriptor final
        {
            const char* name;
            std::uintptr_t recordRva;
            std::uintptr_t nameRva;
            std::uintptr_t vtableRva;
            PolicyField field;
        };

        constexpr std::array kSettings{
            SettingDescriptor{
                "bPrecipitationOcclusion:VRDisplay",
                0x03740E38,
                0x02CF4248,
                kIniPrefSettingVtableRva,
                PolicyField::kPrecipitationOcclusion },
            SettingDescriptor{
                "bVrAllowFocusShadows:VRDisplay",
                0x037C69F8,
                0x02D78D48,
                kIniSettingVtableRva,
                PolicyField::kFocusShadows },
            SettingDescriptor{
                "bAllowImageSpaceModifiers:VRDisplay",
                0x037C6A10,
                0x02D78D68,
                kIniSettingVtableRva,
                PolicyField::kImageSpaceModifiers },
            SettingDescriptor{
                "bUseSunbeams:Display",
                0x037C76E8,
                0x02D7A3C0,
                kIniSettingVtableRva,
                PolicyField::kSunbeams },
            SettingDescriptor{
                "bVrAllowSAO:VRDisplay",
                0x03924D50,
                0x030B9658,
                kIniSettingVtableRva,
                PolicyField::kSao },
            SettingDescriptor{
                "bSAOEnable:Display",
                0x03924D68,
                0x030B9670,
                kIniPrefSettingVtableRva,
                PolicyField::kSao },
            SettingDescriptor{
                "bLensFlareVr:VrDisplay",
                0x03924EB8,
                0x030B9810,
                kIniSettingVtableRva,
                PolicyField::kLensFlare },
            SettingDescriptor{
                "bLensFlare:ImageSpace",
                0x03924ED0,
                0x030B9828,
                kIniPrefSettingVtableRva,
                PolicyField::kLensFlare },
            SettingDescriptor{
                "bVrAllowScreenSpaceReflections:VRDisplay",
                0x039255F0,
                0x030BA1F0,
                kIniSettingVtableRva,
                PolicyField::kScreenSpaceReflections },
            SettingDescriptor{
                "bVrAllowScreenSpaceSubsurfaceScattering:VRDisplay",
                0x03925608,
                0x030BA220,
                kIniSettingVtableRva,
                PolicyField::kNativeScreenSpaceMaterialPipeline },
        };

        struct NativePolicy final
        {
            bool precipitationOcclusion{};
            bool imageSpaceModifiers{};
            bool sao{};
            bool screenSpaceReflections{};
            bool nativeScreenSpaceMaterialPipeline{};
            bool lensFlare{};
            bool focusShadows{};
            bool sunbeams{};

            [[nodiscard]] bool operator==(
                const NativePolicy&) const noexcept = default;
        };

        [[nodiscard]] NativePolicy requestedPolicy() noexcept
        {
            const auto& control = control::RuntimeControl::get();
            const auto effectsEnabled = control.effectsEnabled();
            const auto screenSpaceReflections = effectsEnabled &&
                control.reflectionsEnabled() &&
                control.stableScreenSpaceReflectionsEnabled();
            return {
                .precipitationOcclusion =
                    control.precipitationOcclusionEnabled(),
                .imageSpaceModifiers =
                    control.imageSpaceModifiersEnabled(),
                .sao = effectsEnabled && control.nativeSaoEnabled(),
                .screenSpaceReflections = screenSpaceReflections,
                .nativeScreenSpaceMaterialPipeline = effectsEnabled &&
                    control.nativeScreenSpaceMaterialPipelineEnabled(),
                .lensFlare = control.lensFlareEnabled(),
                .focusShadows = control.focusShadowsEnabled(),
                .sunbeams = control.sunbeamsEnabled(),
            };
        }

        [[nodiscard]] bool requestedValue(
            const NativePolicy& policy,
            const PolicyField field) noexcept
        {
            switch (field) {
            case PolicyField::kPrecipitationOcclusion:
                return policy.precipitationOcclusion;
            case PolicyField::kImageSpaceModifiers:
                return policy.imageSpaceModifiers;
            case PolicyField::kSao:
                return policy.sao;
            case PolicyField::kScreenSpaceReflections:
                return policy.screenSpaceReflections;
            case PolicyField::kNativeScreenSpaceMaterialPipeline:
                return policy.nativeScreenSpaceMaterialPipeline;
            case PolicyField::kLensFlare:
                return policy.lensFlare;
            case PolicyField::kFocusShadows:
                return policy.focusShadows;
            case PolicyField::kSunbeams:
                return policy.sunbeams;
            }
            return false;
        }

        [[nodiscard]] std::uint8_t screenSpacePolicyBits(
            const NativePolicy& policy) noexcept
        {
            std::uint8_t bits{};
            if (policy.sao) {
                bits |= kSaoPolicyBit;
            }
            if (policy.screenSpaceReflections) {
                bits |= kScreenSpaceReflectionsPolicyBit;
            }
            if (policy.nativeScreenSpaceMaterialPipeline) {
                bits |= kNativeScreenSpaceMaterialPipelinePolicyBit;
            }
            return bits;
        }

        [[nodiscard]] bool policyBit(
            const std::uint8_t policy,
            const std::uint8_t bit) noexcept
        {
            return (policy & bit) != 0U;
        }

        [[nodiscard]] bool readableRange(
            const void* address,
            const std::size_t size) noexcept
        {
            if (!address || size == 0) {
                return false;
            }
            MEMORY_BASIC_INFORMATION information{};
            if (VirtualQuery(address, &information, sizeof(information)) == 0 ||
                information.State != MEM_COMMIT ||
                (information.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
                return false;
            }
            const auto begin = reinterpret_cast<std::uintptr_t>(address);
            const auto regionBegin =
                reinterpret_cast<std::uintptr_t>(information.BaseAddress);
            const auto regionEnd = regionBegin + information.RegionSize;
            return begin >= regionBegin && begin <= regionEnd &&
                size <= regionEnd - begin;
        }

        [[nodiscard]] bool writableRange(
            const void* address,
            const std::size_t size) noexcept
        {
            if (!readableRange(address, size)) {
                return false;
            }
            MEMORY_BASIC_INFORMATION information{};
            (void)VirtualQuery(address, &information, sizeof(information));
            constexpr DWORD writableMask = PAGE_READWRITE | PAGE_WRITECOPY |
                PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
            return (information.Protect & writableMask) != 0;
        }

        void writeBoolean(std::uint8_t* destination, const bool value) noexcept
        {
            (void)InterlockedExchange8(
                reinterpret_cast<volatile char*>(destination),
                value ? 1 : 0);
        }

        class NativeVisualController final
        {
        public:
            [[nodiscard]] static NativeVisualController& get() noexcept
            {
                static auto* controller = new NativeVisualController();
                return *controller;
            }

            [[nodiscard]] bool start() noexcept
            {
                auto expected = false;
                if (!started_.compare_exchange_strong(
                        expected,
                        true,
                        std::memory_order_acq_rel)) {
                    return contractValid_;
                }
                moduleBase_ = reinterpret_cast<std::uintptr_t>(
                    GetModuleHandleW(nullptr));
                if (!validateContract()) {
                    started_.store(false, std::memory_order_release);
                    return false;
                }
                applyPolicy(requestedPolicy(), true);
                try {
                    monitor_ = std::jthread(
                        [this](const std::stop_token stopToken) noexcept {
                            monitorMain(stopToken);
                        });
                    monitorStarted_.store(true, std::memory_order_release);
                } catch (...) {
                    logging::warn(
                        "Native visual policy monitor could not start; the validated startup policy remains active.");
                }
                return true;
            }

            [[nodiscard]] NativeVisualControllerSnapshot snapshot()
                const noexcept
            {
                return {
                    .contractValid = contractValid_,
                    .monitorStarted = monitorStarted_.load(
                        std::memory_order_acquire),
                    .policyApplications = policyApplications_.load(
                        std::memory_order_relaxed),
                    .screenSpacePolicyApplies =
                        screenSpacePolicyApplies_.load(
                        std::memory_order_relaxed),
                    .nativePropertyRefreshes =
                        nativePropertyRefreshes_.load(
                            std::memory_order_relaxed),
                    .screenSpaceEffectSyncPending =
                        screenSpaceEffectSyncPending_.load(
                            std::memory_order_acquire),
                    .nativePropertyRefreshPending =
                        nativePropertyRefreshPending_.load(
                            std::memory_order_acquire),
                };
            }

        private:
            [[nodiscard]] bool validateRipTarget(
                const std::uintptr_t instructionRva,
                const std::span<const std::uint8_t> opcode,
                const std::size_t displacementOffset,
                const std::size_t instructionLength,
                const std::uintptr_t expectedTargetRva) const noexcept
            {
                const auto* instruction = reinterpret_cast<const std::uint8_t*>(
                    moduleBase_ + instructionRva);
                if (!readableRange(instruction, instructionLength) ||
                    opcode.size() > instructionLength ||
                    std::memcmp(instruction, opcode.data(), opcode.size()) != 0 ||
                    displacementOffset + sizeof(std::int32_t) >
                        instructionLength) {
                    return false;
                }
                std::int32_t displacement{};
                std::memcpy(
                    &displacement,
                    instruction + displacementOffset,
                    sizeof(displacement));
                return moduleBase_ + instructionRva + instructionLength +
                        displacement ==
                    moduleBase_ + expectedTargetRva;
            }

            [[nodiscard]] bool validateContract() noexcept
            {
                if (!moduleBase_) {
                    return false;
                }
                for (const auto& setting : kSettings) {
                    const auto* record = reinterpret_cast<const std::uint8_t*>(
                        moduleBase_ + setting.recordRva);
                    if (!readableRange(record, 0x18U) ||
                        !writableRange(record + 8U, 1U)) {
                        logging::critical(
                            "Native visual gate '{}' is inaccessible.",
                            setting.name);
                        return false;
                    }
                    std::uintptr_t vtable{};
                    std::uintptr_t namePointer{};
                    std::memcpy(&vtable, record, sizeof(vtable));
                    std::memcpy(
                        &namePointer,
                        record + 0x10U,
                        sizeof(namePointer));
                    const auto nameSize = std::strlen(setting.name) + 1U;
                    if (vtable != moduleBase_ + setting.vtableRva ||
                        namePointer != moduleBase_ + setting.nameRva ||
                        !readableRange(
                            reinterpret_cast<const void*>(namePointer),
                            nameSize) ||
                        std::memcmp(
                            reinterpret_cast<const void*>(namePointer),
                            setting.name,
                            nameSize) != 0 ||
                        record[8] > 1U) {
                        logging::critical(
                            "Native visual gate '{}' failed identity validation.",
                            setting.name);
                        return false;
                    }
                }

                constexpr std::array<std::uint8_t, 2> compareRip{ 0x80, 0x3D };
                constexpr std::array<std::uint8_t, 3> loadRip{
                    0x0F, 0xB6, 0x05 };
                constexpr std::array<std::uint8_t, 3> leaRip{ 0x48, 0x8D, 0x05 };
                constexpr std::array<std::uint8_t, 3> storeRip{ 0x48, 0x89, 0x05 };
                constexpr std::array<std::uint8_t, 3> loadPointerRip{
                    0x48, 0x8B, 0x0D };
                constexpr std::array<std::uint8_t, 1> relativeCall{ 0xE8 };
                if (!validateRipTarget(
                        0x0288D68F, compareRip, 2, 7, 0x03924D58) ||
                    !validateRipTarget(
                        0x0288D69D, compareRip, 2, 7, 0x03924D70) ||
                    !validateRipTarget(
                        0x0288D953, compareRip, 2, 7, 0x03924EC0) ||
                    !validateRipTarget(
                        0x0288D95C, compareRip, 2, 7, 0x03924ED8) ||
                    !validateRipTarget(
                        0x0288DA2E, loadRip, 3, 7, 0x039255F8) ||
                    !validateRipTarget(
                        0x0288DA3B, loadRip, 3, 7, 0x03925610) ||
                    !validateRipTarget(
                        0x027AEEB0, leaRip, 3, 7, kRendererConfigRva) ||
                    !validateRipTarget(
                        0x027F4F0A,
                        storeRip,
                        3,
                        7,
                        kImageSpaceManagerPointerRva) ||
                    !validateRipTarget(
                        0x0288D156,
                        compareRip,
                        2,
                        7,
                        kSunbeamsAvailabilityRva) ||
                    !validateRipTarget(
                        kShaderPropertyRefreshRva + 4U,
                        loadPointerRip,
                        3,
                        7,
                        kSceneRootRegistryPointerRva) ||
                    !validateRipTarget(
                        kShaderPropertyRefreshRva + 0xBU,
                        relativeCall,
                        1,
                        5,
                        kRefreshSceneRootRva)) {
                    logging::critical(
                        "Native visual consumer signatures do not match Fallout4VR 1.2.72.");
                    return false;
                }

                constexpr std::array<std::uint8_t, 3> saoStore{
                    0x88, 0x42, 0x32 };
                constexpr std::array<std::uint8_t, 6> lensStore{
                    0x88, 0x8A, 0xEC, 0x00, 0x00, 0x00 };
                constexpr std::array<std::uint8_t, 6> ssrStore{
                    0x88, 0x82, 0x1C, 0x01, 0x00, 0x00 };
                constexpr std::array<std::uint8_t, 6> sssStore{
                    0x88, 0x82, 0x1D, 0x01, 0x00, 0x00 };
                const auto exact = [this](
                                       const std::uintptr_t rva,
                                       const auto& expected) noexcept {
                    const auto* address = reinterpret_cast<const std::uint8_t*>(
                        moduleBase_ + rva);
                    return readableRange(address, expected.size()) &&
                        std::memcmp(
                            address,
                            expected.data(),
                            expected.size()) == 0;
                };
                if (!exact(0x0288D6AC, saoStore) ||
                    !exact(0x0288D96F, lensStore) ||
                    !exact(0x0288DA35, ssrStore) ||
                    !exact(0x0288DA42, sssStore) ||
                    !writableRange(
                        reinterpret_cast<void*>(
                            moduleBase_ + kRendererConfigRva + 0x32U),
                        1U) ||
                    !writableRange(
                        reinterpret_cast<void*>(
                            moduleBase_ + kRendererConfigRva + 0x11CU),
                        2U) ||
                    !readableRange(
                        reinterpret_cast<const void*>(
                            moduleBase_ + kSceneRootRegistryPointerRva),
                        sizeof(std::uintptr_t)) ||
                    !writableRange(
                        reinterpret_cast<void*>(
                            moduleBase_ + kSunbeamsAvailabilityRva),
                        1U)) {
                    logging::critical(
                        "Native visual effective targets failed identity validation.");
                    return false;
                }
                contractValid_ = true;
                logging::info(
                    "Native visual memory contract passed: independent SSR and native screen-space material-pipeline records, renderer bytes 0x11C/0x11D, shared SAO/SSR effect state, and shader-property refresh are verified.");
                return true;
            }

            void monitorMain(const std::stop_token stopToken) noexcept
            {
                std::unique_lock lock(monitorMutex_);
                while (!stopToken.stop_requested()) {
                    monitorWake_.wait_for(
                        lock,
                        stopToken,
                        kPollInterval,
                        []() noexcept { return false; });
                    if (stopToken.stop_requested()) {
                        break;
                    }
                    lock.unlock();
                    applyPolicy(requestedPolicy(), false);
                    lock.lock();
                }
            }

            void applyPolicy(
                const NativePolicy& policy,
                const bool force) noexcept
            {
                if (!contractValid_) {
                    return;
                }
                if (!force && policy == activePolicy_) {
                    requestScreenSpacePolicyApply();
                    return;
                }
                activePolicy_ = policy;
                for (const auto& setting : kSettings) {
                    const auto preserveStartupCapability =
                        setting.field == PolicyField::kSao ||
                        setting.field == PolicyField::kScreenSpaceReflections ||
                        setting.field ==
                            PolicyField::kNativeScreenSpaceMaterialPipeline ||
                        setting.field == PolicyField::kLensFlare ||
                        setting.field == PolicyField::kSunbeams;
                    writeBoolean(
                        reinterpret_cast<std::uint8_t*>(
                            moduleBase_ + setting.recordRva + 8U),
                        preserveStartupCapability ? true :
                            requestedValue(policy, setting.field));
                }
                auto* renderer = reinterpret_cast<std::uint8_t*>(
                    moduleBase_ + kRendererConfigRva);
                writeBoolean(renderer + 0xECU, policy.lensFlare);
                writeBoolean(
                    reinterpret_cast<std::uint8_t*>(
                        moduleBase_ + kSunbeamsAvailabilityRva),
                    policy.sunbeams);

                const auto requestedScreenSpacePolicy =
                    screenSpacePolicyBits(policy);
                const auto previousScreenSpacePolicy =
                    requestedScreenSpacePolicy_.exchange(
                        requestedScreenSpacePolicy,
                        std::memory_order_acq_rel);
                const auto wasInitialized =
                    screenSpacePolicyInitialized_.exchange(
                        true,
                        std::memory_order_acq_rel);
                if (!wasInitialized ||
                    previousScreenSpacePolicy != requestedScreenSpacePolicy) {
                    screenSpacePolicyGeneration_.fetch_add(
                        1U,
                        std::memory_order_acq_rel);
                    nativePropertyRefreshPending_.store(
                        true,
                        std::memory_order_release);
                }
                requestScreenSpacePolicyApply();
                policyApplications_.fetch_add(1, std::memory_order_relaxed);
                logging::info(
                    "Native visual policy requested: precipitation={}, imageModifiers={}, SAO={}, screenSpaceReflections={}, nativeScreenSpaceMaterialPipeline={}, lensFlare={}, focusShadows={}, sunbeams={}, extendedWorldFarPlane={}.",
                    policy.precipitationOcclusion,
                    policy.imageSpaceModifiers,
                    policy.sao,
                    policy.screenSpaceReflections,
                    policy.nativeScreenSpaceMaterialPipeline,
                    policy.lensFlare,
                    policy.focusShadows,
                    policy.sunbeams,
                    extendedWorldFarPlaneEnabled());
            }

            void requestScreenSpacePolicyApply() noexcept
            {
                if (!contractValid_ ||
                    !screenSpacePolicyInitialized_.load(
                        std::memory_order_acquire)) {
                    return;
                }
                const auto generation =
                    screenSpacePolicyGeneration_.load(
                        std::memory_order_acquire);
                if (generation ==
                        screenSpacePolicyAppliedGeneration_.load(
                            std::memory_order_acquire) &&
                    !screenSpaceEffectSyncPending_.load(
                        std::memory_order_acquire) &&
                    !nativePropertyRefreshPending_.load(
                        std::memory_order_acquire)) {
                    return;
                }
                auto expected = false;
                if (!screenSpacePolicyTaskQueued_.compare_exchange_strong(
                        expected,
                        true,
                        std::memory_order_acq_rel)) {
                    return;
                }
                const auto* tasks = F4SE::GetTaskInterface();
                if (!tasks) {
                    screenSpacePolicyTaskQueued_.store(
                        false,
                        std::memory_order_release);
                    if (!taskInterfaceFailureLogged_.exchange(
                            true,
                            std::memory_order_acq_rel)) {
                        logging::warn(
                            "Native screen-space policy is pending because the F4SE main-thread task interface is unavailable.");
                    }
                    return;
                }
                try {
                    tasks->AddTask([]() noexcept {
                        NativeVisualController::get().
                            applyScreenSpacePolicyOnMainThread();
                    });
                } catch (const std::exception& error) {
                    screenSpacePolicyTaskQueued_.store(
                        false,
                        std::memory_order_release);
                    logging::warn(
                        "Native screen-space policy main-thread task could not be queued: {}.",
                        error.what());
                } catch (...) {
                    screenSpacePolicyTaskQueued_.store(
                        false,
                        std::memory_order_release);
                    logging::warn(
                        "Native screen-space policy main-thread task could not be queued.");
                }
            }

            void applyScreenSpacePolicyOnMainThread() noexcept
            {
                const auto targetGeneration =
                    screenSpacePolicyGeneration_.load(
                        std::memory_order_acquire);
                const auto previousAppliedGeneration =
                    screenSpacePolicyAppliedGeneration_.load(
                        std::memory_order_acquire);
                const auto policy = requestedScreenSpacePolicy_.load(
                    std::memory_order_acquire);
                const auto sao = policyBit(policy, kSaoPolicyBit);
                const auto screenSpaceReflections = policyBit(
                    policy,
                    kScreenSpaceReflectionsPolicyBit);
                const auto nativeScreenSpaceMaterialPipeline = policyBit(
                    policy,
                    kNativeScreenSpaceMaterialPipelinePolicyBit);
                auto* renderer = reinterpret_cast<std::uint8_t*>(
                    moduleBase_ + kRendererConfigRva);
                const auto nativePropertyRefreshRequired =
                    nativePropertyRefreshPending_.exchange(
                        false,
                        std::memory_order_acq_rel) ||
                    (renderer[0x11CU] != 0U) != screenSpaceReflections ||
                    (renderer[0x11DU] != 0U) !=
                        nativeScreenSpaceMaterialPipeline;

                writeBoolean(renderer + 0x32U, sao);
                writeBoolean(renderer + 0x11CU, screenSpaceReflections);
                writeBoolean(
                    renderer + 0x11DU,
                    nativeScreenSpaceMaterialPipeline);

                const auto effectSync = synchronizeSaoAndSslrEffect(
                    sao,
                    screenSpaceReflections);
                screenSpaceEffectSyncPending_.store(
                    !effectSync.has_value(),
                    std::memory_order_release);

                auto nativePropertyRefreshCompleted = true;
                if (nativePropertyRefreshRequired) {
                    nativePropertyRefreshCompleted =
                        refreshNativeShaderProperties();
                    nativePropertyRefreshPending_.store(
                        !nativePropertyRefreshCompleted,
                        std::memory_order_release);
                }

                screenSpacePolicyAppliedGeneration_.store(
                    targetGeneration,
                    std::memory_order_release);
                screenSpacePolicyTaskQueued_.store(
                    false,
                    std::memory_order_release);
                screenSpacePolicyApplies_.fetch_add(
                    1U,
                    std::memory_order_relaxed);

                if (targetGeneration != previousAppliedGeneration) {
                    const auto refreshState =
                        !nativePropertyRefreshRequired ? "not-required" :
                        nativePropertyRefreshCompleted ? "completed" :
                        "deferred";
                    logging::info(
                        "Native screen-space policy applied on the F4SE main thread: SAO={}, SSR={}, nativeScreenSpaceMaterialPipeline={}, sharedSaoSsrEffect={}, shaderPropertyRefresh={}.",
                        sao,
                        screenSpaceReflections,
                        nativeScreenSpaceMaterialPipeline,
                        effectSync.value_or(false),
                        refreshState);
                }

                if (screenSpacePolicyGeneration_.load(
                        std::memory_order_acquire) != targetGeneration) {
                    requestScreenSpacePolicyApply();
                }
            }

            [[nodiscard]] std::optional<bool> synchronizeSaoAndSslrEffect(
                const bool sao,
                const bool screenSpaceReflections) noexcept
            {
                const auto* managerPointer = reinterpret_cast<
                    const std::uintptr_t*>(
                    moduleBase_ + kImageSpaceManagerPointerRva);
                if (!readableRange(managerPointer, sizeof(*managerPointer))) {
                    return std::nullopt;
                }
                std::uintptr_t manager{};
                std::memcpy(&manager, managerPointer, sizeof(manager));
                if (!manager || !readableRange(
                        reinterpret_cast<const void*>(manager), 0xBDU) ||
                    *reinterpret_cast<const std::uint8_t*>(manager + 0xBCU) ==
                        0U) {
                    return std::nullopt;
                }
                std::uintptr_t effects{};
                std::memcpy(
                    &effects,
                    reinterpret_cast<const void*>(manager + 0x18U),
                    sizeof(effects));
                constexpr std::size_t saoEffectIndex = 0x47U;
                if (!effects || !readableRange(
                        reinterpret_cast<const void*>(
                            effects + saoEffectIndex *
                                sizeof(std::uintptr_t)),
                        sizeof(std::uintptr_t))) {
                    return std::nullopt;
                }
                std::uintptr_t effect{};
                std::memcpy(
                    &effect,
                    reinterpret_cast<const void*>(
                        effects + saoEffectIndex * sizeof(std::uintptr_t)),
                    sizeof(effect));
                if (!effect || !readableRange(
                        reinterpret_cast<const void*>(effect), 0x121U) ||
                    !writableRange(
                        reinterpret_cast<const void*>(effect + 8U), 1U) ||
                    !writableRange(
                        reinterpret_cast<const void*>(effect + 0x120U),
                        1U)) {
                    return std::nullopt;
                }
                std::uintptr_t vtable{};
                std::memcpy(
                    &vtable,
                    reinterpret_cast<const void*>(effect),
                    sizeof(vtable));
                if (vtable != moduleBase_ + kSaoEffectVtableRva) {
                    if (!saoIdentityFailureLogged_) {
                        saoIdentityFailureLogged_ = true;
                        logging::critical(
                            "Native screen-space effect synchronization rejected slot 0x47 because its vtable is unexpected.");
                    }
                    return false;
                }
                writeBoolean(
                    reinterpret_cast<std::uint8_t*>(effect + 0x120U),
                    screenSpaceReflections);
                writeBoolean(
                    reinterpret_cast<std::uint8_t*>(effect + 8U),
                    sao || screenSpaceReflections);
                return true;
            }

            [[nodiscard]] bool refreshNativeShaderProperties() noexcept
            {
                const auto* registryPointer = reinterpret_cast<
                    const std::uintptr_t*>(
                    moduleBase_ + kSceneRootRegistryPointerRva);
                if (!readableRange(registryPointer, sizeof(*registryPointer))) {
                    return false;
                }
                std::uintptr_t registry{};
                std::memcpy(&registry, registryPointer, sizeof(registry));
                if (!registry) {
                    if (!sceneRegistryUnavailableLogged_.exchange(
                            true,
                            std::memory_order_acq_rel)) {
                        logging::warn(
                            "Native screen-space shader-property refresh is deferred until the scene-root registry is available.");
                    }
                    return false;
                }
                using RefreshShaderProperties = void (*)();
                const auto refresh = reinterpret_cast<RefreshShaderProperties>(
                    moduleBase_ + kShaderPropertyRefreshRva);
                refresh();
                nativePropertyRefreshes_.fetch_add(
                    1U,
                    std::memory_order_relaxed);
                return true;
            }

            std::uintptr_t moduleBase_{};
            NativePolicy activePolicy_{};
            bool contractValid_{};
            bool saoIdentityFailureLogged_{};
            std::atomic_bool started_{};
            std::atomic_bool monitorStarted_{};
            std::atomic_uint8_t requestedScreenSpacePolicy_{};
            std::atomic_bool screenSpacePolicyInitialized_{};
            std::atomic_bool screenSpacePolicyTaskQueued_{};
            std::atomic_bool screenSpaceEffectSyncPending_{ true };
            std::atomic_bool nativePropertyRefreshPending_{};
            std::atomic_bool taskInterfaceFailureLogged_{};
            std::atomic_bool sceneRegistryUnavailableLogged_{};
            std::atomic_uint64_t screenSpacePolicyGeneration_{};
            std::atomic_uint64_t screenSpacePolicyAppliedGeneration_{};
            std::atomic_uint64_t screenSpacePolicyApplies_{};
            std::atomic_uint64_t nativePropertyRefreshes_{};
            std::atomic_uint64_t policyApplications_{};
            std::mutex monitorMutex_;
            std::condition_variable_any monitorWake_;
            std::jthread monitor_;
        };
    }

    bool startNativeVisualController() noexcept
    {
        return NativeVisualController::get().start();
    }

    bool extendedWorldFarPlaneEnabled() noexcept
    {
        return control::RuntimeControl::get().extendedWorldFarPlaneEnabled();
    }

    NativeVisualControllerSnapshot nativeVisualControllerSnapshot() noexcept
    {
        return NativeVisualController::get().snapshot();
    }
}
