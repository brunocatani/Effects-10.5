#include "renderer/WaterShaderTransformer.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <vector>

namespace
{
    [[nodiscard]] std::vector<std::byte> readFile(
        const std::filesystem::path& path)
    {
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            return {};
        }
        const std::vector<char> bytes{
            std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>{}
        };
        if (!input.eof() && input.fail()) {
            return {};
        }
        const auto view = std::as_bytes(std::span{ bytes });
        return { view.begin(), view.end() };
    }
}

int wmain(const int argumentCount, wchar_t** arguments)
{
    if (argumentCount != 5 || !arguments) {
        return 2;
    }
    const auto stock = readFile(arguments[1]);
    const auto sample = readFile(arguments[2]);
    const auto blend = readFile(arguments[3]);
    if (stock.empty() || sample.empty() || blend.empty()) {
        return 3;
    }

    std::vector<std::byte> patched;
    effects_10_5::renderer::WaterShaderTransformFailure failure{};
    const auto transformed = stock.size() == 3948 ?
        effects_10_5::renderer::transformFarWaterReflectionShader(
            stock,
            sample,
            blend,
            patched,
            failure) :
        effects_10_5::renderer::transformWaterReflectionShader(
            stock,
            sample,
            blend,
            patched,
            failure);
    if (!transformed) {
        return 10 + static_cast<int>(failure);
    }

    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    if (FAILED(D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            0,
            nullptr,
            0,
            D3D11_SDK_VERSION,
            device.GetAddressOf(),
            nullptr,
            context.GetAddressOf()))) {
        return 20;
    }
    Microsoft::WRL::ComPtr<ID3D11PixelShader> shader;
    if (FAILED(device->CreatePixelShader(
            patched.data(),
            patched.size(),
            nullptr,
            shader.GetAddressOf()))) {
        return 21;
    }

    std::ofstream output(
        std::filesystem::path(arguments[4]),
        std::ios::binary | std::ios::trunc);
    if (!output) {
        return 22;
    }
    output.write(
        reinterpret_cast<const char*>(patched.data()),
        static_cast<std::streamsize>(patched.size()));
    output.flush();
    return output ? 0 : 23;
}
