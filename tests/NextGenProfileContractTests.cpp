#include <DirectXTex.h>
#include <Effects11/d3dx11effect.h>
#include <Windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include "renderer/EffectsExecutor.h"
#include "renderer/EffectsHelperShaders.h"
#include "renderer/R11G11B10.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#ifndef EFFECTS_10_5_PROFILE_ROOT
#error EFFECTS_10_5_PROFILE_ROOT must identify the checked profile payload
#endif

namespace
{
    using Section = std::unordered_map<std::string, std::string>;
    using IniFile = std::unordered_map<std::string, Section>;

    [[noreturn]] void fail(const std::string& message)
    {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }

    void require(const bool condition, const std::string& message)
    {
        if (!condition) {
            fail(message);
        }
    }

    [[nodiscard]] std::string trim(std::string value)
    {
        const auto notSpace = [](const unsigned char character) {
            return std::isspace(character) == 0;
        };
        value.erase(value.begin(),
            std::find_if(value.begin(), value.end(), notSpace));
        value.erase(
            std::find_if(value.rbegin(), value.rend(), notSpace).base(),
            value.end());
        return value;
    }

    [[nodiscard]] std::string readText(
        const std::filesystem::path& path)
    {
        std::ifstream stream(path, std::ios::binary | std::ios::ate);
        require(stream.is_open(), "Could not open " + path.string());
        const auto length = stream.tellg();
        require(length >= 0, "Could not size " + path.string());
        std::string text(static_cast<std::size_t>(length), '\0');
        stream.seekg(0, std::ios::beg);
        require(stream.read(text.data(), length).good(),
            "Could not read " + path.string());
        return text;
    }

    [[nodiscard]] IniFile readIni(const std::filesystem::path& path)
    {
        std::ifstream stream(path);
        require(stream.is_open(), "Could not open INI " + path.string());

        IniFile result;
        std::string section;
        std::string line;
        while (std::getline(stream, line)) {
            line = trim(line);
            if (line.empty() || line.front() == ';' || line.front() == '#') {
                continue;
            }
            if (line.front() == '[' && line.back() == ']') {
                section = trim(line.substr(1, line.size() - 2));
                continue;
            }
            const auto separator = line.find('=');
            if (section.empty() || separator == std::string::npos) {
                continue;
            }
            result[section][trim(line.substr(0, separator))] =
                trim(line.substr(separator + 1));
        }
        return result;
    }

    [[nodiscard]] const std::string& iniValue(
        const IniFile& ini,
        const std::string& section,
        const std::string& key)
    {
        const auto sectionIt = ini.find(section);
        require(sectionIt != ini.end(), "Missing INI section [" + section + "]");
        const auto valueIt = sectionIt->second.find(key);
        require(valueIt != sectionIt->second.end(),
            "Missing INI value [" + section + "] " + key);
        return valueIt->second;
    }

    [[nodiscard]] bool iniBool(
        const IniFile& ini,
        const std::string& section,
        const std::string& key)
    {
        auto value = iniValue(ini, section, key);
        std::transform(value.begin(), value.end(), value.begin(),
            [](const unsigned char character) {
                return static_cast<char>(std::tolower(character));
            });
        require(value == "true" || value == "false",
            "Invalid boolean INI value [" + section + "] " + key);
        return value == "true";
    }

    [[nodiscard]] int iniInteger(
        const IniFile& ini,
        const std::string& section,
        const std::string& key)
    {
        const auto& value = iniValue(ini, section, key);
        std::size_t consumed = 0;
        const auto parsed = std::stoi(value, &consumed);
        require(consumed == value.size(),
            "Invalid integer INI value [" + section + "] " + key);
        return parsed;
    }

    class RootedInclude final : public ID3DInclude
    {
    public:
        explicit RootedInclude(std::filesystem::path root) :
            root_(std::move(root))
        {}

        HRESULT __stdcall Open(
            D3D_INCLUDE_TYPE,
            LPCSTR fileName,
            LPCVOID,
            LPCVOID* data,
            UINT* byteCount) override
        {
            if (!fileName || !data || !byteCount) {
                return E_INVALIDARG;
            }
            const auto path = root_ / fileName;
            std::ifstream stream(path, std::ios::binary | std::ios::ate);
            if (!stream.is_open()) {
                return E_FAIL;
            }
            const auto length = stream.tellg();
            if (length < 0 ||
                static_cast<std::uint64_t>(length) > MAXUINT) {
                return E_FAIL;
            }
            auto* buffer = new (std::nothrow) char[
                static_cast<std::size_t>(length)];
            if (!buffer) {
                return E_OUTOFMEMORY;
            }
            stream.seekg(0, std::ios::beg);
            if (!stream.read(buffer, length)) {
                delete[] buffer;
                return E_FAIL;
            }
            *data = buffer;
            *byteCount = static_cast<UINT>(length);
            return S_OK;
        }

        HRESULT __stdcall Close(LPCVOID data) override
        {
            delete[] static_cast<const char*>(data);
            return S_OK;
        }

    private:
        std::filesystem::path root_;
    };

    [[nodiscard]] Microsoft::WRL::ComPtr<ID3D11Device> createWarpDevice()
    {
        constexpr D3D_FEATURE_LEVEL featureLevels[]{
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0,
        };
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        D3D_FEATURE_LEVEL selected{};
        auto result = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            0,
            featureLevels,
            static_cast<UINT>(std::size(featureLevels)),
            D3D11_SDK_VERSION,
            device.GetAddressOf(),
            &selected,
            nullptr);
        require(SUCCEEDED(result) && device,
            "Could not create the deterministic WARP reflection device");
        require(selected >= D3D_FEATURE_LEVEL_11_0,
            "FX11 profile validation requires feature level 11.0");
        return device;
    }

    [[nodiscard]] Microsoft::WRL::ComPtr<ID3DX11Effect> compileEffect(
        ID3D11Device* device,
        const std::filesystem::path& fxRoot,
        const std::string& fileName)
    {
        const auto path = fxRoot / fileName;
        const auto source = readText(path);
        RootedInclude include(fxRoot);
        constexpr D3D_SHADER_MACRO macros[]{
            { "E_CC_PALETTE", "1" },
            { "E_CC_PROCEDURAL", "1" },
            { nullptr, nullptr },
        };
        Microsoft::WRL::ComPtr<ID3DBlob> bytecode;
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        const auto result = D3DCompile(
            source.data(),
            source.size(),
            path.string().c_str(),
            macros,
            &include,
            nullptr,
            "fx_5_0",
            D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0,
            bytecode.GetAddressOf(),
            diagnostics.GetAddressOf());
        if (FAILED(result)) {
            std::string message = "FX11 compilation failed for " + fileName;
            if (diagnostics) {
                message += ":\n";
                message.append(
                    static_cast<const char*>(diagnostics->GetBufferPointer()),
                    diagnostics->GetBufferSize());
            }
            fail(message);
        }

        Microsoft::WRL::ComPtr<ID3DX11Effect> effect;
        const auto createResult = D3DX11CreateEffectFromMemory(
            bytecode->GetBufferPointer(),
            bytecode->GetBufferSize(),
            0,
            device,
            effect.GetAddressOf());
        require(SUCCEEDED(createResult) && effect,
            "FX11 reflection creation failed for " + fileName);
        return effect;
    }

    [[nodiscard]] Microsoft::WRL::ComPtr<ID3DX11Effect>
        compileEffectSource(
            ID3D11Device* device,
            const char* source,
            const char* name)
    {
        Microsoft::WRL::ComPtr<ID3DBlob> bytecode;
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        const auto result = D3DCompile(
            source,
            std::strlen(source),
            name,
            nullptr,
            nullptr,
            nullptr,
            "fx_5_0",
            D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0,
            bytecode.GetAddressOf(),
            diagnostics.GetAddressOf());
        if (FAILED(result)) {
            std::string message = "Synthetic FX11 compilation failed";
            if (diagnostics) {
                message += ":\n";
                message.append(
                    static_cast<const char*>(diagnostics->GetBufferPointer()),
                    diagnostics->GetBufferSize());
            }
            fail(message);
        }
        Microsoft::WRL::ComPtr<ID3DX11Effect> effect;
        const auto createResult = D3DX11CreateEffectFromMemory(
            bytecode->GetBufferPointer(),
            bytecode->GetBufferSize(),
            0,
            device,
            effect.GetAddressOf());
        require(SUCCEEDED(createResult) && effect,
            "Synthetic FX11 reflection creation failed");
        return effect;
    }

    [[nodiscard]] Microsoft::WRL::ComPtr<ID3DBlob> compileShader(
        const char* source,
        const std::size_t length,
        const char* name,
        const char* target)
    {
        Microsoft::WRL::ComPtr<ID3DBlob> bytecode;
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        const auto result = D3DCompile(
            source,
            length,
            name,
            nullptr,
            nullptr,
            "main",
            target,
            D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0,
            bytecode.GetAddressOf(),
            diagnostics.GetAddressOf());
        if (FAILED(result)) {
            std::string message = "Helper shader compilation failed for ";
            message += name;
            if (diagnostics) {
                message += ":\n";
                message.append(
                    static_cast<const char*>(
                        diagnostics->GetBufferPointer()),
                    diagnostics->GetBufferSize());
            }
            fail(message);
        }
        return bytecode;
    }

    struct TestTexture final
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    };

    [[nodiscard]] TestTexture createTestTexture(
        ID3D11Device* device,
        const std::uint32_t width,
        const std::uint32_t height,
        const DXGI_FORMAT format,
        const std::uint32_t bindFlags)
    {
        TestTexture texture;
        D3D11_TEXTURE2D_DESC description{};
        description.Width = width;
        description.Height = height;
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = format;
        description.SampleDesc = { 1, 0 };
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = bindFlags;
        require(SUCCEEDED(device->CreateTexture2D(
                    &description,
                    nullptr,
                    texture.texture.GetAddressOf())) &&
                texture.texture,
            "Could not create WARP executor texture");
        if ((bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0) {
            require(SUCCEEDED(device->CreateShaderResourceView(
                        texture.texture.Get(),
                        nullptr,
                        texture.srv.GetAddressOf())) &&
                    texture.srv,
                "Could not create WARP executor SRV");
        }
        if ((bindFlags & D3D11_BIND_RENDER_TARGET) != 0) {
            require(SUCCEEDED(device->CreateRenderTargetView(
                        texture.texture.Get(),
                        nullptr,
                        texture.rtv.GetAddressOf())) &&
                    texture.rtv,
                "Could not create WARP executor RTV");
        }
        return texture;
    }

    [[nodiscard]] Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> loadLut(
        ID3D11Device* device,
        const std::filesystem::path& path)
    {
        DirectX::ScratchImage image;
        require(SUCCEEDED(DirectX::LoadFromWICFile(
                    path.c_str(),
                    DirectX::WIC_FLAGS_NONE,
                    nullptr,
                    image)),
            "Could not decode LUT for WARP execution " + path.string());
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        require(SUCCEEDED(DirectX::CreateShaderResourceView(
                    device,
                    image.GetImages(),
                    image.GetImageCount(),
                    image.GetMetadata(),
                    view.GetAddressOf())) &&
                view,
            "Could not upload LUT for WARP execution " + path.string());
        return view;
    }

    void setResource(
        ID3DX11Effect* effect,
        const char* name,
        ID3D11ShaderResourceView* view)
    {
        auto* variable = effect->GetVariableByName(name)->AsShaderResource();
        require(variable && variable->IsValid() &&
                SUCCEEDED(variable->SetResource(view)),
            std::string("Could not bind WARP resource ") + name);
    }

    void setRaw(
        ID3DX11Effect* effect,
        const char* name,
        const void* data,
        const std::size_t size)
    {
        auto* variable = effect->GetVariableByName(name);
        require(variable && variable->IsValid() &&
                SUCCEEDED(variable->SetRawValue(
                    data,
                    0,
                    static_cast<UINT>(size))),
            std::string("Could not bind WARP value ") + name);
    }

    void setFloat(ID3DX11Effect* effect, const char* name, const float value)
    {
        auto* variable = effect->GetVariableByName(name)->AsScalar();
        require(variable && variable->IsValid() &&
                SUCCEEDED(variable->SetFloat(value)),
            std::string("Could not bind WARP float ") + name);
    }

    void setBool(ID3DX11Effect* effect, const char* name, const bool value)
    {
        auto* variable = effect->GetVariableByName(name)->AsScalar();
        require(variable && variable->IsValid() &&
                SUCCEEDED(variable->SetBool(value ? TRUE : FALSE)),
            std::string("Could not bind WARP bool ") + name);
    }

    [[nodiscard]] std::uint32_t readPackedPixel(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        ID3D11Texture2D* texture,
        const std::uint32_t x,
        const std::uint32_t y = 0)
    {
        D3D11_TEXTURE2D_DESC description{};
        texture->GetDesc(&description);
        description.Usage = D3D11_USAGE_STAGING;
        description.BindFlags = 0;
        description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        description.MiscFlags = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
        require(SUCCEEDED(device->CreateTexture2D(
                    &description,
                    nullptr,
                    staging.GetAddressOf())) &&
                staging,
            "Could not create WARP readback texture");
        context->CopyResource(staging.Get(), texture);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        require(SUCCEEDED(context->Map(
                    staging.Get(),
                    0,
                    D3D11_MAP_READ,
                    0,
                    &mapped)),
            "Could not map WARP readback texture");
        const auto* row = reinterpret_cast<const std::uint32_t*>(
            static_cast<const std::uint8_t*>(mapped.pData) +
            y * mapped.RowPitch);
        const auto result = row[x];
        context->Unmap(staging.Get(), 0);
        return result;
    }

    [[nodiscard]] float readFloatPixel(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        ID3D11Texture2D* texture,
        const std::uint32_t x,
        const std::uint32_t y)
    {
        D3D11_TEXTURE2D_DESC description{};
        texture->GetDesc(&description);
        description.Usage = D3D11_USAGE_STAGING;
        description.BindFlags = 0;
        description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        description.MiscFlags = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
        require(SUCCEEDED(device->CreateTexture2D(
                    &description,
                    nullptr,
                    staging.GetAddressOf())) &&
                staging,
            "Could not create WARP float readback texture");
        context->CopyResource(staging.Get(), texture);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        require(SUCCEEDED(context->Map(
                    staging.Get(),
                    0,
                    D3D11_MAP_READ,
                    0,
                    &mapped)),
            "Could not map WARP float readback texture");
        float result{};
        std::memcpy(
            &result,
            static_cast<const std::uint8_t*>(mapped.pData) +
                y * mapped.RowPitch + x * sizeof(float),
            sizeof(result));
        context->Unmap(staging.Get(), 0);
        return result;
    }

    [[nodiscard]] ID3DX11EffectTechnique* requireTechnique(
        ID3DX11Effect* effect,
        const std::string& name,
        const UINT expectedPasses = 1)
    {
        auto* technique = effect->GetTechniqueByName(name.c_str());
        require(technique && technique->IsValid(),
            "Missing FX11 technique " + name);
        D3DX11_TECHNIQUE_DESC description{};
        require(SUCCEEDED(technique->GetDesc(&description)) &&
                description.Passes == expectedPasses,
            "Unexpected pass contract for FX11 technique " + name);
        return technique;
    }

    [[nodiscard]] std::string annotation(
        ID3DX11EffectTechnique* technique,
        const char* name)
    {
        auto* value = technique->GetAnnotationByName(name);
        if (!value || !value->IsValid()) {
            return {};
        }
        const char* text = nullptr;
        if (FAILED(value->AsString()->GetString(&text)) || !text) {
            return {};
        }
        return text;
    }

    void requireVariable(ID3DX11Effect* effect, const std::string& name)
    {
        auto* variable = effect->GetVariableByName(name.c_str());
        require(variable && variable->IsValid(),
            "Missing FX11 variable " + name);
    }

    void requireTextureResource(
        ID3DX11Effect* effect,
        const std::string& variableName,
        const std::string& resourceName)
    {
        auto* variable = effect->GetVariableByName(variableName.c_str());
        require(variable && variable->IsValid(),
            "Missing LUT variable " + variableName);
        auto* resource = variable->GetAnnotationByName("ResourceName");
        require(resource && resource->IsValid(),
            "Missing ResourceName annotation for " + variableName);
        const char* value = nullptr;
        require(SUCCEEDED(resource->AsString()->GetString(&value)) && value &&
                resourceName == value,
            "Unexpected LUT resource for " + variableName);
    }

    [[nodiscard]] std::string selectedTechnique(
        const int configuredValue,
        const std::vector<std::string>& uiTechniques)
    {
        require(!uiTechniques.empty(), "No UI techniques were supplied");
        const auto index = configuredValue > 0 ?
            std::min<std::size_t>(
                static_cast<std::size_t>(configuredValue - 1),
                uiTechniques.size() - 1) :
            0;
        return uiTechniques[index];
    }

    void validateLut(const std::filesystem::path& path)
    {
        DirectX::TexMetadata metadata{};
        const auto result = DirectX::GetMetadataFromWICFile(
            path.c_str(),
            DirectX::WIC_FLAGS_NONE,
            metadata);
        require(SUCCEEDED(result), "Could not decode LUT " + path.string());
        require(metadata.width == 4096 && metadata.height == 64 &&
                metadata.arraySize == 1 && metadata.mipLevels == 1,
            "Unexpected 64-cube strip dimensions for " + path.string());
    }

    void validateExecutor(
        ID3D11Device* device,
        const std::filesystem::path& fxRoot,
        ID3DX11Effect* bloom,
        ID3DX11Effect* adaptationEffect,
        ID3DX11Effect* effect,
        ID3DX11Effect* post)
    {
        const auto vertexShader = compileShader(
            effects_10_5::renderer::kQuadVertexShaderSource,
            sizeof(effects_10_5::renderer::kQuadVertexShaderSource) - 1,
            "effects_10_5QuadVS.hlsl",
            "vs_5_0");
        const auto downsampleShader = compileShader(
            effects_10_5::renderer::kDownsamplePixelShaderSource,
            sizeof(effects_10_5::renderer::kDownsamplePixelShaderSource) - 1,
            "effects_10_5DownsamplePS.hlsl",
            "ps_5_0");
        const auto depthExtractShader = compileShader(
            effects_10_5::renderer::kDepthExtractPixelShaderSource,
            sizeof(effects_10_5::renderer::kDepthExtractPixelShaderSource) -
                1,
            "effects_10_5DepthExtractPS.hlsl",
            "ps_5_0");
        const auto gameTargetTransferShader = compileShader(
            effects_10_5::renderer::kGameTargetTransferPixelShaderSource,
            sizeof(
                effects_10_5::renderer::kGameTargetTransferPixelShaderSource) -
                1,
            "effects_10_5GameTargetTransferPS.hlsl",
            "ps_5_0");
        const auto adaptationAverageShader = compileShader(
            effects_10_5::renderer::kAdaptationAveragePixelShaderSource,
            sizeof(
                effects_10_5::renderer::kAdaptationAveragePixelShaderSource) -
                1,
            "effects_10_5AdaptationAveragePS.hlsl",
            "ps_5_0");
        const auto rGameLutShader = compileShader(
            effects_10_5::renderer::kRGameLutPixelShaderSource,
            sizeof(effects_10_5::renderer::kRGameLutPixelShaderSource) - 1,
            "effects_10_5RGameLutPS.hlsl",
            "ps_5_0");
        const auto ssaoNormalDepthShader = compileShader(
            effects_10_5::renderer::kSsaoNormalDepthPixelShaderSource,
            sizeof(
                effects_10_5::renderer::kSsaoNormalDepthPixelShaderSource) -
                1,
            "effects_10_5SsaoNormalDepthPS.hlsl",
            "ps_5_0");
        const auto ssaoEvaluateShader = compileShader(
            effects_10_5::renderer::kSsaoEvaluatePixelShaderSource,
            sizeof(effects_10_5::renderer::kSsaoEvaluatePixelShaderSource) -
                1,
            "effects_10_5SsaoEvaluatePS.hlsl",
            "ps_5_0");
        const auto ssaoFilterShader = compileShader(
            effects_10_5::renderer::kSsaoFilterPixelShaderSource,
            sizeof(effects_10_5::renderer::kSsaoFilterPixelShaderSource) - 1,
            "effects_10_5SsaoFilterPS.hlsl",
            "ps_5_0");
        const auto contactShadowEvaluateShader = compileShader(
            effects_10_5::renderer::kContactShadowEvaluatePixelShaderSource,
            sizeof(
                effects_10_5::renderer::kContactShadowEvaluatePixelShaderSource) -
                1,
            "effects_10_5ContactShadowEvaluatePS.hlsl",
            "ps_5_0");
        const auto skylightingEvaluateShader = compileShader(
            effects_10_5::renderer::kSkylightingEvaluatePixelShaderSource,
            sizeof(
                effects_10_5::renderer::kSkylightingEvaluatePixelShaderSource) -
                1,
            "effects_10_5SkylightingEvaluatePS.hlsl",
            "ps_5_0");
        const auto skylightingBlurShader = compileShader(
            effects_10_5::renderer::kSkylightingBlurPixelShaderSource,
            sizeof(effects_10_5::renderer::kSkylightingBlurPixelShaderSource) -
                1,
            "effects_10_5SkylightingBlurPS.hlsl",
            "ps_5_0");
        const auto lightingCompositeShader = compileShader(
            effects_10_5::renderer::kLightingCompositePixelShaderSource,
            sizeof(
                effects_10_5::renderer::kLightingCompositePixelShaderSource) -
                1,
            "effects_10_5LightingCompositePS.hlsl",
            "ps_5_0");
        const auto reflectionCompositeShader = compileShader(
            effects_10_5::renderer::kReflectionCompositePixelShaderSource,
            sizeof(
                effects_10_5::renderer::kReflectionCompositePixelShaderSource) -
                1,
            "effects_10_5ReflectionCompositePS.hlsl",
            "ps_5_0");
        const auto reflectionTraceShader = compileShader(
            effects_10_5::renderer::kReflectionTracePixelShaderSource,
            sizeof(
                effects_10_5::renderer::kReflectionTracePixelShaderSource) -
                1,
            "effects_10_5ReflectionTracePS.hlsl",
            "ps_5_0");

        effects_10_5::profile::Effects11Preset preset;
        std::string presetDiagnostic;
        require(effects_10_5::profile::loadEffects11Preset(
                    fxRoot.parent_path(), preset, presetDiagnostic),
            presetDiagnostic.empty() ? "Could not load Effects11 preset" :
                                       presetDiagnostic);
        const auto day = loadLut(device, fxRoot / "lut_day.png");
        const auto night = loadLut(device, fxRoot / "lut_night.png");
        const auto interior = loadLut(
            device,
            fxRoot / "lut_interior.png");
        const std::array textureResources{
            effects_10_5::renderer::Effects11TextureResource{
                "lut_day.png", day.Get() },
            effects_10_5::renderer::Effects11TextureResource{
                "lut_night.png", night.Get() },
            effects_10_5::renderer::Effects11TextureResource{
                "lut_interior.png", interior.Get() },
        };
        effects_10_5::renderer::EffectsExecutor executor;
        effects_10_5::renderer::EffectsExecutorProgram program{};
        program.effects[static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kBloom)] = bloom;
        program.effects[static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kEffect)] = effect;
        program.effects[static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kPostPass)] = post;
        program.preset = &preset;
        program.customTextures = textureResources;
        program.quadVertexShader = vertexShader.Get();
        program.downsamplePixelShader = downsampleShader.Get();
        program.depthExtractPixelShader = depthExtractShader.Get();
        program.adaptationAveragePixelShader =
            adaptationAverageShader.Get();
        program.gameTargetTransferPixelShader =
            gameTargetTransferShader.Get();
        program.rGameLutPixelShader = rGameLutShader.Get();
        program.ssaoNormalDepthPixelShader = ssaoNormalDepthShader.Get();
        program.ssaoEvaluatePixelShader = ssaoEvaluateShader.Get();
        program.ssaoFilterPixelShader = ssaoFilterShader.Get();
        program.contactShadowEvaluatePixelShader =
            contactShadowEvaluateShader.Get();
        program.skylightingEvaluatePixelShader =
            skylightingEvaluateShader.Get();
        program.skylightingBlurPixelShader = skylightingBlurShader.Get();
        program.lightingCompositePixelShader =
            lightingCompositeShader.Get();
        program.reflectionTracePixelShader = reflectionTraceShader.Get();
        program.reflectionCompositePixelShader =
            reflectionCompositeShader.Get();
        HRESULT result = E_FAIL;
        std::uint32_t failedStage = 0;
        require(executor.initialize(device, program, result, failedStage),
            "WARP executor initialization failed at stage " +
                std::to_string(failedStage));

        const auto missingTextureEffect = compileEffect(
            device,
            fxRoot,
            "enbeffect.fx");
        const std::array incompleteTextureResources{
            effects_10_5::renderer::Effects11TextureResource{
                "lut_day.png", day.Get() },
            effects_10_5::renderer::Effects11TextureResource{
                "lut_interior.png", interior.Get() },
        };
        auto missingTextureProgram = program;
        missingTextureProgram.effects[static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kEffect)] =
            missingTextureEffect.Get();
        missingTextureProgram.customTextures = incompleteTextureResources;
        effects_10_5::renderer::EffectsExecutor missingTextureExecutor;
        require(missingTextureExecutor.initialize(
                    device,
                    missingTextureProgram,
                    result,
                    failedStage),
            "WARP executor rejected an omitted preset texture at stage " +
                std::to_string(failedStage));
        const auto missingBindings =
            missingTextureExecutor.missingTextureBindings();
        require(missingBindings.size() == 1 &&
                missingBindings.front().slot ==
                    effects_10_5::profile::EffectSlot::kEffect &&
                missingBindings.front().variableName == "textureLutNight" &&
                missingBindings.front().resourceName == "lut_night.png",
            "WARP executor did not report the exact omitted preset texture");
        auto* missingVariable = missingTextureEffect->GetVariableByName(
            "textureLutNight")->AsShaderResource();
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> missingView;
        require(missingVariable && missingVariable->IsValid() &&
                SUCCEEDED(missingVariable->GetResource(
                    missingView.GetAddressOf())) &&
                !missingView,
            "WARP executor did not zero-bind the omitted preset texture");

        setResource(effect, "textureLutDay", day.Get());
        setResource(effect, "textureLutNight", night.Get());
        setResource(effect, "textureLutInterior", interior.Get());

        constexpr auto commonBindings = D3D11_BIND_SHADER_RESOURCE |
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
        auto adaptation = createTestTexture(
            device,
            1,
            1,
            DXGI_FORMAT_R11G11B10_FLOAT,
            commonBindings);
        auto source = createTestTexture(
            device,
            8,
            4,
            DXGI_FORMAT_R11G11B10_FLOAT,
            commonBindings);
        auto destination = createTestTexture(
            device,
            8,
            4,
            DXGI_FORMAT_R11G11B10_FLOAT,
            commonBindings);
        const effects_10_5::renderer::EffectsNativeResources nativeResources{
            .adaptation = adaptation.texture.Get(),
            .destinationView = destination.rtv.Get(),
        };

        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(context.GetAddressOf());
        require(context != nullptr, "WARP executor context is unavailable");
        constexpr std::array<float, 4> adaptationValue{
            0.5F,
            0.5F,
            0.5F,
            1.0F,
        };
        constexpr std::array<float, 4> sourceValue{
            0.2F,
            0.3F,
            0.4F,
            1.0F,
        };
        constexpr std::array<float, 4> destinationSentinel{
            1.0F,
            0.0F,
            1.0F,
            1.0F,
        };
        context->ClearRenderTargetView(
            adaptation.rtv.Get(),
            adaptationValue.data());
        context->ClearRenderTargetView(source.rtv.Get(), sourceValue.data());
        context->ClearRenderTargetView(
            destination.rtv.Get(),
            destinationSentinel.data());
        const auto sentinel = readPackedPixel(
            device,
            context.Get(),
            destination.texture.Get(),
            0);

        context->IASetPrimitiveTopology(
            D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        const auto colorFilterExecution = executor.executeColorFilter(
            source.texture.Get(),
            destination.texture.Get());
        require(colorFilterExecution.accepted() &&
                colorFilterExecution.resourcesCreated &&
                colorFilterExecution.drawSubmissions == 2 &&
                colorFilterExecution.copySubmissions == 1,
            "RGameLUT WARP transaction did not replace both eyes");
        const auto colorFilterLeft =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                0));
        const auto colorFilterRight =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                4));
        const auto closeTo = [](const float left, const float right) noexcept {
            return std::abs(left - right) < 0.025F;
        };
        require(
            closeTo(
                colorFilterLeft.red,
                std::pow(sourceValue[0], 1.0F / 2.2F)) &&
                closeTo(
                    colorFilterLeft.green,
                    std::pow(sourceValue[1], 1.0F / 2.2F)) &&
                closeTo(
                    colorFilterLeft.blue,
                    std::pow(sourceValue[2], 1.0F / 2.2F)),
            "RGameLUT WARP output did not apply ENB gamma encoding");
        require(
            closeTo(colorFilterLeft.red, colorFilterRight.red) &&
                closeTo(colorFilterLeft.green, colorFilterRight.green) &&
                closeTo(colorFilterLeft.blue, colorFilterRight.blue),
            "RGameLUT WARP output diverged between identical eyes");

        auto colorFilterRightSource = createTestTexture(
            device,
            4,
            4,
            DXGI_FORMAT_R11G11B10_FLOAT,
            commonBindings);
        constexpr std::array<float, 4> rightSourceValue{
            0.7F,
            0.1F,
            0.25F,
            1.0F,
        };
        context->ClearRenderTargetView(
            colorFilterRightSource.rtv.Get(),
            rightSourceValue.data());
        constexpr D3D11_BOX rightEyeBox{
            0,
            0,
            0,
            4,
            4,
            1,
        };
        context->CopySubresourceRegion(
            source.texture.Get(),
            0,
            4,
            0,
            0,
            colorFilterRightSource.texture.Get(),
            0,
            &rightEyeBox);
        const auto distinctColorFilterExecution = executor.executeColorFilter(
            source.texture.Get(),
            destination.texture.Get());
        require(distinctColorFilterExecution.accepted(),
            "RGameLUT rejected a distinct-eye atlas transaction");
        const auto distinctColorFilterLeft =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                0));
        const auto distinctColorFilterRight =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                4));
        require(
            closeTo(distinctColorFilterLeft.red, colorFilterLeft.red) &&
                closeTo(
                    distinctColorFilterRight.red,
                    std::pow(rightSourceValue[0], 1.0F / 2.2F)) &&
                closeTo(
                    distinctColorFilterRight.green,
                    std::pow(rightSourceValue[1], 1.0F / 2.2F)) &&
                closeTo(
                    distinctColorFilterRight.blue,
                    std::pow(rightSourceValue[2], 1.0F / 2.2F)),
            "RGameLUT atlas transaction mixed or duplicated the eye inputs");
        context->ClearRenderTargetView(source.rtv.Get(), sourceValue.data());
        D3D11_PRIMITIVE_TOPOLOGY colorFilterRestoredTopology{};
        context->IAGetPrimitiveTopology(&colorFilterRestoredTopology);
        require(
            colorFilterRestoredTopology ==
                D3D11_PRIMITIVE_TOPOLOGY_LINELIST,
            "RGameLUT did not restore the caller device context");
        const auto reusedColorFilterExecution = executor.executeColorFilter(
            source.texture.Get(),
            destination.texture.Get());
        require(reusedColorFilterExecution.accepted() &&
                !reusedColorFilterExecution.resourcesCreated,
            "RGameLUT did not reuse its private stereo resources");
        context->ClearRenderTargetView(
            destination.rtv.Get(),
            destinationSentinel.data());

        setResource(effect, "TextureAdaptation", adaptation.srv.Get());
        std::array<std::array<float, 4>, 7> params01{};
        params01[1] = { 3.25F, 1.6F, 0.18F, 0.02F };
        params01[2] = { 1.0F, 0.0F, 1.0F, 1.0F };
        params01[4] = { 1.0F, 1.0F, 1.0F, 1.0F };
        setRaw(effect, "Params01", params01.data(), sizeof(params01));
        constexpr std::array<float, 4> enbParams01{
            0.1F,
            1.0F,
            0.0F,
            0.0F,
        };
        setRaw(
            effect,
            "ENBParams01",
            enbParams01.data(),
            sizeof(enbParams01));
        setFloat(effect, "ENightDayFactor", 1.0F);
        setFloat(effect, "EInteriorFactor", 0.0F);
        setFloat(effect, "ECCSaturation", 1.1F);
        constexpr std::array<float, 3> balance{
            0.498F,
            0.498F,
            0.498F,
        };
        setRaw(
            effect,
            "ECCColorBalanceShadows",
            balance.data(),
            sizeof(balance));
        setRaw(
            effect,
            "ECCColorBalanceHighlights",
            balance.data(),
            sizeof(balance));
        setFloat(post, "ECASSharpAmount", 1.0F);
        setBool(post, "EnableClamp", true);
        setFloat(post, "CASSharpClamp", 0.015F);

        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        const auto execution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources);
        require(execution.accepted(),
            "WARP executor failed at stage " +
                std::to_string(execution.failedStage));
        require(execution.resourcesCreated &&
                execution.drawSubmissions == 20 &&
                execution.expectedDrawSubmissions == 20 &&
                execution.copySubmissions == 2 &&
                execution.expectedCopySubmissions == 2 &&
                execution.directAtlasCommit,
            "WARP executor submission transaction is incomplete");

        const auto baselineSsaoOff = effects_10_5::renderer::decodeR11G11B10(
            readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                0));
        D3D11_TEXTURE2D_DESC depthDescription{};
        depthDescription.Width = 8;
        depthDescription.Height = 4;
        depthDescription.MipLevels = 1;
        depthDescription.ArraySize = 1;
        depthDescription.Format = DXGI_FORMAT_R32_TYPELESS;
        depthDescription.SampleDesc = { 1, 0 };
        depthDescription.Usage = D3D11_USAGE_DEFAULT;
        depthDescription.BindFlags = D3D11_BIND_DEPTH_STENCIL |
            D3D11_BIND_SHADER_RESOURCE;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> sceneDepth;
        require(SUCCEEDED(device->CreateTexture2D(
                    &depthDescription,
                    nullptr,
                    sceneDepth.GetAddressOf())) &&
                sceneDepth,
            "Could not create synthetic stereo scene depth");
        D3D11_DEPTH_STENCIL_VIEW_DESC depthViewDescription{};
        depthViewDescription.Format = DXGI_FORMAT_D32_FLOAT;
        depthViewDescription.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> sceneDepthView;
        require(SUCCEEDED(device->CreateDepthStencilView(
                    sceneDepth.Get(),
                    &depthViewDescription,
                    sceneDepthView.GetAddressOf())) &&
                sceneDepthView,
            "Could not create synthetic stereo scene DSV");
        context->ClearDepthStencilView(
            sceneDepthView.Get(),
            D3D11_CLEAR_DEPTH,
            0.5F,
            0);
        require(
            readFloatPixel(device, context.Get(), sceneDepth.Get(), 0, 0) ==
                0.5F,
            "Flat WARP scene-depth clear was not readable as R32 float");
        const effects_10_5::renderer::EffectsDepthResource depthResource{
            .texture = sceneDepth.Get(),
            .description = depthDescription,
            .shaderResourceFormat = DXGI_FORMAT_R32_FLOAT,
            .epoch = 7,
        };
        effects_10_5::renderer::StereoCameraSnapshot camera{};
        for (auto& inverse : camera.inverseComposite) {
            inverse[0] = 1.0F;
            inverse[5] = 1.0F;
            inverse[10] = 1.0F;
            inverse[15] = 1.0F;
        }
        for (auto& composite : camera.composite) {
            composite[0] = 1.0F;
            composite[5] = 1.0F;
            composite[10] = 1.0F;
            composite[15] = 1.0F;
        }
        camera.determinant = { 1.0F, 1.0F };
        camera.epoch = depthResource.epoch;
        camera.stage =
            effects_10_5::renderer::StereoCameraCaptureStage::kReady;

        context->ClearRenderTargetView(
            destination.rtv.Get(),
            destinationSentinel.data());
        const effects_10_5::renderer::EffectsExecutionOptions missingCamera{
            .depth = &depthResource,
            .enableSsao = true,
        };
        const auto rejectedSsao = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            missingCamera);
        require(!rejectedSsao.accepted() &&
                rejectedSsao.failedStage == 321 &&
                readPackedPixel(
                    device,
                    context.Get(),
                    destination.texture.Get(),
                    0) == sentinel,
            "SSAO did not fail closed when current projection was absent");

        const effects_10_5::renderer::EffectsExecutionOptions ssaoOptions{
            .depth = &depthResource,
            .camera = &camera,
            .enableSsao = true,
        };
        auto aoOnlyPreset = preset;
        aoOnlyPreset.ssaoSsill.useIndirectLighting = false;
        auto aoOnlyProgram = program;
        aoOnlyProgram.preset = &aoOnlyPreset;
        effects_10_5::renderer::EffectsExecutor aoOnlyExecutor;
        require(aoOnlyExecutor.initialize(
                    device,
                    aoOnlyProgram,
                    result,
                    failedStage),
            "AO-only WARP executor initialization failed at stage " +
                std::to_string(failedStage));
        const auto aoOnlyExecution = aoOnlyExecutor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            ssaoOptions);
        require(aoOnlyExecution.accepted() &&
                aoOnlyExecution.ssaoExecuted &&
                aoOnlyExecution.drawSubmissions == 33 &&
                aoOnlyExecution.expectedDrawSubmissions == 33,
            "AO-only SSAO retained unnecessary SSIL source work at stage " +
                std::to_string(aoOnlyExecution.failedStage));
        const auto ssaoExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            ssaoOptions);
        require(ssaoExecution.accepted() &&
                ssaoExecution.ssaoConfigured &&
                ssaoExecution.ssaoEnabled &&
                ssaoExecution.ssaoExecuted &&
                ssaoExecution.resourcesCreated &&
                ssaoExecution.drawSubmissions == 35 &&
                ssaoExecution.expectedDrawSubmissions == 35 &&
                ssaoExecution.copySubmissions == 2 &&
                ssaoExecution.expectedCopySubmissions == 2 &&
                ssaoExecution.directAtlasCommit,
            "Stereo SSAO/SSIL WARP transaction is incomplete at stage " +
                std::to_string(ssaoExecution.failedStage));
        const auto flatDepthSsao = effects_10_5::renderer::decodeR11G11B10(
            readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                0));
        const auto flatDepthSsaoFused =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                4));
        require(closeTo(flatDepthSsao.red, baselineSsaoOff.red) &&
                closeTo(flatDepthSsao.green, baselineSsaoOff.green) &&
                closeTo(flatDepthSsao.blue, baselineSsaoOff.blue),
            "Flat synthetic depth was not neutral through SSAO/SSIL: baseline=" +
                std::to_string(baselineSsaoOff.red) + "/" +
                std::to_string(baselineSsaoOff.green) + "/" +
                std::to_string(baselineSsaoOff.blue) + ", actual=" +
                std::to_string(flatDepthSsao.red) + "/" +
                std::to_string(flatDepthSsao.green) + "/" +
                std::to_string(flatDepthSsao.blue));
        require(closeTo(flatDepthSsaoFused.red, flatDepthSsao.red) &&
                closeTo(flatDepthSsaoFused.green, flatDepthSsao.green) &&
                closeTo(flatDepthSsaoFused.blue, flatDepthSsao.blue),
            "Fused SSAO final filter diverged from the materialized fp16 path");

        context->Flush();
        (void)readPackedPixel(
            device,
            context.Get(),
            destination.texture.Get(),
            0);
        effects_10_5::renderer::SsaoSignalProbeCapture ssaoSignalCapture;
        for (std::uint32_t attempt = 0;
             attempt < effects_10_5::renderer::kSsaoSignalProbeMaxPolls &&
                 !ssaoSignalCapture.available;
             ++attempt) {
            const auto pollingExecution = executor.execute(
                source.texture.Get(),
                destination.texture.Get(),
                nativeResources,
                ssaoOptions);
            require(pollingExecution.accepted(),
                "WARP SSAO signal-probe polling frame failed");
            if (pollingExecution.ssaoSignalProbe.available) {
                ssaoSignalCapture = pollingExecution.ssaoSignalProbe;
            }
        }
        require(ssaoSignalCapture.succeeded() &&
                ssaoSignalCapture.totalSamples ==
                    effects_10_5::renderer::kSsaoSignalProbeSampleCount &&
                ssaoSignalCapture.surfaceSamples != 0 &&
                ssaoSignalCapture.rawVisibility.minimum >= 0.99F &&
                ssaoSignalCapture.filteredVisibility.minimum >= 0.99F,
            "WARP SSAO signal probe did not preserve the flat-depth neutrality contract: surfaces=" +
                std::to_string(ssaoSignalCapture.surfaceSamples) + "/" +
                std::to_string(ssaoSignalCapture.totalSamples) +
                ", distance=" +
                std::to_string(ssaoSignalCapture.surfaceDistance.minimum) +
                "/" +
                std::to_string(ssaoSignalCapture.surfaceDistance.maximum) +
                ", rawVisibility=" +
                std::to_string(ssaoSignalCapture.rawVisibility.minimum) +
                "/" +
                std::to_string(ssaoSignalCapture.rawVisibility.maximum));

        effects_10_5::renderer::DirectionalLightSnapshot directionalLight{};
        directionalLight.surfaceToLight = { 0.0F, 0.0F, -1.0F };
        directionalLight.cascadeAgreement = 1.0F;
        directionalLight.epoch = depthResource.epoch;
        directionalLight.stage =
            effects_10_5::renderer::DirectionalLightCaptureStage::kReady;
        const effects_10_5::renderer::EffectsExecutionOptions
            contactShadowOptions{
                .depth = &depthResource,
                .camera = &camera,
                .directionalLight = &directionalLight,
                .enableDetailedShadows = true,
            };
        const auto contactShadowExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            contactShadowOptions);
        require(contactShadowExecution.accepted() &&
                contactShadowExecution.detailedShadowsConfigured &&
                contactShadowExecution.detailedShadowsEnabled &&
                contactShadowExecution.detailedShadowsExecuted &&
                contactShadowExecution.resourcesCreated &&
                contactShadowExecution.drawSubmissions == 26 &&
                contactShadowExecution.expectedDrawSubmissions == 26 &&
                contactShadowExecution.copySubmissions == 2 &&
                contactShadowExecution.expectedCopySubmissions == 2 &&
                contactShadowExecution.directAtlasCommit,
            "Stereo contact-shadow WARP transaction is incomplete at stage " +
                std::to_string(contactShadowExecution.failedStage));
        const auto flatDepthContactShadow =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                0));
        require(closeTo(flatDepthContactShadow.red, baselineSsaoOff.red) &&
                closeTo(flatDepthContactShadow.green, baselineSsaoOff.green) &&
                closeTo(flatDepthContactShadow.blue, baselineSsaoOff.blue),
            "Flat synthetic depth was not neutral through contact shadows");

        const effects_10_5::renderer::EffectsExecutionOptions
            missingDFLightOptions{
                .depth = &depthResource,
                .enableSkylighting = true,
            };
        const auto missingDFLightExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            missingDFLightOptions);
        require(missingDFLightExecution.accepted() &&
                missingDFLightExecution.skylightingConfigured &&
                missingDFLightExecution.skylightingEnabled &&
                !missingDFLightExecution.skylightingExecuted &&
                missingDFLightExecution.drawSubmissions == 22 &&
                missingDFLightExecution.expectedDrawSubmissions == 22,
            "Skylighting did not bypass safely before DFLight capture");

        auto nativeAlbedo = createTestTexture(
            device,
            8,
            4,
            DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET);
        auto nativeNormal = createTestTexture(
            device,
            8,
            4,
            DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET);
        constexpr std::array<float, 4> albedoValue{
            0.0F, 0.0F, 0.0F, 1.0F
        };
        constexpr std::array<float, 4> packedNormalValue{
            0.5F, 0.5F, 0.0F, 1.0F
        };
        context->ClearRenderTargetView(
            nativeAlbedo.rtv.Get(), albedoValue.data());
        context->ClearRenderTargetView(
            nativeNormal.rtv.Get(), packedNormalValue.data());

        constexpr std::uint32_t shadowWidth = 8;
        constexpr std::uint32_t shadowHeight = 8;
        constexpr std::uint32_t shadowSlices = 2;
        std::array<std::array<float, shadowWidth * shadowHeight>,
            shadowSlices>
            shadowPixels{};
        for (auto& slice : shadowPixels) {
            for (std::uint32_t y = 0; y < shadowHeight; ++y) {
                for (std::uint32_t x = shadowWidth / 2;
                     x < shadowWidth;
                     ++x) {
                    slice[y * shadowWidth + x] = 1.0F;
                }
            }
        }
        D3D11_TEXTURE2D_DESC shadowDescription{};
        shadowDescription.Width = shadowWidth;
        shadowDescription.Height = shadowHeight;
        shadowDescription.MipLevels = 1;
        shadowDescription.ArraySize = shadowSlices;
        shadowDescription.Format = DXGI_FORMAT_R32_FLOAT;
        shadowDescription.SampleDesc = { 1, 0 };
        shadowDescription.Usage = D3D11_USAGE_IMMUTABLE;
        shadowDescription.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::array<D3D11_SUBRESOURCE_DATA, shadowSlices> shadowData{};
        for (std::size_t slice = 0; slice < shadowData.size(); ++slice) {
            shadowData[slice].pSysMem = shadowPixels[slice].data();
            shadowData[slice].SysMemPitch = shadowWidth * sizeof(float);
        }
        Microsoft::WRL::ComPtr<ID3D11Texture2D> shadowTexture;
        require(SUCCEEDED(device->CreateTexture2D(
                    &shadowDescription,
                    shadowData.data(),
                    shadowTexture.GetAddressOf())) && shadowTexture,
            "Could not create synthetic DFLight shadow array");
        D3D11_SHADER_RESOURCE_VIEW_DESC shadowViewDescription{};
        shadowViewDescription.Format = DXGI_FORMAT_R32_FLOAT;
        shadowViewDescription.ViewDimension =
            D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        shadowViewDescription.Texture2DArray.MipLevels = 1;
        shadowViewDescription.Texture2DArray.ArraySize = shadowSlices;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> shadowView;
        require(SUCCEEDED(device->CreateShaderResourceView(
                    shadowTexture.Get(),
                    &shadowViewDescription,
                    shadowView.GetAddressOf())) && shadowView,
            "Could not create synthetic DFLight shadow SRV");

        D3D11_SAMPLER_DESC shadowSamplerDescription{};
        shadowSamplerDescription.Filter =
            D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        shadowSamplerDescription.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        shadowSamplerDescription.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        shadowSamplerDescription.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        shadowSamplerDescription.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        shadowSamplerDescription.MaxLOD = D3D11_FLOAT32_MAX;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> shadowSampler;
        require(SUCCEEDED(device->CreateSamplerState(
                    &shadowSamplerDescription,
                    shadowSampler.GetAddressOf())) && shadowSampler,
            "Could not create synthetic DFLight comparison sampler");

        using Float4 = std::array<float, 4>;
        std::array<Float4, 46> nativeLight{};
        for (std::size_t row = 8; row <= 10; ++row) {
            nativeLight[row][3] = 0.7F;
        }
        nativeLight[11][0] = 0.2F;
        nativeLight[12][0] = 0.8F;
        for (const auto row : { 13U, 16U }) {
            nativeLight[row + 0U][0] = 0.002F;
            nativeLight[row + 0U][3] = 0.25F;
            nativeLight[row + 1U][3] = 0.5F;
            nativeLight[row + 2U][3] = 0.5F;
        }
        for (const auto row : { 25U, 28U }) {
            nativeLight[row + 0U][0] = 0.002F;
            nativeLight[row + 0U][3] = 0.75F;
            nativeLight[row + 1U][3] = 0.5F;
            nativeLight[row + 2U][3] = 0.5F;
        }
        nativeLight[38][2] = 0.0F;
        nativeLight[38][3] = 1.0F;
        nativeLight[39][2] = 0.0F;
        nativeLight[39][3] = 1.0F;
        std::array<Float4, 1> nativeStereo{};
        std::array<Float4, 51> nativeCamera{};
        for (const auto row : { 32U, 36U }) {
            nativeCamera[row + 0U][0] = 1.0F;
            nativeCamera[row + 1U][1] = 1.0F;
            nativeCamera[row + 2U][2] = 1.0F;
            nativeCamera[row + 3U][3] = 1.0F;
        }
        const auto createConstants = [device](
                                         const void* values,
                                         const UINT byteWidth) {
            D3D11_BUFFER_DESC description{};
            description.ByteWidth = byteWidth;
            description.Usage = D3D11_USAGE_IMMUTABLE;
            description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            const D3D11_SUBRESOURCE_DATA data{ values, 0, 0 };
            Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
            require(SUCCEEDED(device->CreateBuffer(
                        &description,
                        &data,
                        buffer.GetAddressOf())) && buffer,
                "Could not create synthetic DFLight constant buffer");
            return buffer;
        };
        const auto nativeLightBuffer = createConstants(
            nativeLight.data(), static_cast<UINT>(sizeof(nativeLight)));
        const auto nativeStereoBuffer = createConstants(
            nativeStereo.data(), static_cast<UINT>(sizeof(nativeStereo)));
        const auto nativeCameraBuffer = createConstants(
            nativeCamera.data(), static_cast<UINT>(sizeof(nativeCamera)));

        effects_10_5::renderer::DFLightCaptureSnapshot dflight{};
        dflight.albedo = nativeAlbedo.srv;
        dflight.packedNormal = nativeNormal.srv;
        dflight.material = nativeAlbedo.srv;
        dflight.nativeDepth = nativeAlbedo.srv;
        dflight.shadowArray = shadowView;
        dflight.shadowSampler = shadowSampler;
        dflight.dflightConstants = nativeLightBuffer;
        dflight.stereoConstants = nativeStereoBuffer;
        dflight.cameraConstants = nativeCameraBuffer;
        dflight.captureId = 1;
        dflight.stage =
            effects_10_5::renderer::DFLightCaptureStage::kReady;
        const effects_10_5::renderer::EffectsExecutionOptions
            missingSkylightingCameraOptions{
                .depth = &depthResource,
                .dflight = &dflight,
                .enableSkylighting = true,
            };
        const auto missingSkylightingCameraExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            missingSkylightingCameraOptions);
        require(missingSkylightingCameraExecution.accepted() &&
                missingSkylightingCameraExecution.skylightingConfigured &&
                missingSkylightingCameraExecution.skylightingEnabled &&
                !missingSkylightingCameraExecution.skylightingExecuted,
            "Skylighting did not bypass safely before stereo camera capture");
        const effects_10_5::renderer::EffectsExecutionOptions
            skylightingOptions{
                .depth = &depthResource,
                .camera = &camera,
                .dflight = &dflight,
                .skylighting = {
                    .ambientMinimum = 0.0F,
                    .ambientIntensity = 1.0F,
                    .skyAmbientTop = 0.0F,
                    .skyAmbientBottom = 0.0F,
                },
                .enableSkylighting = true,
            };
        const auto skylightingExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            skylightingOptions);
        require(skylightingExecution.accepted() &&
                skylightingExecution.skylightingConfigured &&
                skylightingExecution.skylightingEnabled &&
                skylightingExecution.skylightingExecuted &&
                !skylightingExecution.resourcesCreated &&
                skylightingExecution.drawSubmissions == 32 &&
                skylightingExecution.expectedDrawSubmissions == 32,
            "Stereo skylighting WARP transaction is incomplete at stage " +
                std::to_string(skylightingExecution.failedStage));
        const auto skylightingLeft =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device, context.Get(), destination.texture.Get(), 0));
        const auto skylightingRight =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device, context.Get(), destination.texture.Get(), 4));
        const auto baselineLuminance =
            effects_10_5::renderer::linearLuminance(baselineSsaoOff);
        const auto skylightingLeftLuminance =
            effects_10_5::renderer::linearLuminance(skylightingLeft);
        const auto skylightingRightLuminance =
            effects_10_5::renderer::linearLuminance(skylightingRight);
        require(skylightingLeftLuminance < baselineLuminance * 0.83F,
            "Projection-sensitive skylighting filter did not remain attached to the reconstructed surface: baseline=" +
                std::to_string(baselineLuminance) + ", shadowed=" +
                std::to_string(skylightingLeftLuminance));
        require(
                std::abs(skylightingRightLuminance - baselineLuminance) <
                    0.03F,
            "Synthetic DFLight visibility did not replace ambient light in only the shadowed eye");

        auto nativeStereoSkylightingOptions = skylightingOptions;
        nativeStereoSkylightingOptions.enableStereoSkylightingReuse = false;
        const auto nativeStereoSkylightingExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            nativeStereoSkylightingOptions);
        require(nativeStereoSkylightingExecution.accepted() &&
                nativeStereoSkylightingExecution.skylightingExecuted &&
                nativeStereoSkylightingExecution.drawSubmissions == 32,
            "Native stereo skylighting comparison execution failed");
        const auto nativeStereoSkylightingLeft =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device, context.Get(), destination.texture.Get(), 0));
        const auto nativeStereoSkylightingRight =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device, context.Get(), destination.texture.Get(), 4));
        require(
            closeTo(
                nativeStereoSkylightingLeft.red,
                skylightingLeft.red) &&
                closeTo(
                    nativeStereoSkylightingLeft.green,
                    skylightingLeft.green) &&
                closeTo(
                    nativeStereoSkylightingLeft.blue,
                    skylightingLeft.blue) &&
                closeTo(
                    nativeStereoSkylightingRight.red,
                    skylightingRight.red) &&
                closeTo(
                    nativeStereoSkylightingRight.green,
                    skylightingRight.green) &&
                closeTo(
                    nativeStereoSkylightingRight.blue,
                    skylightingRight.blue),
            "Stereo skylighting reuse diverged from native evaluation when shadow projections disagreed");

        const effects_10_5::renderer::EffectsExecutionOptions
            skylightingSkyOptions{
                .depth = &depthResource,
                .camera = &camera,
                .dflight = &dflight,
                .skylighting = {
                    .ambientMinimum = 0.0F,
                    .ambientIntensity = 1.0F,
                    .skyAmbientTop = 1.0F,
                    .skyAmbientBottom = 0.0F,
                },
                .enableSkylighting = true,
            };
        const auto firstSkyExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            skylightingSkyOptions);
        require(firstSkyExecution.accepted() &&
                firstSkyExecution.skylightingExecuted,
            "Geometric sky-ambient WARP baseline failed");
        const auto firstSkyColor = effects_10_5::renderer::decodeR11G11B10(
            readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                4));
        auto adversarialNativeLight = nativeLight;
        adversarialNativeLight[8] = { 48.0F, 0.0F, 0.0F, 0.0F };
        adversarialNativeLight[9] = { 0.0F, 0.01F, 0.0F, 0.0F };
        adversarialNativeLight[10] = { 0.0F, 0.0F, 24.0F, 0.0F };
        const auto adversarialNativeLightBuffer = createConstants(
            adversarialNativeLight.data(),
            static_cast<UINT>(sizeof(adversarialNativeLight)));
        dflight.dflightConstants = adversarialNativeLightBuffer;
        const auto adversarialSkyExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            skylightingSkyOptions);
        require(adversarialSkyExecution.accepted() &&
                adversarialSkyExecution.skylightingExecuted,
            "Hue-preserving skylighting WARP comparison failed");
        const auto adversarialSkyColor =
            effects_10_5::renderer::decodeR11G11B10(
            readPackedPixel(
                device,
                context.Get(),
                destination.texture.Get(),
                4));
        require(closeTo(firstSkyColor.red, adversarialSkyColor.red) &&
                closeTo(firstSkyColor.green, adversarialSkyColor.green) &&
                closeTo(firstSkyColor.blue, adversarialSkyColor.blue),
            "Hue-preserving skylighting still consumed unverified DFLight ambient rows");
        dflight.dflightConstants = nativeLightBuffer;

        const effects_10_5::renderer::EffectsExecutionOptions
            reflectionOptions{
                .depth = &depthResource,
                .camera = &camera,
                .dflight = &dflight,
                .enableReflections = true,
                .enablePuddleReflections = true,
            };
        const auto reflectionExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            reflectionOptions);
        require(reflectionExecution.accepted() &&
                reflectionExecution.reflectionsConfigured &&
                reflectionExecution.reflectionsEnabled &&
                reflectionExecution.reflectionsExecuted &&
                reflectionExecution.resourcesCreated &&
                reflectionExecution.drawSubmissions == 26 &&
                reflectionExecution.expectedDrawSubmissions == 26,
            "Stereo reflection WARP transaction is incomplete at stage " +
                std::to_string(reflectionExecution.failedStage));
        auto foveatedReflectionOptions = reflectionOptions;
        foveatedReflectionOptions.enableFoveatedReflections = true;
        const auto foveatedReflectionExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources,
            foveatedReflectionOptions);
        require(foveatedReflectionExecution.accepted() &&
                foveatedReflectionExecution.reflectionsExecuted &&
                foveatedReflectionExecution.drawSubmissions == 26,
            "Foveated reflection WARP transaction failed at stage " +
                std::to_string(foveatedReflectionExecution.failedStage));

        constexpr std::uint32_t contrastEyeWidth = 256;
        constexpr std::uint32_t contrastAtlasWidth = contrastEyeWidth * 2;
        constexpr std::uint32_t contrastHeight = 256;
        effects_10_5::renderer::EffectsExecutor contrastExecutor;
        result = E_FAIL;
        failedStage = 0;
        require(contrastExecutor.initialize(
                    device, program, result, failedStage),
            "WARP contrast executor initialization failed at stage " +
                std::to_string(failedStage));
        auto contrastSource = createTestTexture(
            device,
            contrastAtlasWidth,
            contrastHeight,
            DXGI_FORMAT_R11G11B10_FLOAT,
            commonBindings);
        auto contrastDestination = createTestTexture(
            device,
            contrastAtlasWidth,
            contrastHeight,
            DXGI_FORMAT_R11G11B10_FLOAT,
            commonBindings);
        context->ClearRenderTargetView(
            contrastSource.rtv.Get(),
            sourceValue.data());
        context->ClearRenderTargetView(
            contrastDestination.rtv.Get(),
            destinationSentinel.data());
        const auto contrastBaselineExecution = contrastExecutor.execute(
            contrastSource.texture.Get(),
            contrastDestination.texture.Get(),
            nativeResources);
        require(contrastBaselineExecution.accepted(),
            "WARP contrast baseline execution failed");
        constexpr std::uint32_t contactPixelX = 92;
        constexpr std::uint32_t contactPixelY = 128;
        const auto contrastBaseline =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device,
                context.Get(),
                contrastDestination.texture.Get(),
                contactPixelX,
                contactPixelY));
        constexpr std::uint32_t contrastLineStart = 64;
        constexpr std::uint32_t contrastLineStep = 4;
        constexpr std::size_t contrastLineSamples = 32;
        std::array<float, contrastLineSamples> contrastBaselineLine{};
        for (std::size_t index = 0;
             index < contrastBaselineLine.size();
             ++index) {
            contrastBaselineLine[index] =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            contrastLineStart +
                                static_cast<std::uint32_t>(index) *
                                    contrastLineStep,
                            contactPixelY)));
        }

        std::vector<float> contrastDepth(
            contrastAtlasWidth * contrastHeight,
            0.75F);
        for (std::uint32_t y = 0; y < contrastHeight; ++y) {
            for (std::uint32_t x = 0; x < contrastEyeWidth; ++x) {
                if ((((x / 13U) + (y / 13U)) & 1U) != 0) {
                    contrastDepth[y * contrastAtlasWidth + x] = 0.35F;
                }
            }
        }
        D3D11_TEXTURE2D_DESC contrastDepthDescription{};
        contrastDepthDescription.Width = contrastAtlasWidth;
        contrastDepthDescription.Height = contrastHeight;
        contrastDepthDescription.MipLevels = 1;
        contrastDepthDescription.ArraySize = 1;
        contrastDepthDescription.Format = DXGI_FORMAT_R32_TYPELESS;
        contrastDepthDescription.SampleDesc = { 1, 0 };
        contrastDepthDescription.Usage = D3D11_USAGE_DEFAULT;
        contrastDepthDescription.BindFlags =
            D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA contrastDepthData{
            contrastDepth.data(),
            contrastAtlasWidth * sizeof(float),
            0,
        };
        Microsoft::WRL::ComPtr<ID3D11Texture2D> contrastSceneDepth;
        require(SUCCEEDED(device->CreateTexture2D(
                    &contrastDepthDescription,
                    &contrastDepthData,
                    contrastSceneDepth.GetAddressOf())) &&
                contrastSceneDepth,
            "Could not create discontinuous WARP scene depth");
        require(
            readFloatPixel(
                device,
                context.Get(),
                contrastSceneDepth.Get(),
                0,
                0) == 0.75F &&
                readFloatPixel(
                    device,
                    context.Get(),
                    contrastSceneDepth.Get(),
                    16,
                    0) == 0.35F &&
                readFloatPixel(
                    device,
                    context.Get(),
                    contrastSceneDepth.Get(),
                    contrastEyeWidth + 16,
                    0) == 0.75F,
            "Discontinuous WARP scene-depth upload lost its pattern");
        const effects_10_5::renderer::EffectsDepthResource
            contrastDepthResource{
                .texture = contrastSceneDepth.Get(),
                .description = contrastDepthDescription,
                .shaderResourceFormat = DXGI_FORMAT_R32_FLOAT,
                .epoch = 8,
            };
        auto contrastCamera = camera;
        contrastCamera.epoch = contrastDepthResource.epoch;
        const effects_10_5::renderer::EffectsExecutionOptions
            contrastSsaoOptions{
                .depth = &contrastDepthResource,
                .camera = &contrastCamera,
                .enableSsao = true,
            };
        const auto contrastSsaoExecution = contrastExecutor.execute(
            contrastSource.texture.Get(),
            contrastDestination.texture.Get(),
            nativeResources,
            contrastSsaoOptions);
        require(contrastSsaoExecution.accepted() &&
                contrastSsaoExecution.ssaoConfigured &&
                contrastSsaoExecution.ssaoEnabled &&
                contrastSsaoExecution.ssaoExecuted &&
                contrastSsaoExecution.drawSubmissions == 35,
            "WARP discontinuous-depth SSAO execution failed at stage " +
                std::to_string(contrastSsaoExecution.failedStage));
        context->Flush();
        (void)readPackedPixel(
            device,
            context.Get(),
            contrastDestination.texture.Get(),
            0);
        effects_10_5::renderer::SsaoSignalProbeCapture
            contrastSignalCapture;
        for (std::uint32_t attempt = 0;
             attempt < effects_10_5::renderer::kSsaoSignalProbeMaxPolls &&
                 !contrastSignalCapture.available;
             ++attempt) {
            const auto pollingExecution = contrastExecutor.execute(
                contrastSource.texture.Get(),
                contrastDestination.texture.Get(),
                nativeResources,
                contrastSsaoOptions);
            require(pollingExecution.accepted(),
                "WARP contrast signal-probe polling frame failed");
            if (pollingExecution.ssaoSignalProbe.available) {
                contrastSignalCapture = pollingExecution.ssaoSignalProbe;
            }
        }
        require(contrastSignalCapture.succeeded(),
            "WARP contrast signal probe did not complete");
        const auto contrastOccluded =
            effects_10_5::renderer::decodeR11G11B10(readPackedPixel(
                device,
                context.Get(),
                contrastDestination.texture.Get(),
                contactPixelX,
                contactPixelY));
        float strongestContactRatio = 1.0F;
        bool rightEyeNeutral = true;
        for (std::size_t index = 0;
             index < contrastBaselineLine.size();
             ++index) {
            const auto x = contrastLineStart +
                static_cast<std::uint32_t>(index) * contrastLineStep;
            const auto occludedLuminance =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            x,
                            contactPixelY)));
            const auto rightEyeLuminance =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            contrastEyeWidth + x,
                            contactPixelY)));
            rightEyeNeutral = rightEyeNeutral &&
                std::abs(
                    rightEyeLuminance - contrastBaselineLine[index]) <
                    1.0e-4F;
            if (contrastBaselineLine[index] > 1.0e-5F) {
                strongestContactRatio = std::min(
                    strongestContactRatio,
                    occludedLuminance / contrastBaselineLine[index]);
            }
        }
        require(
            strongestContactRatio < 0.99F &&
                strongestContactRatio > 0.35F &&
                rightEyeNeutral &&
                contrastSignalCapture.rawVisibility.minimum < 0.99F &&
                contrastSignalCapture.rawVisibility.mean > 0.70F &&
                contrastSignalCapture.filteredVisibility.mean > 0.70F &&
                contrastSignalCapture.surfaceDistance.maximum -
                        contrastSignalCapture.surfaceDistance.minimum >
                    0.1F,
            "Discontinuous synthetic depth did not produce visible contact occlusion: baseline=" +
                std::to_string(effects_10_5::renderer::linearLuminance(
                    contrastBaseline)) +
                ", occluded=" +
                std::to_string(effects_10_5::renderer::linearLuminance(
                    contrastOccluded)) +
                ", strongestRatio=" +
                std::to_string(strongestContactRatio) +
                ", rightEyeNeutral=" +
                std::to_string(rightEyeNeutral) +
                ", rawVisibilityMin=" +
                std::to_string(
                    contrastSignalCapture.rawVisibility.minimum) +
                ", rawVisibilityMean=" +
                std::to_string(
                    contrastSignalCapture.rawVisibility.mean) +
                ", filteredVisibilityMin=" +
                std::to_string(
                    contrastSignalCapture.filteredVisibility.minimum) +
                ", filteredVisibilityMean=" +
                std::to_string(
                    contrastSignalCapture.filteredVisibility.mean) +
                ", surfaceDistanceMinMax=" +
                std::to_string(
                    contrastSignalCapture.surfaceDistance.minimum) +
                "/" +
                std::to_string(
                    contrastSignalCapture.surfaceDistance.maximum));

        std::vector<float> contactShadowDepth(
            contrastAtlasWidth * contrastHeight,
            0.60F);
        constexpr std::uint32_t contactOccluderStart = 128;
        constexpr std::uint32_t contactOccluderEnd = 140;
        for (std::uint32_t y = 0; y < contrastHeight; ++y) {
            for (std::uint32_t x = contactOccluderStart;
                 x < contactOccluderEnd;
                 ++x) {
                contactShadowDepth[y * contrastAtlasWidth + x] = 0.50F;
            }
        }
        const D3D11_SUBRESOURCE_DATA contactShadowDepthData{
            contactShadowDepth.data(),
            contrastAtlasWidth * sizeof(float),
            0,
        };
        Microsoft::WRL::ComPtr<ID3D11Texture2D> contactShadowSceneDepth;
        require(SUCCEEDED(device->CreateTexture2D(
                    &contrastDepthDescription,
                    &contactShadowDepthData,
                    contactShadowSceneDepth.GetAddressOf())) &&
                contactShadowSceneDepth,
            "Could not create contact-shadow WARP scene depth");
        const effects_10_5::renderer::EffectsDepthResource
            contactShadowDepthResource{
                .texture = contactShadowSceneDepth.Get(),
                .description = contrastDepthDescription,
                .shaderResourceFormat = DXGI_FORMAT_R32_FLOAT,
                .epoch = 9,
            };
        auto contactShadowCamera = camera;
        contactShadowCamera.epoch = contactShadowDepthResource.epoch;
        auto contactShadowLight = directionalLight;
        contactShadowLight.surfaceToLight = { 0.6F, 0.0F, -0.8F };
        contactShadowLight.epoch = contactShadowDepthResource.epoch;
        const effects_10_5::renderer::EffectsExecutionOptions
            contrastContactShadowOptions{
                .depth = &contactShadowDepthResource,
                .camera = &contactShadowCamera,
                .directionalLight = &contactShadowLight,
                .enableDetailedShadows = true,
            };
        const auto contrastContactShadowExecution = contrastExecutor.execute(
            contrastSource.texture.Get(),
            contrastDestination.texture.Get(),
            nativeResources,
            contrastContactShadowOptions);
        require(contrastContactShadowExecution.accepted() &&
                contrastContactShadowExecution.detailedShadowsExecuted &&
                contrastContactShadowExecution.drawSubmissions == 26,
            "WARP contact-shadow occluder execution failed at stage " +
                std::to_string(
                    contrastContactShadowExecution.failedStage));
        const auto contactBaselineLuminance =
            effects_10_5::renderer::linearLuminance(contrastBaseline);
        float strongestDirectionalContactRatio = 1.0F;
        bool contactRightEyeNeutral = true;
        for (std::uint32_t x = 112; x < contactOccluderStart; x += 2) {
            const auto leftLuminance =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            x,
                            contactPixelY)));
            const auto rightLuminance =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            contrastEyeWidth + x,
                            contactPixelY)));
            strongestDirectionalContactRatio = std::min(
                strongestDirectionalContactRatio,
                leftLuminance / contactBaselineLuminance);
            contactRightEyeNeutral = contactRightEyeNeutral &&
                std::abs(rightLuminance - contactBaselineLuminance) < 0.01F;
        }
        require(strongestDirectionalContactRatio < 0.98F &&
                strongestDirectionalContactRatio > 0.40F &&
                contactRightEyeNeutral,
            "Synthetic directional occluder did not produce a bounded left-eye contact shadow: ratio=" +
                std::to_string(strongestDirectionalContactRatio) +
                ", rightEyeNeutral=" +
                std::to_string(contactRightEyeNeutral));

        std::vector<float> slopeDepth(
            contrastAtlasWidth * contrastHeight);
        for (std::uint32_t y = 0; y < contrastHeight; ++y) {
            for (std::uint32_t x = 0; x < contrastAtlasWidth; ++x) {
                const auto eyeX = x % contrastEyeWidth;
                slopeDepth[y * contrastAtlasWidth + x] =
                    0.45F + 0.2F * static_cast<float>(eyeX) /
                        static_cast<float>(contrastEyeWidth - 1U);
            }
        }
        const D3D11_SUBRESOURCE_DATA slopeDepthData{
            slopeDepth.data(),
            contrastAtlasWidth * sizeof(float),
            0,
        };
        Microsoft::WRL::ComPtr<ID3D11Texture2D> slopeSceneDepth;
        require(SUCCEEDED(device->CreateTexture2D(
                    &contrastDepthDescription,
                    &slopeDepthData,
                    slopeSceneDepth.GetAddressOf())) &&
                slopeSceneDepth,
            "Could not create oblique-plane WARP scene depth");
        const effects_10_5::renderer::EffectsDepthResource
            slopeDepthResource{
                .texture = slopeSceneDepth.Get(),
                .description = contrastDepthDescription,
                .shaderResourceFormat = DXGI_FORMAT_R32_FLOAT,
                .epoch = 9,
            };
        auto slopeCamera = camera;
        slopeCamera.epoch = slopeDepthResource.epoch;
        const effects_10_5::renderer::EffectsExecutionOptions
            slopeSsaoOptions{
                .depth = &slopeDepthResource,
                .camera = &slopeCamera,
                .enableSsao = true,
            };
        effects_10_5::renderer::EffectsExecutor slopeExecutor;
        result = E_FAIL;
        failedStage = 0;
        require(slopeExecutor.initialize(
                    device, program, result, failedStage),
            "WARP oblique-plane executor initialization failed at stage " +
                std::to_string(failedStage));
        const auto slopeExecution = slopeExecutor.execute(
            contrastSource.texture.Get(),
            contrastDestination.texture.Get(),
            nativeResources,
            slopeSsaoOptions);
        require(slopeExecution.accepted() &&
                slopeExecution.ssaoExecuted &&
                slopeExecution.drawSubmissions == 35,
            "WARP oblique-plane SSAO execution failed at stage " +
                std::to_string(slopeExecution.failedStage));
        context->Flush();
        (void)readPackedPixel(
            device,
            context.Get(),
            contrastDestination.texture.Get(),
            0);
        effects_10_5::renderer::SsaoSignalProbeCapture slopeSignalCapture;
        for (std::uint32_t attempt = 0;
             attempt < effects_10_5::renderer::kSsaoSignalProbeMaxPolls &&
                 !slopeSignalCapture.available;
             ++attempt) {
            const auto pollingExecution = slopeExecutor.execute(
                contrastSource.texture.Get(),
                contrastDestination.texture.Get(),
                nativeResources,
                slopeSsaoOptions);
            require(pollingExecution.accepted(),
                "WARP oblique-plane signal-probe polling frame failed");
            if (pollingExecution.ssaoSignalProbe.available) {
                slopeSignalCapture = pollingExecution.ssaoSignalProbe;
            }
        }
        require(slopeSignalCapture.succeeded() &&
                slopeSignalCapture.surfaceSamples != 0 &&
                slopeSignalCapture.rawVisibility.minimum >= 0.99F &&
                slopeSignalCapture.filteredVisibility.minimum >= 0.99F &&
                slopeSignalCapture.surfaceDistance.maximum -
                        slopeSignalCapture.surfaceDistance.minimum >
                    0.1F,
            "Oblique synthetic plane acquired false occlusion: raw=" +
                std::to_string(slopeSignalCapture.rawVisibility.minimum) +
                "/" +
                std::to_string(slopeSignalCapture.rawVisibility.mean) +
                ", filtered=" +
                std::to_string(
                    slopeSignalCapture.filteredVisibility.minimum) +
                "/" +
                std::to_string(
                    slopeSignalCapture.filteredVisibility.mean));

        std::vector<float> stepDepth(
            contrastAtlasWidth * contrastHeight,
            0.75F);
        for (std::uint32_t y = 0; y < contrastHeight; ++y) {
            for (std::uint32_t x = contrastEyeWidth / 2U;
                 x < contrastEyeWidth;
                 ++x) {
                stepDepth[y * contrastAtlasWidth + x] = 0.35F;
            }
        }
        const D3D11_SUBRESOURCE_DATA stepDepthData{
            stepDepth.data(),
            contrastAtlasWidth * sizeof(float),
            0,
        };
        Microsoft::WRL::ComPtr<ID3D11Texture2D> stepSceneDepth;
        require(SUCCEEDED(device->CreateTexture2D(
                    &contrastDepthDescription,
                    &stepDepthData,
                    stepSceneDepth.GetAddressOf())) &&
                stepSceneDepth,
            "Could not create silhouette-step WARP scene depth");
        const effects_10_5::renderer::EffectsDepthResource stepDepthResource{
            .texture = stepSceneDepth.Get(),
            .description = contrastDepthDescription,
            .shaderResourceFormat = DXGI_FORMAT_R32_FLOAT,
            .epoch = 10,
        };
        auto stepCamera = camera;
        stepCamera.epoch = stepDepthResource.epoch;
        const effects_10_5::renderer::EffectsExecutionOptions
            stepSsaoOptions{
                .depth = &stepDepthResource,
                .camera = &stepCamera,
                .enableSsao = true,
            };
        effects_10_5::renderer::EffectsExecutor stepExecutor;
        result = E_FAIL;
        failedStage = 0;
        require(stepExecutor.initialize(
                    device, program, result, failedStage),
            "WARP silhouette-step executor initialization failed at stage " +
                std::to_string(failedStage));
        const auto stepBaselineExecution = stepExecutor.execute(
            contrastSource.texture.Get(),
            contrastDestination.texture.Get(),
            nativeResources);
        require(stepBaselineExecution.accepted(),
            "WARP silhouette-step baseline execution failed");
        constexpr std::uint32_t stepLineStride = 4;
        constexpr std::size_t stepLineSamples =
            contrastEyeWidth / stepLineStride;
        std::array<float, stepLineSamples> stepBaselineLeft{};
        std::array<float, stepLineSamples> stepBaselineRight{};
        for (std::size_t index = 0; index < stepLineSamples; ++index) {
            const auto x = static_cast<std::uint32_t>(index) *
                stepLineStride;
            stepBaselineLeft[index] =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            x,
                            contactPixelY)));
            stepBaselineRight[index] =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            contrastEyeWidth + x,
                            contactPixelY)));
        }
        const auto stepSsaoExecution = stepExecutor.execute(
            contrastSource.texture.Get(),
            contrastDestination.texture.Get(),
            nativeResources,
            stepSsaoOptions);
        require(stepSsaoExecution.accepted() &&
                stepSsaoExecution.ssaoExecuted,
            "WARP silhouette-step SSAO execution failed at stage " +
                std::to_string(stepSsaoExecution.failedStage));
        float strongestStepContactRatio = 1.0F;
        bool stepFarFieldNeutral = true;
        bool stepRightEyeNeutral = true;
        for (std::size_t index = 0; index < stepLineSamples; ++index) {
            const auto x = static_cast<std::uint32_t>(index) *
                stepLineStride;
            const auto leftLuminance =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            x,
                            contactPixelY)));
            const auto rightLuminance =
                effects_10_5::renderer::linearLuminance(
                    effects_10_5::renderer::decodeR11G11B10(
                        readPackedPixel(
                            device,
                            context.Get(),
                            contrastDestination.texture.Get(),
                            contrastEyeWidth + x,
                            contactPixelY)));
            if (x >= 104U && x < contrastEyeWidth / 2U &&
                stepBaselineLeft[index] > 1.0e-5F) {
                strongestStepContactRatio = std::min(
                    strongestStepContactRatio,
                    leftLuminance / stepBaselineLeft[index]);
            }
            if (x <= 88U || x >= 168U) {
                stepFarFieldNeutral = stepFarFieldNeutral &&
                    std::abs(
                        leftLuminance - stepBaselineLeft[index]) <
                        1.0e-4F;
            }
            stepRightEyeNeutral = stepRightEyeNeutral &&
                std::abs(
                    rightLuminance - stepBaselineRight[index]) <
                    1.0e-4F;
        }
        require(strongestStepContactRatio < 0.99F &&
                strongestStepContactRatio > 0.5F &&
                stepFarFieldNeutral &&
                stepRightEyeNeutral,
            "Silhouette-step occlusion escaped its local footprint: ratio=" +
                std::to_string(strongestStepContactRatio) +
                ", farFieldNeutral=" +
                std::to_string(stepFarFieldNeutral) +
                ", rightEyeNeutral=" +
                std::to_string(stepRightEyeNeutral));
        std::cout
            << "SSAO WARP signal: dense raw min/mean="
            << contrastSignalCapture.rawVisibility.minimum << "/"
            << contrastSignalCapture.rawVisibility.mean
            << ", dense filtered min/mean="
            << contrastSignalCapture.filteredVisibility.minimum << "/"
            << contrastSignalCapture.filteredVisibility.mean
            << ", dense contact ratio=" << strongestContactRatio
            << ", slope raw minimum="
            << slopeSignalCapture.rawVisibility.minimum
            << ", bounded step ratio=" << strongestStepContactRatio
            << ".\n";

        const auto sourcePacked = readPackedPixel(
            device,
            context.Get(),
            source.texture.Get(),
            0);
        constexpr std::array<float, 4> black{};
        context->ClearRenderTargetView(source.rtv.Get(), black.data());
        context->ClearRenderTargetView(destination.rtv.Get(), black.data());
        executor.captureNativeDestinationBeforeStock(
            destination.texture.Get());
        executor.captureNativeScratchAfterStock(source.texture.Get());
        const auto blackSchedulingExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources);
        require(blackSchedulingExecution.accepted(),
            "WARP startup-black scheduling frame failed");
        context->Flush();
        (void)readPackedPixel(
            device,
            context.Get(),
            source.texture.Get(),
            0);
        bool blackCaptureRejected = false;
        for (std::uint32_t attempt = 0;
             attempt <
                 effects_10_5::renderer::kOutputTransferProbeMaxPolls;
             ++attempt) {
            const auto pollingExecution = executor.execute(
                source.texture.Get(),
                destination.texture.Get(),
                nativeResources);
            require(pollingExecution.accepted(),
                "WARP startup-black polling frame failed");
            require(!pollingExecution.outputTransferProbe.available,
                "WARP transfer probe published a startup-black capture");
            if (executor.needsNativeControlCapture()) {
                blackCaptureRejected = true;
                break;
            }
        }
        require(blackCaptureRejected,
            "WARP transfer probe did not rearm after startup black");

        context->ClearRenderTargetView(source.rtv.Get(), sourceValue.data());
        context->ClearRenderTargetView(
            destination.rtv.Get(),
            destinationSentinel.data());
        require(executor.needsNativeControlCapture(),
            "WARP executor did not request native control inputs");
        executor.captureNativeDestinationBeforeStock(
            destination.texture.Get());
        executor.captureNativeScratchAfterStock(source.texture.Get());
        effects_10_5::renderer::OutputTransferProbeCapture transferCapture;
        const auto schedulingExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources);
        require(schedulingExecution.accepted(),
            "WARP transfer-probe scheduling frame failed");
        // WARP has no swap-chain Present in this harness. Submit and
        // synchronize the queued work to model that frame boundary without
        // weakening the production DONOTFLUSH contract.
        context->Flush();
        (void)readPackedPixel(
            device,
            context.Get(),
            source.texture.Get(),
            0);
        for (std::uint32_t attempt = 0;
             attempt <
                     effects_10_5::renderer::kOutputTransferProbeMaxPolls &&
                 !transferCapture.available;
             ++attempt) {
            const auto pollingExecution = executor.execute(
                source.texture.Get(),
                destination.texture.Get(),
                nativeResources);
            require(pollingExecution.accepted(),
                "WARP transfer-probe polling frame failed");
            if (pollingExecution.outputTransferProbe.available) {
                transferCapture = pollingExecution.outputTransferProbe;
            }
        }
        require(transferCapture.succeeded(),
            "WARP transfer probe did not complete after harness submission; result=" +
                std::to_string(static_cast<std::int32_t>(
                    transferCapture.result)));
        require(transferCapture.rejectedBlackCaptures == 1,
            "WARP transfer probe lost its startup-black rejection count");
        require(std::ranges::all_of(
                    transferCapture.source,
                    [sourcePacked](const auto value) noexcept {
                        return value == sourcePacked;
                    }),
            "WARP transfer probe did not retain the first-frame source");
        require(std::ranges::all_of(
                    transferCapture.stock,
                    [sentinel](const auto value) noexcept {
                        return value == sentinel;
                    }),
            "WARP transfer probe did not capture stock before commit");
        require(std::ranges::all_of(
                    transferCapture.custom,
                    [sentinel](const auto value) noexcept {
                        return value != 0 && value != sentinel;
                    }),
            "WARP transfer probe did not capture private custom output");
        require(std::ranges::all_of(
                    transferCapture.originalGenerated,
                    [sentinel](const auto value) noexcept {
                        return value != 0 && value != sentinel;
                    }),
            "WARP transfer probe did not capture generated-bloom control");
        require(std::ranges::all_of(
                    transferCapture.originalPreStockDestination,
                    [](const auto value) noexcept {
                        return value != 0;
                    }),
            "WARP transfer probe did not capture pre-stock control");
        require(std::ranges::all_of(
                    transferCapture.originalScratch4A,
                    [](const auto value) noexcept {
                        return value != 0;
                    }),
            "WARP transfer probe did not capture scratch control");
        const auto adaptationPacked = readPackedPixel(
            device,
            context.Get(),
            adaptation.texture.Get(),
            0);
        require(transferCapture.adaptation == adaptationPacked,
            "WARP transfer probe did not capture live adaptation");
        const auto decodedTransferSource =
            effects_10_5::renderer::decodeR11G11B10(
                transferCapture.source[0]);
        require(decodedTransferSource.red > 0.0F &&
                decodedTransferSource.green > 0.0F &&
                decodedTransferSource.blue > 0.0F,
            "WARP transfer probe packed-float decoding failed");

        D3D11_PRIMITIVE_TOPOLOGY restoredTopology{};
        context->IAGetPrimitiveTopology(&restoredTopology);
        require(restoredTopology == D3D11_PRIMITIVE_TOPOLOGY_LINELIST,
            "WARP executor did not restore the caller's context state");

        const auto left = readPackedPixel(
            device,
            context.Get(),
            destination.texture.Get(),
            0);
        const auto right = readPackedPixel(
            device,
            context.Get(),
            destination.texture.Get(),
            4);
        require(left != 0 && left != sentinel,
            "WARP executor produced a null or untouched left eye");
        require(right == left,
            "WARP executor produced divergent output for identical eyes");

        auto rightEyeSource = createTestTexture(
            device,
            4,
            4,
            DXGI_FORMAT_R11G11B10_FLOAT,
            commonBindings);
        constexpr std::array<float, 4> distinctRightValue{
            0.8F,
            0.05F,
            0.05F,
            1.0F,
        };
        context->ClearRenderTargetView(
            rightEyeSource.rtv.Get(),
            distinctRightValue.data());
        context->CopySubresourceRegion(
            source.texture.Get(),
            0,
            4,
            0,
            0,
            rightEyeSource.texture.Get(),
            0,
            nullptr);
        context->ClearRenderTargetView(
            destination.rtv.Get(),
            destinationSentinel.data());

        const auto reusedExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources);
        require(reusedExecution.accepted() &&
                !reusedExecution.resourcesCreated &&
                reusedExecution.drawSubmissions == 20 &&
                reusedExecution.copySubmissions == 2 &&
                reusedExecution.directAtlasCommit,
            "WARP executor did not safely reuse its stereo resource graph");
        const auto reusedLeft = readPackedPixel(
            device,
            context.Get(),
            destination.texture.Get(),
            0);
        const auto distinctRight = readPackedPixel(
            device,
            context.Get(),
            destination.texture.Get(),
            4);
        require(reusedLeft == left,
            "WARP executor changed the unchanged left-eye result");
        require(distinctRight != 0 && distinctRight != sentinel &&
                distinctRight != reusedLeft,
            "WARP executor mixed or ignored distinct stereo eye input");

        context->ClearRenderTargetView(
            destination.rtv.Get(), destinationSentinel.data());
        const effects_10_5::renderer::EffectsNativeResources
            fallbackNativeResources{
                .adaptation = adaptation.texture.Get(),
            };
        const auto fallbackExecution = executor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            fallbackNativeResources);
        require(fallbackExecution.accepted() &&
                fallbackExecution.resourcesCreated &&
                !fallbackExecution.directAtlasCommit &&
                fallbackExecution.drawSubmissions == 20 &&
                fallbackExecution.expectedDrawSubmissions == 20 &&
                fallbackExecution.copySubmissions == 4 &&
                fallbackExecution.expectedCopySubmissions == 4,
            "WARP executor did not retain its private-output compatibility fallback");

        const auto bloomIndex = static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kBloom);
        preset.hostPolicy.useOriginalPostProcessing = true;
        preset.hostPolicy.useOriginalBloom = true;
        preset.effects[bloomIndex].enabled = false;
        program.effects[bloomIndex] = nullptr;
        effects_10_5::renderer::EffectsExecutor originalResourceExecutor;
        result = E_FAIL;
        failedStage = 0;
        require(originalResourceExecutor.initialize(
                    device, program, result, failedStage),
            "WARP original-resource executor initialization failed at stage " +
                std::to_string(failedStage));
        require(originalResourceExecutor.requiresNativeBloom(),
            "original bloom policy must require the native bloom atlas");
        context->ClearRenderTargetView(source.rtv.Get(), sourceValue.data());
        context->ClearRenderTargetView(
            destination.rtv.Get(), destinationSentinel.data());
        const effects_10_5::renderer::EffectsNativeResources
            originalNativeResources{
                .adaptation = adaptation.texture.Get(),
                .bloomAtlas = source.texture.Get(),
                .destinationView = destination.rtv.Get(),
            };
        const auto originalExecution = originalResourceExecutor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            originalNativeResources);
        require(originalExecution.accepted() &&
                originalExecution.resourcesCreated &&
                originalExecution.drawSubmissions == 8 &&
                originalExecution.expectedDrawSubmissions == 8 &&
                originalExecution.copySubmissions == 4 &&
                originalExecution.expectedCopySubmissions == 4 &&
                originalExecution.directAtlasCommit,
            "WARP original-resource path did not execute the expected stereo transaction");
        const auto originalLeft = readPackedPixel(
            device,
            context.Get(),
            destination.texture.Get(),
            0);
        require(originalLeft != 0 && originalLeft != sentinel &&
                originalLeft != left,
            "UseOriginalPostProcessing did not override the configured custom main technique");

        preset.hostPolicy.useOriginalPostProcessing = false;
        preset.hostPolicy.useOriginalBloom = false;
        preset.effects[bloomIndex].enabled = true;
        program.effects[bloomIndex] = bloom;

        const auto adaptationIndex = static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kAdaptation);
        preset.hostPolicy.useOriginalAdaptation = false;
        preset.effects[adaptationIndex].requestedEnabled = true;
        preset.effects[adaptationIndex].enabled = true;
        program.effects[adaptationIndex] = adaptationEffect;
        effects_10_5::renderer::EffectsExecutor customAdaptationExecutor;
        result = E_FAIL;
        failedStage = 0;
        require(customAdaptationExecutor.initialize(
                    device, program, result, failedStage),
            "WARP custom-adaptation executor initialization failed at stage " +
                std::to_string(failedStage));
        context->ClearRenderTargetView(source.rtv.Get(), sourceValue.data());
        context->ClearRenderTargetView(
            destination.rtv.Get(), destinationSentinel.data());
        const auto customExecution = customAdaptationExecutor.execute(
            source.texture.Get(),
            destination.texture.Get(),
            nativeResources);
        require(customExecution.accepted() &&
                customExecution.resourcesCreated &&
                customExecution.drawSubmissions == 24 &&
                customExecution.expectedDrawSubmissions == 24 &&
                customExecution.copySubmissions == 2 &&
                customExecution.expectedCopySubmissions == 2 &&
                customExecution.directAtlasCommit,
            "WARP custom-adaptation stereo transaction is incomplete");

        constexpr auto timeSeparatedSource = R"fx(
Texture2D TextureColor;
SamplerState LinearSampler;
float Exposure = 1.0;
float ExposureDawn <
    string UIName = "Dawn - Exposure";
    string Separation = "Weather";
> = 2.0;
float ExposureDay <
    string UIName = "Day - Exposure";
    string Separation = "Weather";
> = 6.0;
float ExposureInterior <
    string UIName = "Interior - Exposure";
    string Separation = "Weather";
> = 9.0;
float4 TimeSeparatedPS(float4 position : SV_POSITION,
                       float2 uv : TEXCOORD0) : SV_Target
{
    return TextureColor.SampleLevel(LinearSampler, uv, 0) *
        (Exposure + 0.00001 *
            (ExposureDawn + ExposureDay + ExposureInterior));
}
technique11 Draw
{
    pass P0
    {
        SetPixelShader(CompileShader(ps_5_0, TimeSeparatedPS()));
    }
}
)fx";
        const auto timeSeparatedEffect = compileEffectSource(
            device,
            timeSeparatedSource,
            "effects_10_5TimeSeparated.fx");
        auto timeSeparatedPreset = preset;
        timeSeparatedPreset.multipleWeathers = false;
        timeSeparatedPreset.weatherSettings.clear();
        timeSeparatedPreset.weatherIndex.clear();
        for (auto& stage : timeSeparatedPreset.effects) {
            stage.enabled = false;
        }
        const auto mainIndex = static_cast<std::size_t>(
            effects_10_5::profile::EffectSlot::kEffect);
        timeSeparatedPreset.effects[mainIndex].present = true;
        timeSeparatedPreset.effects[mainIndex].enabled = true;
        timeSeparatedPreset.effects[mainIndex].settings = {};
        program.effects = {};
        program.effects[mainIndex] = timeSeparatedEffect.Get();
        program.preset = &timeSeparatedPreset;
        program.customTextures = {};
        program.paletteTexture = nullptr;
        effects_10_5::renderer::EffectsExecutor timeSeparatedExecutor;
        result = E_FAIL;
        failedStage = 0;
        require(timeSeparatedExecutor.initialize(
                    device, program, result, failedStage),
            "WARP time-separated executor initialization failed at stage " +
                std::to_string(failedStage));
        constexpr std::array<float, 4> blendedExteriorTime{
            0.25F,
            0.0F,
            0.75F,
            0.0F,
        };
        constexpr std::array<float, 4> noSecondaryTime{};
        require(timeSeparatedExecutor.applyWeather(
                    0,
                    0,
                    0.0F,
                    false,
                    blendedExteriorTime,
                    noSecondaryTime,
                    result,
                    failedStage),
            "WARP exterior time interpolation failed at stage " +
                std::to_string(failedStage));
        auto* exposure = timeSeparatedEffect->GetVariableByName(
            "Exposure")->AsScalar();
        float exposureValue{};
        require(exposure && exposure->IsValid() &&
                SUCCEEDED(exposure->GetFloat(&exposureValue)) &&
                exposureValue == 5.0F,
            "WARP time interpolation did not blend Dawn and Day");
        require(timeSeparatedExecutor.applyWeather(
                    0,
                    0,
                    0.0F,
                    true,
                    noSecondaryTime,
                    noSecondaryTime,
                    result,
                    failedStage),
            "WARP interior time interpolation failed at stage " +
                std::to_string(failedStage));
        require(SUCCEEDED(exposure->GetFloat(&exposureValue)) &&
                exposureValue == 9.0F,
            "WARP time interpolation did not select Interior");
    }
}

int main()
{
    const std::filesystem::path profileRoot{ EFFECTS_10_5_PROFILE_ROOT };
    const auto fxRoot = profileRoot / "enbseries";
    require(std::filesystem::is_regular_file(profileRoot / "enbseries.ini"),
        "The checked Next-Gen Lighting profile is unavailable");

    const auto profile = readIni(profileRoot / "enbseries.ini");
    require(iniBool(profile, "GLOBAL", "UseEffect"),
        "Next-Gen Lighting must enable its effect chain");
    require(!iniBool(profile, "EFFECT", "UseOriginalPostProcessing"),
        "The reference preset must use its custom tonemap");
    require(iniBool(profile, "EFFECT", "UseOriginalAdaptation"),
        "The reference preset requires original FO4VR adaptation");
    require(iniBool(profile, "EFFECT", "EnableBloom"),
        "The reference preset requires bloom");
    require(iniBool(profile, "EFFECT", "EnablePostPassShader"),
        "The reference preset requires its post-pass");
    require(!iniBool(profile, "EFFECT", "EnableAdaptation"),
        "Custom ENB adaptation must remain disabled");
    require(!iniBool(profile, "EFFECT", "EnableLens"),
        "Lens must remain disabled in the reference configuration");
    require(iniBool(profile, "COLORCORRECTION", "UsePaletteTexture") &&
            iniBool(profile, "COLORCORRECTION", "UseProceduralCorrection"),
        "Both color-correction compile macros are required");
    std::error_code missingPaletteError;
    require(!std::filesystem::exists(
                profileRoot / "enbpalette.bmp",
                missingPaletteError) &&
            !missingPaletteError,
        "The reference preset must exercise the no-error identity-palette fallback");

    constexpr bool depthOfFieldSupported = false;
    require(iniBool(profile, "EFFECT", "EnableDepthOfField") &&
            !depthOfFieldSupported,
        "The source preset's active DoF must remain an explicit VR exclusion");

    const auto bloomIni = readIni(fxRoot / "enbbloom.fx.ini");
    const auto adaptationIni = readIni(fxRoot / "enbadaptation.fx.ini");
    const auto effectIni = readIni(fxRoot / "enbeffect.fx.ini");
    const auto postIni = readIni(fxRoot / "enbeffectpostpass.fx.ini");
    const auto lensIni = readIni(fxRoot / "enblens.fx.ini");

    require(selectedTechnique(
                iniInteger(bloomIni, "ENBBLOOM.FX", "TECHNIQUE"),
                { "SinglePassBloom", "MultiPassBloom" }) ==
            "MultiPassBloom",
        "Bloom TECHNIQUE=2 must select the multipass sequence");
    require(selectedTechnique(
                iniInteger(effectIni, "ENBEFFECT.FX", "TECHNIQUE"),
                { "Draw", "ORIGINALPOSTPROCESS" }) == "Draw",
        "Effect TECHNIQUE=0 must select the custom Fallout tonemap");
    require(selectedTechnique(
                iniInteger(postIni, "ENBEFFECTPOSTPASS.FX", "TECHNIQUE"),
                { "CASSharp" }) == "CASSharp",
        "Post-pass TECHNIQUE=1 must select CAS sharpening");
    require(iniInteger(adaptationIni, "ENBADAPTATION.FX", "TECHNIQUE") == 0,
        "Disabled custom adaptation must retain its default technique value");
    require(iniInteger(lensIni, "ENBLENS.FX", "TECHNIQUE") == 0,
        "Disabled lens must retain its default technique value");

    const auto comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    require(SUCCEEDED(comResult), "COM initialization failed for WIC validation");

    auto device = createWarpDevice();
    const auto bloom = compileEffect(device.Get(), fxRoot, "enbbloom.fx");
    const auto adaptation =
        compileEffect(device.Get(), fxRoot, "enbadaptation.fx");
    const auto effect = compileEffect(device.Get(), fxRoot, "enbeffect.fx");
    const auto post =
        compileEffect(device.Get(), fxRoot, "enbeffectpostpass.fx");
    const auto lens = compileEffect(device.Get(), fxRoot, "enblens.fx");

    (void)requireTechnique(bloom.Get(), "SinglePassBloom");
    constexpr const char* bloomSequence[]{
        "MultiPassBloom",
        "MultiPassBloom1",
        "MultiPassBloom2",
        "MultiPassBloom3",
        "MultiPassBloom4",
        "MultiPassBloom5",
    };
    constexpr const char* bloomTargets[]{
        "RenderTarget512",
        "RenderTarget256",
        "RenderTarget128",
        "RenderTarget64",
        "RenderTarget32",
        "",
    };
    for (std::size_t index = 0; index < std::size(bloomSequence); ++index) {
        auto* technique = requireTechnique(bloom.Get(), bloomSequence[index]);
        require(annotation(technique, "RenderTarget") == bloomTargets[index],
            "Unexpected bloom render-target sequence at " +
                std::string(bloomSequence[index]));
    }
    requireVariable(bloom.Get(), "TextureDownsampled");
    requireVariable(bloom.Get(), "TextureColor");

    (void)requireTechnique(adaptation.Get(), "Downsample");
    (void)requireTechnique(adaptation.Get(), "Draw");
    requireVariable(adaptation.Get(), "AdaptationParameters");
    requireVariable(adaptation.Get(), "TextureCurrent");
    requireVariable(adaptation.Get(), "TexturePrevious");

    (void)requireTechnique(effect.Get(), "Draw");
    (void)requireTechnique(effect.Get(), "ORIGINALPOSTPROCESS");
    for (const char* variable : {
             "Params01",
             "ENBParams01",
             "TextureColor",
             "TextureBloom",
             "TextureLens",
             "TextureAdaptation",
             "TexturePalette",
             "ECCSaturation",
             "ENightDayFactor",
             "EInteriorFactor",
         }) {
        requireVariable(effect.Get(), variable);
    }
    requireTextureResource(
        effect.Get(), "textureLutDay", "lut_day.png");
    requireTextureResource(
        effect.Get(), "textureLutNight", "lut_night.png");
    requireTextureResource(
        effect.Get(), "textureLutInterior", "lut_interior.png");

    (void)requireTechnique(post.Get(), "CASSharp");
    requireVariable(post.Get(), "TextureOriginal");
    requireVariable(post.Get(), "TextureColor");
    requireVariable(post.Get(), "ECASSharpAmount");
    requireVariable(post.Get(), "EnableClamp");
    requireVariable(post.Get(), "CASSharpClamp");

    constexpr const char* lensSequence[]{
        "MultiPassLens",
        "MultiPassLens1",
        "MultiPassLens2",
        "MultiPassLens3",
    };
    for (const auto* technique : lensSequence) {
        (void)requireTechnique(lens.Get(), technique);
    }
    requireVariable(lens.Get(), "TextureDownsampled");
    requireVariable(lens.Get(), "TextureColor");

    validateLut(fxRoot / "lut_day.png");
    validateLut(fxRoot / "lut_night.png");
    validateLut(fxRoot / "lut_interior.png");
    validateExecutor(
        device.Get(),
        fxRoot,
        bloom.Get(),
        adaptation.Get(),
        effect.Get(),
        post.Get());

    device.Reset();
    CoUninitialize();
    std::cout
        << "Next-Gen Lighting baseline, five-effect FX11 reflection, "
           "transactional WARP stereo execution, LUT dimensions, "
           "technique selections, and explicit DoF exclusion passed.\n";
    return EXIT_SUCCESS;
}
