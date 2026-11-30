#include <d3dx11effect.h>
#include <Windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include "profile/Effects11Preset.h"
#include "renderer/Effects11EffectGraph.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <stdexcept>
#include <string>

#ifndef EFFECTS_10_5_PROFILE_ROOT
#error EFFECTS_10_5_PROFILE_ROOT must identify the checked profile payload
#endif

namespace
{
    void require(const bool condition, const std::string& message)
    {
        if (!condition) {
            throw std::runtime_error(message);
        }
    }

    [[nodiscard]] std::string readText(
        const std::filesystem::path& path)
    {
        std::ifstream stream(path, std::ios::binary | std::ios::ate);
        require(stream.is_open(), "could not open " + path.string());
        const auto length = stream.tellg();
        require(length >= 0, "could not size " + path.string());
        std::string text(static_cast<std::size_t>(length), '\0');
        stream.seekg(0, std::ios::beg);
        require(stream.read(text.data(), length).good(),
            "could not read " + path.string());
        return text;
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
            try {
                if (!fileName || !data || !byteCount) {
                    return E_INVALIDARG;
                }
                const auto text = readText(root_ / fileName);
                if (text.size() > MAXUINT) {
                    return E_FAIL;
                }
                auto* buffer = new (std::nothrow) char[text.size()];
                if (!buffer) {
                    return E_OUTOFMEMORY;
                }
                std::memcpy(buffer, text.data(), text.size());
                *data = buffer;
                *byteCount = static_cast<UINT>(text.size());
                return S_OK;
            } catch (...) {
                return E_FAIL;
            }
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
        constexpr std::array featureLevels{
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
        };
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        D3D_FEATURE_LEVEL selected{};
        const auto result = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            0,
            featureLevels.data(),
            static_cast<UINT>(featureLevels.size()),
            D3D11_SDK_VERSION,
            device.GetAddressOf(),
            &selected,
            nullptr);
        require(SUCCEEDED(result) && device,
            "could not create WARP D3D11 device");
        require(selected >= D3D_FEATURE_LEVEL_11_0,
            "Effects11 validation requires feature level 11.0");
        return device;
    }

    [[nodiscard]] Microsoft::WRL::ComPtr<ID3DX11Effect> compileEffect(
        ID3D11Device* device,
        const effects_10_5::profile::Effects11Preset& preset,
        const effects_10_5::profile::EffectPreset& effectPreset)
    {
        const auto source = readText(effectPreset.path);
        RootedInclude include(preset.effectsRoot);
        std::array<D3D_SHADER_MACRO, 3> macros{};
        std::size_t macroCount{};
        if (preset.series.boolean(
                "COLORCORRECTION", "UsePaletteTexture", false)) {
            macros[macroCount++] = { "E_CC_PALETTE", "1" };
        }
        if (preset.series.boolean(
                "COLORCORRECTION", "UseProceduralCorrection", false)) {
            macros[macroCount++] = { "E_CC_PROCEDURAL", "1" };
        }
        macros[macroCount] = { nullptr, nullptr };

        Microsoft::WRL::ComPtr<ID3DBlob> bytecode;
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        const auto path = effectPreset.path.string();
        const auto result = D3DCompile(
            source.data(),
            source.size(),
            path.c_str(),
            macros.data(),
            &include,
            nullptr,
            "fx_5_0",
            D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0,
            bytecode.GetAddressOf(),
            diagnostics.GetAddressOf());
        if (FAILED(result)) {
            std::string message = "FX11 compilation failed for " + path;
            if (diagnostics && diagnostics->GetBufferPointer()) {
                message += ":\n";
                message.append(
                    static_cast<const char*>(
                        diagnostics->GetBufferPointer()),
                    diagnostics->GetBufferSize());
            }
            throw std::runtime_error(message);
        }

        Microsoft::WRL::ComPtr<ID3DX11Effect> effect;
        const auto createResult = D3DX11CreateEffectFromMemory(
            bytecode->GetBufferPointer(),
            bytecode->GetBufferSize(),
            0,
            device,
            effect.GetAddressOf());
        require(SUCCEEDED(createResult) && effect,
            "could not create reflected FX11 effect for " + path);
        return effect;
    }

    void verifyPreset(
        ID3D11Device* device,
        const std::filesystem::path& root)
    {
        effects_10_5::profile::Effects11Preset preset;
        std::string diagnostic;
        const auto loaded = effects_10_5::profile::loadEffects11Preset(
            root, preset, diagnostic);
        require(loaded,
            diagnostic.empty() ? "could not load preset" : diagnostic);

        std::size_t reflected{};
        for (std::size_t index = 0; index < preset.effects.size(); ++index) {
            const auto& effectPreset = preset.effects[index];
            if (!effectPreset.present || !effectPreset.enabled) {
                continue;
            }
            const auto effect = compileEffect(device, preset, effectPreset);
            effects_10_5::renderer::Effects11EffectBinding binding;
            require(effects_10_5::renderer::buildEffects11EffectBinding(
                        effect.Get(),
                        static_cast<effects_10_5::profile::EffectSlot>(index),
                        effectPreset,
                        binding,
                        diagnostic,
                        &preset),
                diagnostic.empty() ? "could not reflect effect graph" :
                                     diagnostic);
            require(binding.selected() != nullptr,
                "effect graph has no selected technique sequence");
            require(!binding.selected()->steps.empty(),
                "selected technique sequence has no executable steps");
            for (const auto& step : binding.selected()->steps) {
                require(step.technique && step.technique->IsValid(),
                    "reflected technique is invalid");
                require(step.passCount > 0,
                    "reflected technique has no passes");
                require(step.passes.size() == step.passCount &&
                        std::ranges::all_of(
                            step.passes,
                            [](ID3DX11EffectPass* pass) {
                                return pass && pass->IsValid();
                            }),
                    "reflected technique pass plan is incomplete");
            }
            ++reflected;
        }
        require(reflected == preset.activeEffectCount(),
            "not every enabled Effects11 stage was reflected");
        std::cout << root.string() << ": reflected " << reflected
                  << " effect stages\n";
    }
}

int main(int argc, char** argv)
{
    try {
        const auto device = createWarpDevice();
        verifyPreset(device.Get(), EFFECTS_10_5_PROFILE_ROOT);
        for (int index = 1; index < argc; ++index) {
            verifyPreset(device.Get(), argv[index]);
        }
        std::cout << "Effects11 effect-graph tests passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
