#include "renderer/CensusModel.h"
#include "renderer/RenderTargetLayout.h"
#include "renderer/StereoLayout.h"

#include <cstdlib>
#include <iostream>

namespace
{
    void require(const bool condition, const char* message)
    {
        if (!condition) {
            std::cerr << message << '\n';
            std::exit(EXIT_FAILURE);
        }
    }
}

int main()
{
    using effects_10_5::renderer::EffectKind;
    using effects_10_5::renderer::classifyEffect;

    constexpr std::uintptr_t raster = 0x1000;
    constexpr std::uintptr_t hybrid = 0x2000;

    require(
        classifyEffect(raster, raster, hybrid) == EffectKind::kHdrRaster,
        "Registry entry 3 must classify as raster HDR.");
    require(
        classifyEffect(hybrid, raster, hybrid) == EffectKind::kHdrHybrid,
        "Registry entry 4 must classify as hybrid HDR.");
    require(
        classifyEffect(0x3000, raster, hybrid) == EffectKind::kOther,
        "Unrelated effects must remain outside the HDR census.");
    require(
        classifyEffect(0, 0, 0) == EffectKind::kOther,
        "Null pointers must never classify as HDR.");

    std::uintptr_t address = 0;
    require(
        effects_10_5::renderer::calculateTargetMapAddress(
            0x1000,
            3,
            address) &&
            address == 0x23C8,
        "Target IDs must map through the verified +0x13BC table.");
    require(
        effects_10_5::renderer::calculateResourceFieldAddress(
            0x1000,
            7,
            effects_10_5::renderer::kPrimaryTextureOffset,
            address) &&
            address == 0x1BB8,
        "Resource records must use the verified 0x30-byte stride.");
    require(
        effects_10_5::renderer::calculateResourceFieldAddress(
            0x1000,
            7,
            effects_10_5::renderer::kShaderResourceViewOffset,
            address) &&
            address == 0x1BD0,
        "Primary SRV lookup must preserve its verified field offset.");
    require(
        !effects_10_5::renderer::calculateResourceFieldAddress(
            0x1000,
            -1,
            effects_10_5::renderer::kPrimaryTextureOffset,
            address),
        "Unmapped negative resource indices must fail closed.");

    D3D11_TEXTURE2D_DESC stereoSource{};
    stereoSource.Width = 5376;
    stereoSource.Height = 2880;
    stereoSource.MipLevels = 1;
    stereoSource.ArraySize = 1;
    stereoSource.Format = DXGI_FORMAT_R11G11B10_FLOAT;
    stereoSource.SampleDesc.Count = 1;
    stereoSource.Usage = D3D11_USAGE_DEFAULT;
    stereoSource.BindFlags = D3D11_BIND_SHADER_RESOURCE |
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;

    const auto stereo =
        effects_10_5::renderer::inspectStereoLayout(stereoSource);
    require(stereo.accepted(),
        "The observed FO4VR double-wide HDR contract must be accepted.");
    require(stereo.eyeWidth == 2688 && stereo.eyeHeight == 2880,
        "The observed atlas must split into two 2688x2880 eyes.");
    require(stereo.leftEye.left == 0 && stereo.leftEye.right == 2688 &&
            stereo.rightEye.left == 2688 &&
            stereo.rightEye.right == 5376,
        "Eye copy regions must be adjacent and cover the entire atlas.");

    auto invalidStereoSource = stereoSource;
    invalidStereoSource.Width = 5375;
    require(
        effects_10_5::renderer::inspectStereoLayout(invalidStereoSource)
                .verdict ==
            effects_10_5::renderer::StereoLayoutVerdict::kInvalidDimensions,
        "Odd-width HDR surfaces must fail closed.");
    invalidStereoSource = stereoSource;
    invalidStereoSource.ArraySize = 2;
    require(
        effects_10_5::renderer::inspectStereoLayout(invalidStereoSource)
                .verdict == effects_10_5::renderer::StereoLayoutVerdict::
                    kUnsupportedResourceShape,
        "Array textures must not be mistaken for the verified atlas.");
    invalidStereoSource = stereoSource;
    invalidStereoSource.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    require(
        effects_10_5::renderer::inspectStereoLayout(invalidStereoSource)
                .verdict ==
            effects_10_5::renderer::StereoLayoutVerdict::kUnsupportedFormat,
        "Unexpected HDR formats must fail closed until verified.");

    return EXIT_SUCCESS;
}
