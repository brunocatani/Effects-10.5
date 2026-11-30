#include "PCH.h"

#include "renderer/WaterShaderProbe.h"

#include "support/Logger.h"

#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <array>
#include <cstring>

namespace effects_10_5::renderer
{
    namespace
    {
        constexpr std::uint32_t kMaximumCaptureAttempts = 512;
        constexpr std::uint32_t kWaterReflectionDescriptorFlag = 1U << 2U;
        constexpr std::uint32_t kContractReflectionTexture = 1U << 0U;
        constexpr std::uint32_t kContractRefractionTexture = 1U << 1U;
        constexpr std::uint32_t kContractCubemapTexture = 1U << 2U;
        constexpr std::uint32_t kContractReflectionSampler = 1U << 3U;
        constexpr std::uint32_t kContractCubemapSampler = 1U << 4U;
        constexpr std::uint32_t kContractReflectionColor = 1U << 5U;
        constexpr std::uint32_t kContractFresnel = 1U << 6U;
        constexpr std::uint32_t kContractWaterParameters = 1U << 7U;
        constexpr std::uint32_t kContractPerTechnique = 1U << 8U;
        constexpr std::uint32_t kContractPerMaterial = 1U << 9U;
        constexpr std::uint32_t kContractPerGeometry = 1U << 10U;
        constexpr std::uint32_t kCompleteContract =
            kContractReflectionTexture | kContractRefractionTexture |
            kContractCubemapTexture | kContractReflectionSampler |
            kContractCubemapSampler | kContractReflectionColor |
            kContractFresnel | kContractWaterParameters |
            kContractPerTechnique | kContractPerMaterial |
            kContractPerGeometry;

        struct DxbcIdentity final
        {
            std::uint32_t size{};
            std::uint64_t checksumLow{};
            std::uint64_t checksumHigh{};
            std::uint32_t descriptor{};
        };

        // Complete unique Water PS identity set from the authoritative
        // Fallout4VR 1.2.72 Shaders012_VR.fxp. The 38 identities cover all
        // 92 descriptor slots. Aliased descriptors share identical DXBC.
        constexpr std::array kWaterShaderIdentities{
            DxbcIdentity{ 6752U, 0x686FE5D52FB16737ULL, 0x3842037E57610E18ULL, 0x00000000U },
            DxbcIdentity{ 7928U, 0x54B21151D6AC7668ULL, 0xFD88EBC1439FEF47ULL, 0x0000001CU },
            DxbcIdentity{ 7300U, 0xAC9C9B18FFB275C4ULL, 0x57C5788437C3498BULL, 0x0000003CU },
            DxbcIdentity{ 8272U, 0x5ECCBF76FB716B30ULL, 0xB868F2BD48B3E46FULL, 0x0000005EU },
            DxbcIdentity{ 7644U, 0xA00CC6E0869844C5ULL, 0x7C500CD54F3D97E4ULL, 0x0000007EU },
            DxbcIdentity{ 6648U, 0x071141F5877781DBULL, 0x36E75DECFC87598EULL, 0x0000009FU },
            DxbcIdentity{ 6020U, 0x3E0CE37949D400E2ULL, 0x712E174CAFCB70CAULL, 0x000000BFU },
            DxbcIdentity{ 5748U, 0xFF4D8524C5C66B52ULL, 0xD9D8C49C05C3576AULL, 0x00000200U },
            DxbcIdentity{ 8228U, 0x00B124E8E6317B53ULL, 0xF27F3D6104F357A5ULL, 0x0000021CU },
            DxbcIdentity{ 7600U, 0xE597C05CF188EA99ULL, 0x66F1715EE4EBBC6AULL, 0x0000023CU },
            DxbcIdentity{ 5040U, 0x9DBD6E1A6C1DAC6BULL, 0xDCBF6F9C34BE9334ULL, 0x00000242U },
            DxbcIdentity{ 8572U, 0x18E22CFC9B669BB4ULL, 0x41B51DE649FF893DULL, 0x0000025EU },
            DxbcIdentity{ 7944U, 0xB813762B0261CAB9ULL, 0x245B86DEBF80A6C9ULL, 0x0000027EU },
            DxbcIdentity{ 6948U, 0xE15B9AE4E5D74648ULL, 0x8B146053A1C39D34ULL, 0x0000029FU },
            DxbcIdentity{ 6320U, 0x0EDAB1B7E31D9F3BULL, 0x9AB2C0D34458CF2BULL, 0x000002BFU },
            DxbcIdentity{ 3292U, 0x9F293774A05FB24AULL, 0x00F4FD240E163FBFULL, 0x00001002U },
            DxbcIdentity{ 3636U, 0x7F9053569D874A96ULL, 0xB04C0CF06C3F233EULL, 0x0000105EU },
            DxbcIdentity{ 3316U, 0xCF0E3CD22798EBCFULL, 0x5F2CD30A05183493ULL, 0x0000109FU },
            DxbcIdentity{ 3592U, 0xDBBEB7D250EA3D20ULL, 0xCC499C84E765133BULL, 0x0000121EU },
            DxbcIdentity{ 3936U, 0xA34DEEC7CAEB1335ULL, 0xF4D9A6A1551422C7ULL, 0x0000125EU },
            DxbcIdentity{ 3616U, 0x7B9B7A7A63576DDEULL, 0xD9A4C46941660E34ULL, 0x00001A8FU },
            DxbcIdentity{ 2900U, 0x58C82EBD2096FCD5ULL, 0x9FAC7D4A3667E898ULL, 0x00002002U },
            DxbcIdentity{ 2628U, 0x1FE5F974B908FF0DULL, 0x214934BD0CD6BB28ULL, 0x00003002U },
            DxbcIdentity{ 3060U, 0x61B7465AFF6E50F2ULL, 0x8789513816EE8CC6ULL, 0x00004002U },
            DxbcIdentity{ 3060U, 0x108859E6577FDAF4ULL, 0x8C5C2AF31DD44681ULL, 0x00006002U },
            DxbcIdentity{ 3060U, 0x025332FD4A43D307ULL, 0x721582D5EC596B64ULL, 0x00008002U },
            DxbcIdentity{ 2788U, 0x4D5B01E1306CFFB9ULL, 0xF06EE18C354CCC57ULL, 0x00009000U },
            DxbcIdentity{ 4200U, 0x226F292A8BBE2492ULL, 0xD0D1E4F76ED969EFULL, 0x00009200U },
            DxbcIdentity{ 3060U, 0xBBEAB5D743AF4683ULL, 0x4B2745A4EC3D29A0ULL, 0x0000A002U },
            DxbcIdentity{ 3060U, 0xC1F3E23244D74173ULL, 0xEDC72777A17B319BULL, 0x0000C002U },
            DxbcIdentity{ 3600U, 0x4768583F9A357744ULL, 0x3B668B28D96F40F0ULL, 0x00010000U },
            DxbcIdentity{ 3340U, 0xBE11FDF3E65403E0ULL, 0x4C626A12B5D21A4BULL, 0x00010200U },
            DxbcIdentity{ 3948U, 0x7057B9787C6F9966ULL, 0xF7C238CF08E8A8C6ULL, 0x00010204U },
            DxbcIdentity{ 384U, 0xAE50130FF5444E99ULL, 0xB8E0C5E6E5B27A18ULL, 0x00012000U },
            DxbcIdentity{ 384U, 0xC712DBA530E5F47CULL, 0x91673D198F65AD2CULL, 0x00014000U },
            DxbcIdentity{ 2496U, 0x0D5CBCC4942B62C4ULL, 0x32E14193BD24D6B3ULL, 0x00018010U },
            DxbcIdentity{ 384U, 0x788D90D51AA2E05FULL, 0x1006906ACC8381C1ULL, 0x00019010U },
            DxbcIdentity{ 7052U, 0x8771C152AE865F41ULL, 0x13C3DAD90A911FD4ULL, 0x00020204U },
        };
        static_assert(kWaterShaderIdentities.size() == 38);

        [[nodiscard]] const DxbcIdentity* waterIdentity(
            const void* bytecode,
            const std::size_t bytecodeLength) noexcept
        {
            if (!bytecode || bytecodeLength < 20 ||
                std::memcmp(bytecode, "DXBC", 4) != 0) {
                return nullptr;
            }
            std::uint64_t checksumLow{};
            std::uint64_t checksumHigh{};
            const auto* checksum = static_cast<const std::byte*>(
                bytecode) + 4;
            std::memcpy(&checksumLow, checksum, sizeof(checksumLow));
            std::memcpy(
                &checksumHigh,
                checksum + sizeof(checksumLow),
                sizeof(checksumHigh));
            for (const auto& identity : kWaterShaderIdentities) {
                if (bytecodeLength == identity.size &&
                    checksumLow == identity.checksumLow &&
                    checksumHigh == identity.checksumHigh) {
                    return &identity;
                }
            }
            return nullptr;
        }

        [[nodiscard]] const DxbcIdentity* waterIdentity(
            const std::uint32_t descriptor) noexcept
        {
            for (const auto& identity : kWaterShaderIdentities) {
                if (identity.descriptor == descriptor) {
                    return &identity;
                }
            }
            return nullptr;
        }

        struct ShaderContract final
        {
            std::uint32_t reflectionSlot{ 0 };
            std::uint32_t refractionSlot{ 1 };
            std::uint32_t cubemapSlot{ 3 };
            std::uint32_t perTechniqueSlot{ 0 };
            std::uint32_t perMaterialSlot{ 1 };
            std::uint32_t perGeometrySlot{ 2 };
            bool reflectionTexture{};
            bool refractionTexture{};
            bool cubemapTexture{};
            bool reflectionSampler{};
            bool cubemapSampler{};
            bool reflectionColor{};
            bool fresnel{};
            bool waterParameters{};
            bool perTechnique{};
            bool perMaterial{};
            bool perGeometry{};

            [[nodiscard]] std::uint32_t flags() const noexcept
            {
                return (reflectionTexture ?
                            kContractReflectionTexture : 0U) |
                    (refractionTexture ? kContractRefractionTexture : 0U) |
                    (cubemapTexture ? kContractCubemapTexture : 0U) |
                    (reflectionSampler ?
                            kContractReflectionSampler : 0U) |
                    (cubemapSampler ? kContractCubemapSampler : 0U) |
                    (reflectionColor ? kContractReflectionColor : 0U) |
                    (fresnel ? kContractFresnel : 0U) |
                    (waterParameters ? kContractWaterParameters : 0U) |
                    (perTechnique ? kContractPerTechnique : 0U) |
                    (perMaterial ? kContractPerMaterial : 0U) |
                    (perGeometry ? kContractPerGeometry : 0U);
            }

            [[nodiscard]] bool accepted() const noexcept
            {
                return waterParameters && reflectionColor && fresnel;
            }

            [[nodiscard]] bool complete() const noexcept
            {
                return flags() == kCompleteContract;
            }
        };

        [[nodiscard]] bool same(const char* left, const char* right) noexcept
        {
            return left && right && _stricmp(left, right) == 0;
        }

        [[nodiscard]] bool startsWith(
            const char* value,
            const char* prefix) noexcept
        {
            if (!value || !prefix) {
                return false;
            }
            return _strnicmp(value, prefix, std::strlen(prefix)) == 0;
        }

        [[nodiscard]] bool contains(
            const char* value,
            const char* token) noexcept
        {
            if (!value || !token) {
                return false;
            }
            const auto valueLength = std::strlen(value);
            const auto tokenLength = std::strlen(token);
            if (tokenLength == 0 || tokenLength > valueLength) {
                return false;
            }
            for (std::size_t index = 0;
                 index + tokenLength <= valueLength;
                 ++index) {
                if (_strnicmp(value + index, token, tokenLength) == 0) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] bool inspectShader(
            const void* bytecode,
            const std::size_t bytecodeLength,
            ShaderContract& contract) noexcept
        {
            contract = {};
            if (!bytecode || bytecodeLength < 20 ||
                std::memcmp(bytecode, "DXBC", 4) != 0) {
                return false;
            }

            Microsoft::WRL::ComPtr<ID3D11ShaderReflection> reflection;
            if (FAILED(D3DReflect(
                    bytecode,
                    bytecodeLength,
                    IID_PPV_ARGS(reflection.GetAddressOf()))) ||
                !reflection) {
                return false;
            }
            D3D11_SHADER_DESC shaderDescription{};
            if (FAILED(reflection->GetDesc(&shaderDescription)) ||
                D3D11_SHVER_GET_TYPE(shaderDescription.Version) !=
                    D3D11_SHVER_PIXEL_SHADER) {
                return false;
            }

            for (UINT index = 0;
                 index < shaderDescription.BoundResources;
                 ++index) {
                D3D11_SHADER_INPUT_BIND_DESC binding{};
                if (FAILED(reflection->GetResourceBindingDesc(
                        index,
                        &binding)) ||
                    !binding.Name) {
                    continue;
                }
                if (contains(binding.Name, "Reflection") &&
                    !contains(binding.Name, "Sampler") &&
                    !contains(binding.Name, "Refraction") &&
                    binding.Type == D3D_SIT_TEXTURE &&
                    binding.Dimension == D3D_SRV_DIMENSION_TEXTURE2D) {
                    contract.reflectionTexture = true;
                    contract.reflectionSlot = binding.BindPoint;
                } else if (contains(binding.Name, "Refraction") &&
                    binding.Type == D3D_SIT_TEXTURE &&
                    binding.Dimension == D3D_SRV_DIMENSION_TEXTURE2D) {
                    contract.refractionTexture = true;
                    contract.refractionSlot = binding.BindPoint;
                } else if (binding.Type == D3D_SIT_TEXTURE &&
                    binding.Dimension == D3D_SRV_DIMENSION_TEXTURECUBE) {
                    contract.cubemapTexture = true;
                    contract.cubemapSlot = binding.BindPoint;
                } else if (contains(binding.Name, "Reflection") &&
                    binding.Type == D3D_SIT_SAMPLER) {
                    contract.reflectionSampler = true;
                } else if (contains(binding.Name, "Cube") &&
                    binding.Type == D3D_SIT_SAMPLER) {
                    contract.cubemapSampler = true;
                } else if (same(binding.Name, "PerTechnique") &&
                    binding.Type == D3D_SIT_CBUFFER) {
                    contract.perTechnique = true;
                    contract.perTechniqueSlot = binding.BindPoint;
                } else if (same(binding.Name, "PerMaterial") &&
                    binding.Type == D3D_SIT_CBUFFER) {
                    contract.perMaterial = true;
                    contract.perMaterialSlot = binding.BindPoint;
                } else if (same(binding.Name, "PerGeometry") &&
                    binding.Type == D3D_SIT_CBUFFER) {
                    contract.perGeometry = true;
                    contract.perGeometrySlot = binding.BindPoint;
                }
            }

            for (UINT bufferIndex = 0;
                 bufferIndex < shaderDescription.ConstantBuffers;
                 ++bufferIndex) {
                auto* buffer = reflection->GetConstantBufferByIndex(
                    bufferIndex);
                D3D11_SHADER_BUFFER_DESC bufferDescription{};
                if (!buffer || FAILED(buffer->GetDesc(
                                   &bufferDescription))) {
                    continue;
                }
                for (UINT variableIndex = 0;
                     variableIndex < bufferDescription.Variables;
                     ++variableIndex) {
                    auto* variable = buffer->GetVariableByIndex(
                        variableIndex);
                    D3D11_SHADER_VARIABLE_DESC variableDescription{};
                    if (!variable || FAILED(variable->GetDesc(
                                       &variableDescription)) ||
                        !variableDescription.Name) {
                        continue;
                    }
                    contract.reflectionColor |= same(
                        variableDescription.Name,
                        "ReflectionColor");
                    contract.fresnel |= same(
                        variableDescription.Name,
                        "FresnelRI");
                    contract.waterParameters |= startsWith(
                        variableDescription.Name,
                        "WaterParams");
                }
            }
            return contract.accepted();
        }

        struct TextureDescription final
        {
            std::uint32_t viewDimension{};
            std::uint32_t format{};
            std::uint32_t width{};
            std::uint32_t height{};
            std::uint32_t arraySize{};
            bool accepted{};
        };

        [[nodiscard]] TextureDescription describe(
            ID3D11ShaderResourceView* view) noexcept
        {
            TextureDescription result{};
            if (!view) {
                return result;
            }
            D3D11_SHADER_RESOURCE_VIEW_DESC viewDescription{};
            view->GetDesc(&viewDescription);
            result.viewDimension = static_cast<std::uint32_t>(
                viewDescription.ViewDimension);
            result.format = static_cast<std::uint32_t>(
                viewDescription.Format);
            Microsoft::WRL::ComPtr<ID3D11Resource> resource;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            view->GetResource(resource.GetAddressOf());
            if (!resource || FAILED(resource.As(&texture)) || !texture) {
                return result;
            }
            D3D11_TEXTURE2D_DESC description{};
            texture->GetDesc(&description);
            result.width = description.Width;
            result.height = description.Height;
            result.arraySize = description.ArraySize;
            result.accepted = description.Width != 0 &&
                description.Height != 0 &&
                (description.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0;
            return result;
        }

        [[nodiscard]] TextureDescription describe(
            ID3D11RenderTargetView* view) noexcept
        {
            TextureDescription result{};
            if (!view) {
                return result;
            }
            D3D11_RENDER_TARGET_VIEW_DESC viewDescription{};
            view->GetDesc(&viewDescription);
            result.viewDimension = static_cast<std::uint32_t>(
                viewDescription.ViewDimension);
            result.format = static_cast<std::uint32_t>(
                viewDescription.Format);
            Microsoft::WRL::ComPtr<ID3D11Resource> resource;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            view->GetResource(resource.GetAddressOf());
            if (!resource || FAILED(resource.As(&texture)) || !texture) {
                return result;
            }
            D3D11_TEXTURE2D_DESC description{};
            texture->GetDesc(&description);
            result.width = description.Width;
            result.height = description.Height;
            result.arraySize = description.ArraySize;
            result.accepted = description.Width != 0 &&
                description.Height != 0 &&
                (description.BindFlags & D3D11_BIND_RENDER_TARGET) != 0;
            return result;
        }

        [[nodiscard]] std::uint32_t bufferSize(
            ID3D11Buffer* buffer) noexcept
        {
            if (!buffer) {
                return 0;
            }
            D3D11_BUFFER_DESC description{};
            buffer->GetDesc(&description);
            return description.ByteWidth;
        }

        [[nodiscard]] bool isColorOutputFormat(
            const std::uint32_t format) noexcept
        {
            switch (static_cast<DXGI_FORMAT>(format)) {
            case DXGI_FORMAT_R32G32B32A32_FLOAT:
            case DXGI_FORMAT_R32G32B32A32_UINT:
            case DXGI_FORMAT_R32G32B32A32_SINT:
            case DXGI_FORMAT_R32G32B32_FLOAT:
            case DXGI_FORMAT_R32G32B32_UINT:
            case DXGI_FORMAT_R32G32B32_SINT:
            case DXGI_FORMAT_R16G16B16A16_FLOAT:
            case DXGI_FORMAT_R16G16B16A16_UNORM:
            case DXGI_FORMAT_R16G16B16A16_UINT:
            case DXGI_FORMAT_R16G16B16A16_SNORM:
            case DXGI_FORMAT_R16G16B16A16_SINT:
            case DXGI_FORMAT_R10G10B10A2_UNORM:
            case DXGI_FORMAT_R10G10B10A2_UINT:
            case DXGI_FORMAT_R11G11B10_FLOAT:
            case DXGI_FORMAT_R8G8B8A8_UNORM:
            case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            case DXGI_FORMAT_R8G8B8A8_UINT:
            case DXGI_FORMAT_R8G8B8A8_SNORM:
            case DXGI_FORMAT_R8G8B8A8_SINT:
            case DXGI_FORMAT_R9G9B9E5_SHAREDEXP:
            case DXGI_FORMAT_B8G8R8A8_UNORM:
            case DXGI_FORMAT_B8G8R8X8_UNORM:
            case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
                return true;
            default:
                return false;
            }
        }
    }

    WaterShaderProbe& WaterShaderProbe::get() noexcept
    {
        static WaterShaderProbe instance;
        return instance;
    }

    bool WaterShaderProbe::observeShaderCreated(
        const void* bytecode,
        const std::size_t bytecodeLength,
        std::uint32_t& exactDescriptor) noexcept
    {
        exactDescriptor = kUnknownDescriptor;
        const auto* identity = waterIdentity(bytecode, bytecodeLength);
        ShaderContract contract{};
        const auto reflected = inspectShader(
            bytecode,
            bytecodeLength,
            contract);
        if (!identity && !reflected) {
            return false;
        }
        if (identity) {
            exactDescriptor = identity->descriptor;
        }

        std::uint64_t checksumLow{};
        std::uint64_t checksumHigh{};
        const auto* checksum = static_cast<const std::byte*>(bytecode) + 4;
        std::memcpy(&checksumLow, checksum, sizeof(checksumLow));
        std::memcpy(
            &checksumHigh,
            checksum + sizeof(checksumLow),
            sizeof(checksumHigh));
        {
            std::scoped_lock lock(mutex_);
            ++snapshot_.shaderMatches;
            snapshot_.checksumLow = checksumLow;
            snapshot_.checksumHigh = checksumHigh;
            snapshot_.bytecodeSize = static_cast<std::uint32_t>(
                bytecodeLength);
            snapshot_.descriptor = identity ? identity->descriptor : 0U;
            snapshot_.contractFlags = contract.flags();
            snapshot_.exactIdentity = identity != nullptr;
            snapshot_.completeContract = contract.complete();
            snapshot_.reflectionSlot = contract.reflectionSlot;
            snapshot_.refractionSlot = contract.refractionSlot;
            snapshot_.cubemapSlot = contract.cubemapSlot;
            snapshot_.perTechniqueSlot = contract.perTechniqueSlot;
            snapshot_.perMaterialSlot = contract.perMaterialSlot;
            snapshot_.perGeometrySlot = contract.perGeometrySlot;
            if (snapshot_.stage == WaterShaderProbeStage::kUnavailable) {
                snapshot_.stage = WaterShaderProbeStage::kShaderIdentified;
            }
        }
        statusSerial_.fetch_add(1, std::memory_order_release);
        return true;
    }

    void WaterShaderProbe::observeShaderClassification(
        const bool target,
        const std::uint32_t exactDescriptor) noexcept
    {
        activeDescriptor_.store(
            target ? exactDescriptor : kUnknownDescriptor,
            std::memory_order_release);
        targetBound_.store(target, std::memory_order_release);
        if (!target) {
            return;
        }
        {
            std::scoped_lock lock(mutex_);
            ++snapshot_.shaderBinds;
            if (!ready_.load(std::memory_order_acquire)) {
                if (const auto* identity = waterIdentity(exactDescriptor)) {
                    snapshot_.checksumLow = identity->checksumLow;
                    snapshot_.checksumHigh = identity->checksumHigh;
                    snapshot_.bytecodeSize = identity->size;
                    snapshot_.descriptor = identity->descriptor;
                    snapshot_.exactIdentity = true;
                } else {
                    snapshot_.descriptor = 0;
                    snapshot_.exactIdentity = false;
                }
            }
            if (snapshot_.stage != WaterShaderProbeStage::kReady) {
                snapshot_.stage = WaterShaderProbeStage::kShaderBound;
            }
        }
        statusSerial_.fetch_add(1, std::memory_order_release);
    }

    void WaterShaderProbe::captureBoundState(
        ID3D11DeviceContext* context,
        const WaterDrawFamily family,
        const std::uint32_t primaryCount,
        const std::uint32_t instanceCount) noexcept
    {
        if (!context || ready_.load(std::memory_order_acquire) ||
            !targetBound_.load(std::memory_order_acquire) ||
            captureAttempts_.fetch_add(1, std::memory_order_relaxed) >=
                kMaximumCaptureAttempts) {
            return;
        }
        auto expected = false;
        if (!captureInProgress_.compare_exchange_strong(
                expected,
                true,
                std::memory_order_acq_rel)) {
            return;
        }

        WaterShaderProbeSnapshot current;
        const auto activeDescriptor = activeDescriptor_.load(
            std::memory_order_acquire);
        const auto* activeIdentity = waterIdentity(activeDescriptor);
        {
            std::scoped_lock lock(mutex_);
            current = snapshot_;
            ++snapshot_.drawAttempts;
        }

        const std::array resourceSlots{
            current.reflectionSlot,
            current.refractionSlot,
            current.cubemapSlot,
        };
        std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, 3>
            resources;
        for (std::size_t index = 0; index < resources.size(); ++index) {
            ID3D11ShaderResourceView* raw{};
            context->PSGetShaderResources(resourceSlots[index], 1, &raw);
            resources[index].Attach(raw);
        }
        const std::array bufferSlots{
            current.perTechniqueSlot,
            current.perMaterialSlot,
            current.perGeometrySlot,
        };
        std::array<Microsoft::WRL::ComPtr<ID3D11Buffer>, 3> buffers;
        for (std::size_t index = 0; index < buffers.size(); ++index) {
            ID3D11Buffer* raw{};
            context->PSGetConstantBuffers(bufferSlots[index], 1, &raw);
            buffers[index].Attach(raw);
        }
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> output;
        ID3D11RenderTargetView* rawOutput{};
        context->OMGetRenderTargets(1, &rawOutput, nullptr);
        output.Attach(rawOutput);

        const auto reflection = describe(resources[0].Get());
        const auto refraction = describe(resources[1].Get());
        const auto cubemap = describe(resources[2].Get());
        const auto destination = describe(output.Get());
        // Water also owns depth, mask, SSR, and motion-vector passes. Only a
        // stereo draw into a three- or four-channel color target can be the
        // visible water composition that this probe is intended to identify.
        const auto perTechniqueBytes = bufferSize(buffers[0].Get());
        const auto perMaterialBytes = bufferSize(buffers[1].Get());
        const auto perGeometryBytes = bufferSize(buffers[2].Get());
        constexpr std::uint32_t kWaterMaterialBytes = 14U * 16U;
        constexpr std::uint32_t kWaterGeometryBytes = 10U * 16U;
        const auto accepted = activeIdentity &&
            (activeIdentity->descriptor & kWaterReflectionDescriptorFlag) !=
                0U &&
            activeIdentity->size > 384U &&
            instanceCount >= 2 &&
            destination.accepted &&
            isColorOutputFormat(destination.format) &&
            perTechniqueBytes != 0 &&
            perMaterialBytes >= kWaterMaterialBytes &&
            perGeometryBytes >= kWaterGeometryBytes;

        {
            std::scoped_lock lock(mutex_);
            snapshot_.drawFamily = family;
            snapshot_.primaryCount = primaryCount;
            snapshot_.instanceCount = instanceCount;
            snapshot_.reflectionViewDimension = reflection.viewDimension;
            snapshot_.reflectionFormat = reflection.format;
            snapshot_.reflectionWidth = reflection.width;
            snapshot_.reflectionHeight = reflection.height;
            snapshot_.reflectionArraySize = reflection.arraySize;
            snapshot_.cubemapViewDimension = cubemap.viewDimension;
            snapshot_.cubemapFormat = cubemap.format;
            snapshot_.cubemapWidth = cubemap.width;
            snapshot_.cubemapHeight = cubemap.height;
            snapshot_.cubemapArraySize = cubemap.arraySize;
            snapshot_.outputViewDimension = destination.viewDimension;
            snapshot_.outputFormat = destination.format;
            snapshot_.outputWidth = destination.width;
            snapshot_.outputHeight = destination.height;
            snapshot_.outputArraySize = destination.arraySize;
            snapshot_.perTechniqueBytes = perTechniqueBytes;
            snapshot_.perMaterialBytes = perMaterialBytes;
            snapshot_.perGeometryBytes = perGeometryBytes;
            if (accepted) {
                snapshot_.checksumLow = activeIdentity->checksumLow;
                snapshot_.checksumHigh = activeIdentity->checksumHigh;
                snapshot_.bytecodeSize = activeIdentity->size;
                snapshot_.descriptor = activeIdentity->descriptor;
                snapshot_.exactIdentity = true;
                ++snapshot_.captures;
                snapshot_.stage = WaterShaderProbeStage::kReady;
            } else {
                ++snapshot_.resourceRejections;
                snapshot_.stage = WaterShaderProbeStage::kResourcesRejected;
            }
        }
        if (accepted) {
            ready_.store(true, std::memory_order_release);
        }
        captureInProgress_.store(false, std::memory_order_release);
        statusSerial_.fetch_add(1, std::memory_order_release);
    }

    WaterShaderProbeSnapshot WaterShaderProbe::snapshot() const noexcept
    {
        std::scoped_lock lock(mutex_);
        return snapshot_;
    }

    void WaterShaderProbe::reportStatus() noexcept
    {
        const auto serial = statusSerial_.load(std::memory_order_acquire);
        if (serial == reportedSerial_) {
            return;
        }
        const auto current = snapshot();
        logging::info(
            "FO4VR water shader probe: stage={}, matches={}, binds={}, draws={}, captures={}, rejections={}, dxbc={}/0x{:016X}{:016X}, descriptor=0x{:08X}, exact={}, contract=0x{:03X}/complete={}, slots=[reflection={},refraction={},cubemap={},b0={},b1={},b2={}], reflection=[view={},format={},{}x{},array={}], cubemap=[view={},format={},{}x{},array={}], output=[view={},format={},{}x{},array={}], constantBytes=[{},{},{}], draw=[family={},primary={},instances={}].",
            static_cast<std::uint32_t>(current.stage),
            current.shaderMatches,
            current.shaderBinds,
            current.drawAttempts,
            current.captures,
            current.resourceRejections,
            current.bytecodeSize,
            current.checksumHigh,
            current.checksumLow,
            current.descriptor,
            current.exactIdentity,
            current.contractFlags,
            current.completeContract,
            current.reflectionSlot,
            current.refractionSlot,
            current.cubemapSlot,
            current.perTechniqueSlot,
            current.perMaterialSlot,
            current.perGeometrySlot,
            current.reflectionViewDimension,
            current.reflectionFormat,
            current.reflectionWidth,
            current.reflectionHeight,
            current.reflectionArraySize,
            current.cubemapViewDimension,
            current.cubemapFormat,
            current.cubemapWidth,
            current.cubemapHeight,
            current.cubemapArraySize,
            current.outputViewDimension,
            current.outputFormat,
            current.outputWidth,
            current.outputHeight,
            current.outputArraySize,
            current.perTechniqueBytes,
            current.perMaterialBytes,
            current.perGeometryBytes,
            static_cast<std::uint32_t>(current.drawFamily),
            current.primaryCount,
            current.instanceCount);
        reportedSerial_ = serial;
    }
}
