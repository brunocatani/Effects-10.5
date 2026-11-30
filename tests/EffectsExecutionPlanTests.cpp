#include "renderer/EffectsExecutionPlan.h"
#include "renderer/R11G11B10.h"

#include <cmath>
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

    [[nodiscard]] D3D11_TEXTURE2D_DESC makeAtlas() noexcept
    {
        D3D11_TEXTURE2D_DESC result{};
        result.Width = 5376;
        result.Height = 2880;
        result.MipLevels = 1;
        result.ArraySize = 1;
        result.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        result.SampleDesc = { 1, 0 };
        result.Usage = D3D11_USAGE_DEFAULT;
        result.BindFlags = D3D11_BIND_SHADER_RESOURCE |
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
        return result;
    }
}

int main()
{
    constexpr std::uint32_t packedOne =
        0x3C0U | (0x3C0U << 11U) | (0x1E0U << 22U);
    constexpr std::uint32_t packedHalf =
        0x380U | (0x380U << 11U) | (0x1C0U << 22U);
    const auto zero = effects_10_5::renderer::decodeR11G11B10(0);
    const auto one =
        effects_10_5::renderer::decodeR11G11B10(packedOne);
    const auto half =
        effects_10_5::renderer::decodeR11G11B10(packedHalf);
    require(zero.red == 0.0F && zero.green == 0.0F &&
            zero.blue == 0.0F,
        "R11G11B10 zero decoding is incorrect");
    require(one.red == 1.0F && one.green == 1.0F &&
            one.blue == 1.0F,
        "R11G11B10 unit decoding is incorrect");
    require(std::abs(half.red - 0.5F) < 0.0001F &&
            std::abs(half.green - 0.5F) < 0.0001F &&
            std::abs(half.blue - 0.5F) < 0.0001F,
        "R11G11B10 half decoding is incorrect");
    require(std::abs(effects_10_5::renderer::linearLuminance(one) -
                1.0F) < 0.0001F,
        "Linear RGB luminance decoding is incorrect");

    const auto source = makeAtlas();
    const auto destination = makeAtlas();
    const auto plan =
        effects_10_5::renderer::inspectEffectsExecutionPlan(
            source,
            destination);
    require(plan.accepted(), "Canonical FO4VR atlas plan was rejected");
    require(plan.atlasWidth == 5376 && plan.atlasHeight == 2880,
        "Atlas dimensions were not retained");
    require(plan.eyeWidth == 2688 && plan.eyeHeight == 2880,
        "Per-eye dimensions are incorrect");
    require(plan.extractionRegions[0].left == 0 &&
            plan.extractionRegions[0].right == 2688 &&
            plan.extractionRegions[1].left == 2688 &&
            plan.extractionRegions[1].right == 5376,
        "Extraction regions do not cover canonical atlas halves");
    require(plan.commitOffsetsX[0] == 0 &&
            plan.commitOffsetsX[1] == 2688,
        "Commit offsets do not address canonical atlas halves");
    require(effects_10_5::renderer::kEffectsFixedTargetSizes.size() == 7 &&
            effects_10_5::renderer::kEffectsBaseCopiesPerCommittedFrame ==
                2 &&
            effects_10_5::renderer::
                    kEffectsFallbackCommitCopiesPerCommittedFrame == 2 &&
            effects_10_5::renderer::kEffectsDepthDrawsPerCommittedFrame ==
                2,
        "Generic executor resource or transaction contract changed");

    auto mismatchedDestination = destination;
    mismatchedDestination.Height = 2878;
    require(
        effects_10_5::renderer::inspectEffectsExecutionPlan(
            source,
            mismatchedDestination)
                .verdict ==
            effects_10_5::renderer::EffectsExecutionPlanVerdict::
                kMismatchedAtlases,
        "Mismatched destination atlas was accepted");

    auto unsupportedSource = source;
    unsupportedSource.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    require(
        effects_10_5::renderer::inspectEffectsExecutionPlan(
            unsupportedSource,
            destination)
                .verdict ==
            effects_10_5::renderer::EffectsExecutionPlanVerdict::
                kUnsupportedSource,
        "Unsupported source format was accepted");

    std::cout << "Effects execution plan tests passed\n";
    return EXIT_SUCCESS;
}
