#include "PCH.h"

#include "renderer/DFLightCapture.h"

#include "support/Logger.h"

#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

namespace effects_10_5::renderer
{
    namespace
    {
        struct DxbcIdentity final
        {
            std::size_t bytecodeSize{};
            std::uint64_t checksumLow{};
            std::uint64_t checksumHigh{};
        };

        // FO4VR's live shadow-output permutation establishes which draw owns
        // the complete t0..t3/t5/s5/b2/b8/b12 packet.  The following 30
        // ambient permutations independently establish that the same b2[46]
        // layout carries the directional-ambient transform at b2[8..10].
        // Combining those witnesses avoids depending on an ambient permutation
        // being selected for the current material while preserving exact-DXBC
        // and live resource-shape qualification.
        constexpr std::array<DxbcIdentity, 31>
            kVerifiedDFLightPacketIdentities{
            DxbcIdentity{ 26152, 0x0C11A5D287072812ULL, 0x4846C85137430F82ULL },
            DxbcIdentity{ 13136, 0xF44BB149E2D75300ULL, 0xDC35C7AC9074E50CULL },
            DxbcIdentity{ 9204, 0x29DEFF2528EDE004ULL, 0x92F267C521611AE6ULL },
            DxbcIdentity{ 64488, 0xCDE89D2E4BBE710BULL, 0xE7AEC45ADB3306FBULL },
            DxbcIdentity{ 10156, 0x1E0592E98B4DBD0BULL, 0x587621FE5642BF42ULL },
            DxbcIdentity{ 10084, 0x5E3E32EC611CE218ULL, 0x2AC9090CFF0EC324ULL },
            DxbcIdentity{ 26072, 0x73BFCE820A935B23ULL, 0x96F2D74C6F5E32BBULL },
            DxbcIdentity{ 13208, 0xEC402C02C9646924ULL, 0xDB36D603A967B4F9ULL },
            DxbcIdentity{ 26144, 0x8B5490C6CCEF7B26ULL, 0x353DD5F3AD024365ULL },
            DxbcIdentity{ 30032, 0x9629ABAF04F2282AULL, 0x69915815D661710AULL },
            DxbcIdentity{ 7976, 0x3678A4D810EE5F2DULL, 0x87BC359F493CD250ULL },
            DxbcIdentity{ 24264, 0x884C6557BC3AC72FULL, 0xECBA42F83FF39830ULL },
            DxbcIdentity{ 7944, 0x5B04F541B6B9DE4CULL, 0x529213324BC73DC2ULL },
            DxbcIdentity{ 30932, 0x3942BAF684FA9B57ULL, 0xA40478595276F9C1ULL },
            DxbcIdentity{ 26040, 0x7AF2F752E0FFC568ULL, 0x83C5AEA261D4DEB0ULL },
            DxbcIdentity{ 26932, 0x89F857942E56736AULL, 0x752BE2314CFA988DULL },
            DxbcIdentity{ 25236, 0x3FD869BC8DB70670ULL, 0xD60173C736F542BBULL },
            DxbcIdentity{ 26860, 0x57169399F02E45A4ULL, 0xCA4BF938A7AA112BULL },
            DxbcIdentity{ 25968, 0x187F65E61F269EA5ULL, 0x7FADCEEFB7D0679FULL },
            DxbcIdentity{ 47648, 0xD15AB7194260F6A6ULL, 0x704BA3577A6E4641ULL },
            DxbcIdentity{ 9316, 0xD190294E661FFBB4ULL, 0x561F217D28F9AA69ULL },
            DxbcIdentity{ 9276, 0xBF1FEB5434E9C4C3ULL, 0xBB352B3147352BD2ULL },
            DxbcIdentity{ 10140, 0x0AB3500EE91F85C7ULL, 0x0370808698CB306BULL },
            DxbcIdentity{ 7552, 0x35A4DF7E9D1969CBULL, 0x52F4FE95BA3CE1E5ULL },
            DxbcIdentity{ 10068, 0x5B230405EB1BF4CBULL, 0x8D014A47B01EE89EULL },
            DxbcIdentity{ 31004, 0x7032D8041DD239CCULL, 0x8C63FA94AAB35135ULL },
            DxbcIdentity{ 48564, 0x4CEBFDD370943AD3ULL, 0x12529EDDAA62BFD6ULL },
            DxbcIdentity{ 8760, 0x35CCEBABA4D651DAULL, 0xCDD1600323687467ULL },
            DxbcIdentity{ 48492, 0x3912145340F96FE9ULL, 0x3B5BC34B9D9553BEULL },
            DxbcIdentity{ 12260, 0x4DD3292EF1913EF0ULL, 0x2149F90CDB976551ULL },
            DxbcIdentity{ 8832, 0xB7153000BF1F11FFULL, 0x5CAA14DF35378A08ULL },
        };
        static_assert(kVerifiedDFLightPacketIdentities.size() == 31);
        constexpr std::uint32_t kShaderTagValue = 0x44464C54U;
        constexpr UINT kGBufferFirstSlot = 0;
        constexpr UINT kCapturedResourceCount = 6;
        constexpr UINT kShadowSamplerSlot = 5;
        constexpr UINT kDFLightConstantBufferSlot = 2;
        constexpr UINT kStereoConstantBufferSlot = 8;
        constexpr UINT kCameraConstantBufferSlot = 12;
        constexpr GUID kShaderTag{
            0x8AFA69CE,
            0xCB07,
            0x47B1,
            { 0x96, 0x30, 0x53, 0x02, 0xF2, 0x0E, 0x8D, 0xA4 }
        };

        [[nodiscard]] bool matchesShader(
            const void* bytecode,
            const std::size_t bytecodeLength) noexcept
        {
            if (!bytecode || bytecodeLength < 20 ||
                std::memcmp(bytecode, "DXBC", 4) != 0) {
                return false;
            }
            std::uint64_t checksumLow{};
            std::uint64_t checksumHigh{};
            const auto* checksum =
                static_cast<const std::byte*>(bytecode) + 4;
            std::memcpy(&checksumLow, checksum, sizeof(checksumLow));
            std::memcpy(
                &checksumHigh,
                checksum + sizeof(checksumLow),
                sizeof(checksumHigh));
            for (const auto& identity : kVerifiedDFLightPacketIdentities) {
                if (bytecodeLength == identity.bytecodeSize &&
                    checksumLow == identity.checksumLow &&
                    checksumHigh == identity.checksumHigh) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] bool tagged(ID3D11PixelShader* shader) noexcept
        {
            if (!shader) {
                return false;
            }
            std::uint32_t value{};
            UINT size = sizeof(value);
            return SUCCEEDED(
                       shader->GetPrivateData(kShaderTag, &size, &value)) &&
                size == sizeof(value) && value == kShaderTagValue;
        }

        [[nodiscard]] bool texture2D(
            ID3D11ShaderResourceView* view,
            ID3D11Device* device) noexcept
        {
            if (!view || !device) {
                return false;
            }
            D3D11_SHADER_RESOURCE_VIEW_DESC viewDescription{};
            view->GetDesc(&viewDescription);
            if (viewDescription.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) {
                return false;
            }
            Microsoft::WRL::ComPtr<ID3D11Device> owner;
            view->GetDevice(owner.GetAddressOf());
            return owner.Get() == device;
        }

        [[nodiscard]] bool shadowArray(
            ID3D11ShaderResourceView* view,
            ID3D11Device* device) noexcept
        {
            if (!view || !device) {
                return false;
            }
            D3D11_SHADER_RESOURCE_VIEW_DESC viewDescription{};
            view->GetDesc(&viewDescription);
            if (viewDescription.ViewDimension !=
                D3D11_SRV_DIMENSION_TEXTURE2DARRAY ||
                viewDescription.Texture2DArray.FirstArraySlice != 0 ||
                viewDescription.Texture2DArray.ArraySize != 4) {
                return false;
            }
            Microsoft::WRL::ComPtr<ID3D11Resource> resource;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            view->GetResource(resource.GetAddressOf());
            if (!resource || FAILED(resource.As(&texture)) || !texture) {
                return false;
            }
            D3D11_TEXTURE2D_DESC description{};
            texture->GetDesc(&description);
            Microsoft::WRL::ComPtr<ID3D11Device> owner;
            texture->GetDevice(owner.GetAddressOf());
            return owner.Get() == device && description.Width == 8192 &&
                description.Height == 8192 && description.ArraySize == 4 &&
                description.SampleDesc.Count == 1 &&
                (description.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0;
        }

        [[nodiscard]] UINT bufferByteWidth(ID3D11Buffer* buffer) noexcept
        {
            if (!buffer) {
                return 0;
            }
            D3D11_BUFFER_DESC description{};
            buffer->GetDesc(&description);
            return description.ByteWidth;
        }

        [[nodiscard]] bool bufferAtLeast(
            ID3D11Buffer* buffer,
            ID3D11Device* device,
            const UINT minimumBytes) noexcept
        {
            if (!buffer || !device) {
                return false;
            }
            D3D11_BUFFER_DESC description{};
            buffer->GetDesc(&description);
            Microsoft::WRL::ComPtr<ID3D11Device> owner;
            buffer->GetDevice(owner.GetAddressOf());
            return owner.Get() == device &&
                description.ByteWidth >= minimumBytes &&
                (description.ByteWidth % 16U) == 0 &&
                (description.BindFlags & D3D11_BIND_CONSTANT_BUFFER) != 0;
        }
    }

    DFLightCapture& DFLightCapture::get() noexcept
    {
        static DFLightCapture instance;
        return instance;
    }

    bool DFLightCapture::observeShaderCreated(
        const void* bytecode,
        const std::size_t bytecodeLength,
        ID3D11PixelShader* shader) noexcept
    {
        if (!shader || !matchesShader(bytecode, bytecodeLength)) {
            return false;
        }
        if (FAILED(shader->SetPrivateData(
                kShaderTag,
                sizeof(kShaderTagValue),
                &kShaderTagValue))) {
            logging::warn(
                "Could not tag a verified FO4VR DFLight packet shader; skylighting capture remains unavailable for that object.");
            return false;
        }
        std::scoped_lock lock(mutex_);
        if (snapshot_.stage == DFLightCaptureStage::kUnavailable) {
            snapshot_.stage = DFLightCaptureStage::kShaderIdentified;
        }
        return true;
    }

    bool DFLightCapture::observeShaderBound(
        ID3D11PixelShader* shader) noexcept
    {
        const auto target = tagged(shader);
        observeShaderClassification(target);
        return target;
    }

    void DFLightCapture::observeShaderClassification(
        const bool target) noexcept
    {
        targetBound_.store(target, std::memory_order_release);
        if (!target) {
            return;
        }
        std::scoped_lock lock(mutex_);
        if (snapshot_.stage != DFLightCaptureStage::kReady) {
            snapshot_.stage = DFLightCaptureStage::kShaderBound;
        }
    }

    void DFLightCapture::captureBoundState(ID3D11DeviceContext* context) noexcept
    {
        if (!context || !targetBound_.load(std::memory_order_acquire)) {
            return;
        }

        std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>,
            kCapturedResourceCount>
            views;
        std::array<ID3D11ShaderResourceView*, kCapturedResourceCount> rawViews{};
        context->PSGetShaderResources(
            kGBufferFirstSlot,
            static_cast<UINT>(rawViews.size()),
            rawViews.data());
        for (std::size_t index = 0; index < views.size(); ++index) {
            views[index].Attach(rawViews[index]);
        }
        Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
        ID3D11SamplerState* rawSampler{};
        context->PSGetSamplers(kShadowSamplerSlot, 1, &rawSampler);
        sampler.Attach(rawSampler);

        Microsoft::WRL::ComPtr<ID3D11Buffer> dflight;
        Microsoft::WRL::ComPtr<ID3D11Buffer> stereo;
        Microsoft::WRL::ComPtr<ID3D11Buffer> camera;
        ID3D11Buffer* rawBuffer{};
        context->PSGetConstantBuffers(
            kDFLightConstantBufferSlot,
            1,
            &rawBuffer);
        dflight.Attach(rawBuffer);
        rawBuffer = nullptr;
        context->PSGetConstantBuffers(kStereoConstantBufferSlot, 1, &rawBuffer);
        stereo.Attach(rawBuffer);
        rawBuffer = nullptr;
        context->PSGetConstantBuffers(kCameraConstantBufferSlot, 1, &rawBuffer);
        camera.Attach(rawBuffer);

        Microsoft::WRL::ComPtr<ID3D11Device> device;
        context->GetDevice(device.GetAddressOf());
        D3D11_SAMPLER_DESC samplerDescription{};
        if (sampler) {
            sampler->GetDesc(&samplerDescription);
        }
        const auto albedoAccepted =
            device && texture2D(views[0].Get(), device.Get());
        const auto normalAccepted =
            device && texture2D(views[1].Get(), device.Get());
        const auto materialAccepted =
            device && texture2D(views[2].Get(), device.Get());
        const auto depthAccepted =
            device && texture2D(views[3].Get(), device.Get());
        const auto shadowAccepted =
            device && shadowArray(views[5].Get(), device.Get());
        const auto samplerAccepted = sampler &&
            D3D11_DECODE_IS_COMPARISON_FILTER(samplerDescription.Filter) &&
            samplerDescription.ComparisonFunc != D3D11_COMPARISON_NEVER;
        const auto dflightAccepted = device &&
            bufferAtLeast(dflight.Get(), device.Get(), 46U * 16U);
        const auto stereoAccepted =
            device && bufferAtLeast(stereo.Get(), device.Get(), 16U);
        const auto cameraAccepted = device &&
            bufferAtLeast(camera.Get(), device.Get(), 51U * 16U);
        const auto accepted = albedoAccepted && normalAccepted &&
            materialAccepted && depthAccepted && shadowAccepted &&
            samplerAccepted && dflightAccepted && stereoAccepted &&
            cameraAccepted;

        if (!accepted) {
            if (!firstRejectionLogged_.exchange(
                    true,
                    std::memory_order_acq_rel)) {
                logging::warn(
                    "Rejected verified FO4VR DFLight skylighting packet: qualified=[t0={},t1={},t2={},t3={},t5={},s5={},b2={},b8={},b12={}], constantBytes=[b2={},b8={},b12={}], sampler=[filter={},comparison={}].",
                    albedoAccepted,
                    normalAccepted,
                    materialAccepted,
                    depthAccepted,
                    shadowAccepted,
                    samplerAccepted,
                    dflightAccepted,
                    stereoAccepted,
                    cameraAccepted,
                    bufferByteWidth(dflight.Get()),
                    bufferByteWidth(stereo.Get()),
                    bufferByteWidth(camera.Get()),
                    static_cast<std::uint32_t>(samplerDescription.Filter),
                    static_cast<std::uint32_t>(
                        samplerDescription.ComparisonFunc));
            }
            std::scoped_lock lock(mutex_);
            if (snapshot_.stage != DFLightCaptureStage::kReady) {
                snapshot_.stage = DFLightCaptureStage::kResourcesRejected;
            }
            return;
        }
        std::scoped_lock lock(mutex_);
        snapshot_.albedo = std::move(views[0]);
        snapshot_.packedNormal = std::move(views[1]);
        snapshot_.material = std::move(views[2]);
        snapshot_.nativeDepth = std::move(views[3]);
        snapshot_.shadowArray = std::move(views[5]);
        snapshot_.shadowSampler = std::move(sampler);
        snapshot_.dflightConstants = std::move(dflight);
        snapshot_.stereoConstants = std::move(stereo);
        snapshot_.cameraConstants = std::move(camera);
        snapshot_.captureId =
            captures_.fetch_add(1, std::memory_order_relaxed) + 1;
        snapshot_.stage = DFLightCaptureStage::kReady;
        if (!firstReadyLogged_.exchange(true, std::memory_order_acq_rel)) {
            logging::info(
                "Captured verified FO4VR DFLight skylighting inputs: live shadow packet plus ambient layout witnesses qualify t0/t1/t2/t3/t5, s5, and b2/b8/b12.");
        }
    }

    DFLightCaptureSnapshot DFLightCapture::snapshot() const noexcept
    {
        std::scoped_lock lock(mutex_);
        return snapshot_;
    }
}
