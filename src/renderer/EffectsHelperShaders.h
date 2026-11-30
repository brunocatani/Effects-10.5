#pragma once

namespace effects_10_5::renderer
{
    inline constexpr char kQuadVertexShaderSource[] = R"hlsl(
struct VertexInput
{
    float3 position : POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

struct VertexOutput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

VertexOutput main(VertexInput input)
{
    VertexOutput output;
    output.position = float4(input.position, 1.0);
    output.textureCoordinate = input.textureCoordinate;
    return output;
}
)hlsl";

    inline constexpr char kDownsamplePixelShaderSource[] = R"hlsl(
Texture2D Source : register(t0);
SamplerState LinearClamp : register(s0);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float4 main(PixelInput input) : SV_TARGET
{
    return Source.SampleLevel(LinearClamp, input.textureCoordinate, 0.0);
}
)hlsl";

    inline constexpr char kDepthExtractPixelShaderSource[] = R"hlsl(
cbuffer DepthExtractConstants : register(b0)
{
    float4 UvScaleBias;
};

Texture2D<float> SourceDepth : register(t0);
SamplerState PointClamp : register(s0);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float main(PixelInput input) : SV_TARGET
{
    const float2 atlasUv =
        input.textureCoordinate * UvScaleBias.xy + UvScaleBias.zw;
    return SourceDepth.SampleLevel(PointClamp, atlasUv, 0.0);
}
)hlsl";

    inline constexpr char kGameTargetTransferPixelShaderSource[] = R"hlsl(
Texture2D Source : register(t0);
SamplerState LinearClamp : register(s0);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float4 main(PixelInput input) : SV_TARGET
{
    const float4 encoded =
        Source.SampleLevel(LinearClamp, input.textureCoordinate, 0.0);
    return float4(pow(saturate(encoded.rgb), 2.2), 1.0);
}
)hlsl";

    // Local ENB 0.501 extraction, RGameLUT: replace Bethesda's native
    // color-filter draw with the exact RGB gamma encode used by the host.
    inline constexpr char kRGameLutPixelShaderSource[] = R"hlsl(
cbuffer ColorFilterAtlasConstants : register(b0)
{
    float4 UvScaleBias;
};

Texture2D Source : register(t0);
SamplerState LinearClamp : register(s0);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float4 main(PixelInput input) : SV_TARGET
{
    float4 color =
        Source.SampleLevel(
            LinearClamp,
            input.textureCoordinate * UvScaleBias.xy + UvScaleBias.zw,
            0.0);
    color.rgb = pow(color.rgb, 1.0 / 2.2);
    return color;
}
)hlsl";

    inline constexpr char kAdaptationAveragePixelShaderSource[] = R"hlsl(
Texture2D<float> LeftEye : register(t0);
Texture2D<float> RightEye : register(t1);

float main(float4 position : SV_POSITION) : SV_TARGET
{
    const int3 coordinate = int3(int2(position.xy), 0);
    return 0.5 * (LeftEye.Load(coordinate) + RightEye.Load(coordinate));
}
)hlsl";

    // FO4VR supplies current-frame per-eye inverse composite matrices. Raw
    // scene depth is conventional D3D depth (sky clears to 1), so every SSAO
    // pass reconstructs directly from (eye NDC xy, submitted depth, 1).
    inline constexpr char kSsaoNormalDepthPixelShaderSource[] = R"hlsl(
cbuffer SsaoConstants : register(b0)
{
    column_major float4x4 InverseComposite;
    column_major float4x4 LeftComposite;
    column_major float4x4 LeftInverseComposite;
    float4 FullSize;
    float4 AoSize;
    float4 SourceSize;
    float4 Parameters;
    uint4 Flags;
    float4 FilterParameters;
    float4 StereoParameters;
    uint4 StereoFlags;
};

Texture2D<float> SceneDepth : register(t0);
SamplerState PointClamp : register(s0);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

bool reconstruct(float2 uv, out float3 position)
{
    const float depth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (depth >= 0.999999)
    {
        position = 0.0;
        return false;
    }
    const float4 homogeneous = mul(
        InverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

float4 main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    float3 center;
    if (!reconstruct(uv, center))
    {
        return 0.0;
    }

    float3 leftPosition;
    float3 rightPosition;
    float3 upPosition;
    float3 downPosition;
    const bool leftValid = reconstruct(
        saturate(uv - float2(FullSize.z, 0.0)), leftPosition);
    const bool rightValid = reconstruct(
        saturate(uv + float2(FullSize.z, 0.0)), rightPosition);
    const bool upValid = reconstruct(
        saturate(uv - float2(0.0, FullSize.w)), upPosition);
    const bool downValid = reconstruct(
        saturate(uv + float2(0.0, FullSize.w)), downPosition);

    const float3 dxLeft = center - leftPosition;
    const float3 dxRight = rightPosition - center;
    const float3 dyUp = center - upPosition;
    const float3 dyDown = downPosition - center;
    const float3 dx = !leftValid ? dxRight :
        (!rightValid ? dxLeft :
            (dot(dxLeft, dxLeft) < dot(dxRight, dxRight) ?
                dxLeft : dxRight));
    const float3 dy = !upValid ? dyDown :
        (!downValid ? dyUp :
            (dot(dyUp, dyUp) < dot(dyDown, dyDown) ?
                dyUp : dyDown));
    float3 normal = normalize(cross(dx, dy));
    if (!all(isfinite(normal)))
    {
        normal = normalize(-center);
    }
    if (dot(normal, -center) < 0.0)
    {
        normal = -normal;
    }
    return float4(normal, length(center));
}
)hlsl";

    inline constexpr char kSsaoEvaluatePixelShaderSource[] = R"hlsl(
#ifndef EFFECTS_10_5_SSAO_SAMPLE_BUDGET
#define EFFECTS_10_5_SSAO_SAMPLE_BUDGET 0
#endif
#ifndef EFFECTS_10_5_SSAO_SELF_INTERSECTING
#define EFFECTS_10_5_SSAO_SELF_INTERSECTING -1
#endif
#ifndef EFFECTS_10_5_SSAO_INDIRECT
#define EFFECTS_10_5_SSAO_INDIRECT -1
#endif
#ifndef EFFECTS_10_5_SSAO_COMPLEX
#define EFFECTS_10_5_SSAO_COMPLEX -1
#endif

cbuffer SsaoConstants : register(b0)
{
    column_major float4x4 InverseComposite;
    column_major float4x4 LeftComposite;
    column_major float4x4 LeftInverseComposite;
    float4 FullSize;
    float4 AoSize;
    float4 SourceSize;
    float4 Parameters;
    uint4 Flags;
    float4 FilterParameters;
    float4 StereoParameters;
    uint4 StereoFlags;
};

Texture2D<float> SceneDepth : register(t0);
Texture2D<float4> NormalDepth : register(t1);
Texture2D<float4> SourceColor : register(t2);
Texture2D<float4> LeftAoIl : register(t3);
Texture2D<float> LeftSceneDepth : register(t4);
SamplerState PointClamp : register(s0);
SamplerState LinearClamp : register(s1);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

bool reconstruct(float2 uv, out float3 position)
{
    const float depth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (depth >= 0.999999)
    {
        position = 0.0;
        return false;
    }
    const float4 homogeneous = mul(
        InverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool projectToLeft(float3 position, out float2 uv, out float depth)
{
    const float4 clip = mul(LeftComposite, float4(position, 1.0));
    if (!all(isfinite(clip)) || clip.w <= 1.0e-7)
    {
        uv = 0.0;
        depth = 1.0;
        return false;
    }
    const float3 ndc = clip.xyz / clip.w;
    uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    depth = ndc.z;
    return all(isfinite(float3(uv, depth))) &&
        all(uv > AoSize.zw) && all(uv < 1.0 - AoSize.zw) &&
        depth > 0.0 && depth < 1.0;
}

bool reconstructLeft(float2 uv, float depth, out float3 position)
{
    const float4 homogeneous = mul(
        LeftInverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool stereoSurfaceMatches(
    float3 rightPosition,
    float worldTolerance,
    out float2 leftUv)
{
    float projectedLeftDepth;
    if (!projectToLeft(rightPosition, leftUv, projectedLeftDepth))
        return false;
    const float submittedLeftDepth = LeftSceneDepth.SampleLevel(
        PointClamp, leftUv, 0.0);
    if (!isfinite(submittedLeftDepth) || submittedLeftDepth >= 0.999999)
        return false;
    const float depthTolerance = max(
        StereoParameters.y,
        abs(projectedLeftDepth) * StereoParameters.y);
    if (abs(projectedLeftDepth - submittedLeftDepth) > depthTolerance)
        return false;
    float3 submittedLeftPosition;
    return reconstructLeft(
            leftUv,
            submittedLeftDepth,
            submittedLeftPosition) &&
        length(submittedLeftPosition - rightPosition) <= worldTolerance;
}

float4 main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    const float4 surface = NormalDepth.SampleLevel(PointClamp, uv, 0.0);
    float3 center;
    if (surface.w <= 0.0 || !reconstruct(uv, center))
    {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    const float centerSubmittedDepth = SceneDepth.SampleLevel(
        PointClamp,
        uv,
        0.0);
    float3 normal = normalize(surface.xyz);
    float3 leftPosition;
    float3 rightPosition;
    float3 upPosition;
    float3 downPosition;
    const bool leftValid = reconstruct(
        saturate(uv - float2(AoSize.z, 0.0)), leftPosition);
    const bool rightValid = reconstruct(
        saturate(uv + float2(AoSize.z, 0.0)), rightPosition);
    const bool upValid = reconstruct(
        saturate(uv - float2(0.0, AoSize.w)), upPosition);
    const bool downValid = reconstruct(
        saturate(uv + float2(0.0, AoSize.w)), downPosition);
    const float leftSubmittedDepth = leftValid ?
        SceneDepth.SampleLevel(
            PointClamp,
            saturate(uv - float2(AoSize.z, 0.0)),
            0.0) : centerSubmittedDepth;
    const float rightSubmittedDepth = rightValid ?
        SceneDepth.SampleLevel(
            PointClamp,
            saturate(uv + float2(AoSize.z, 0.0)),
            0.0) : centerSubmittedDepth;
    const float upSubmittedDepth = upValid ?
        SceneDepth.SampleLevel(
            PointClamp,
            saturate(uv - float2(0.0, AoSize.w)),
            0.0) : centerSubmittedDepth;
    const float downSubmittedDepth = downValid ?
        SceneDepth.SampleLevel(
            PointClamp,
            saturate(uv + float2(0.0, AoSize.w)),
            0.0) : centerSubmittedDepth;
    const float horizontalDepthSlope = min(
        abs(centerSubmittedDepth - leftSubmittedDepth),
        abs(rightSubmittedDepth - centerSubmittedDepth));
    const float verticalDepthSlope = min(
        abs(centerSubmittedDepth - upSubmittedDepth),
        abs(downSubmittedDepth - centerSubmittedDepth));
    float horizontalScale = 1.0e6;
    float3 horizontalTangent = 0.0;
    if (leftValid)
    {
        const float3 candidate = center - leftPosition;
        const float candidateScale = length(candidate);
        if (candidateScale > 1.0e-4)
        {
            horizontalScale = candidateScale;
            horizontalTangent = candidate;
        }
    }
    if (rightValid)
    {
        const float3 candidate = rightPosition - center;
        const float candidateScale = length(candidate);
        if (candidateScale > 1.0e-4 && candidateScale < horizontalScale)
        {
            horizontalScale = candidateScale;
            horizontalTangent = candidate;
        }
    }
    float verticalScale = 1.0e6;
    float3 verticalTangent = 0.0;
    if (upValid)
    {
        const float3 candidate = center - upPosition;
        const float candidateScale = length(candidate);
        if (candidateScale > 1.0e-4)
        {
            verticalScale = candidateScale;
            verticalTangent = candidate;
        }
    }
    if (downValid)
    {
        const float3 candidate = downPosition - center;
        const float candidateScale = length(candidate);
        if (candidateScale > 1.0e-4 && candidateScale < verticalScale)
        {
            verticalScale = candidateScale;
            verticalTangent = candidate;
        }
    }
    if (horizontalScale >= 1.0e5 || verticalScale >= 1.0e5)
    {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    const float3 geometricNormal = normalize(cross(
        horizontalTangent,
        verticalTangent));
    if (all(isfinite(geometricNormal)))
    {
        normal = dot(geometricNormal, -center) >= 0.0 ?
            geometricNormal : -geometricNormal;
    }
    const float worldPerPixel = max(
        1.0e-4,
        0.5 * (horizontalScale + verticalScale));
    const float maximumRadiusPixels = max(
        4.0,
        min(32.0, 0.04 * min(AoSize.x, AoSize.y)));
    const float radiusPixels = clamp(
        Parameters.x * 12.0,
        4.0,
        maximumRadiusPixels);
    if (StereoFlags.y != 0u)
    {
        float2 leftUv;
        bool matchingNeighborhood = stereoSurfaceMatches(
            center,
            worldPerPixel * StereoParameters.x,
            leftUv);
        static const float2 StereoWitnessOffsets[8] =
        {
            float2(-0.4, 0.0), float2(0.4, 0.0),
            float2(0.0, -0.4), float2(0.0, 0.4),
            float2(-0.9, 0.0), float2(0.9, 0.0),
            float2(0.0, -0.9), float2(0.0, 0.9)
        };
        [unroll]
        for (uint witness = 0u; witness < 8u && matchingNeighborhood;
             ++witness)
        {
            const float2 witnessUv = uv + StereoWitnessOffsets[witness] *
                radiusPixels * AoSize.zw;
            float3 witnessPosition;
            float2 unusedLeftUv;
            matchingNeighborhood = all(witnessUv > 0.0) &&
                all(witnessUv < 1.0) &&
                reconstruct(witnessUv, witnessPosition) &&
                stereoSurfaceMatches(
                    witnessPosition,
                    worldPerPixel * StereoParameters.x,
                    unusedLeftUv);
        }
        if (matchingNeighborhood)
        {
            return LeftAoIl.SampleLevel(PointClamp, leftUv, 0.0);
        }
    }
)hlsl"
R"hlsl(
    const float worldRadius = max(
        worldPerPixel * radiusPixels * 2.0,
        worldPerPixel * 4.0);
    const uint sampleBudget = EFFECTS_10_5_SSAO_SAMPLE_BUDGET > 0 ?
        clamp((uint)EFFECTS_10_5_SSAO_SAMPLE_BUDGET, 8u, 24u) :
        clamp(Flags.x, 8u, 24u);
    const uint sliceCount = sampleBudget >= 16u ? 4u :
        (sampleBudget >= 12u ? 3u : 2u);
    const uint stepsPerSide = max(
        1u,
        sampleBudget / (sliceCount * 2u));
    const bool selfIntersecting =
        EFFECTS_10_5_SSAO_SELF_INTERSECTING >= 0 ?
            EFFECTS_10_5_SSAO_SELF_INTERSECTING != 0 :
            (Flags.y & 1u) != 0u;
    const bool indirectEnabled = EFFECTS_10_5_SSAO_INDIRECT >= 0 ?
        EFFECTS_10_5_SSAO_INDIRECT != 0 : (Flags.y & 2u) != 0u;
    const bool complexAo = EFFECTS_10_5_SSAO_COMPLEX >= 0 ?
        EFFECTS_10_5_SSAO_COMPLEX != 0 : (Flags.y & 4u) != 0u;
    const float surfaceBias = worldPerPixel *
        (selfIntersecting ? 0.5 : 1.25);
    const float3 viewDirection = normalize(-center);
    const float3 tangentX = normalize(horizontalTangent);
    const float3 tangentY = normalize(verticalTangent);

    uint pixelHash = (uint)input.position.x * 0x8DA6B343u ^
        (uint)input.position.y * 0xD8163841u;
    pixelHash ^= pixelHash >> 16u;
    pixelHash *= 0x7FEB352Du;
    pixelHash ^= pixelHash >> 15u;
    const float stablePixelRotation =
        (pixelHash & 0xFFFFu) * (1.0 / 65536.0);

    float accumulatedOcclusion = 0.0;
    float3 accumulatedIndirect = 0.0;
    float indirectWeight = 0.0;
    static const float Pi = 3.14159265358979323846;
    static const float InverseHalfPi = 0.63661977236758134308;

    [unroll]
    for (uint sliceIndex = 0u; sliceIndex < 4u; ++sliceIndex)
    {
        if (sliceIndex >= sliceCount)
        {
            break;
        }
        const float sliceAngle = Pi *
            ((sliceIndex + stablePixelRotation) / sliceCount);
        float sliceSin;
        float sliceCos;
        sincos(sliceAngle, sliceSin, sliceCos);
        const float2 screenDirection = float2(sliceCos, sliceSin);
        const float3 sliceTangent = normalize(
            tangentX * sliceCos + tangentY * sliceSin);
        uint sideMasks[2] = { 0u, 0u };
        float sideOcclusion[2] = { 0.0, 0.0 };

        [unroll]
        for (uint sideIndex = 0u; sideIndex < 2u; ++sideIndex)
        {
            const float sideSign = sideIndex == 0u ? -1.0 : 1.0;
            uint horizonMask = 0u;
            float weightedCoverage = 0.0;
            [unroll]
            for (uint stepIndex = 0u; stepIndex < 3u; ++stepIndex)
            {
                if (stepIndex >= stepsPerSide)
                {
                    break;
                }
                const float stepFraction =
                    (stepIndex + 0.5) / stepsPerSide;
                const float minimumFraction = min(
                    0.5,
                    1.3 / radiusPixels);
                const float radialFraction = lerp(
                    minimumFraction,
                    1.0,
                    stepFraction * stepFraction);
                const float2 sampleOffsetPixels =
                    screenDirection * sideSign *
                        radialFraction * radiusPixels;
                const float2 sampleUv =
                    uv + sampleOffsetPixels * AoSize.zw;
                if (any(sampleUv <= 0.0) || any(sampleUv >= 1.0))
                {
                    continue;
                }

                float3 samplePosition;
                if (!reconstruct(sampleUv, samplePosition))
                {
                    continue;
                }
                const float3 delta = samplePosition - center;
                const float distanceToSample = length(delta);
                if (distanceToSample <= 1.0e-4)
                {
                    continue;
                }

                const float sampleSubmittedDepth = SceneDepth.SampleLevel(
                    PointClamp,
                    sampleUv,
                    0.0);
                const float expectedDepthChange = 1.5 *
                    (abs(sampleOffsetPixels.x) * horizontalDepthSlope +
                     abs(sampleOffsetPixels.y) * verticalDepthSlope);
                const float submittedDepthResidual = max(
                    centerSubmittedDepth - sampleSubmittedDepth -
                        expectedDepthChange,
                    0.0);
                const float depthEdge = saturate(
                    (submittedDepthResidual /
                        max(abs(centerSubmittedDepth), 0.01) - 0.001) *
                    8.0);

                const float normalHeight = max(
                    dot(normal, delta) - surfaceBias,
                    0.0);
                const float cameraHeight = max(
                    dot(viewDirection, delta) - surfaceBias,
                    0.0) * depthEdge;
                const float occluderHeight = max(
                    normalHeight,
                    cameraHeight);
                if (occluderHeight <= 0.0 ||
                    occluderHeight >= worldRadius * 8.0)
                {
                    continue;
                }

                const float signedSliceTravel = dot(
                    delta,
                    sliceTangent * sideSign);
                if (signedSliceTravel <= 0.0)
                {
                    continue;
                }
                const float rangeWeight =
                    (1.0 - radialFraction) *
                    saturate(
                        1.0 - occluderHeight / (worldRadius * 8.0));
                const float thicknessConfidence = smoothstep(
                    worldPerPixel * 2.0,
                    worldPerPixel * 6.0,
                    occluderHeight);
                const float sampleThickness = worldPerPixel *
                    (complexAo ? 2.0 : 1.0) * thicknessConfidence;
                const float sampleAngularThickness = atan2(
                    sampleThickness,
                    distanceToSample);
                const float horizonAngle = min(
                    atan2(
                        occluderHeight,
                        max(signedSliceTravel, worldPerPixel)) +
                        sampleAngularThickness,
                    Pi * 0.5);
                const float horizonBias = Pi * (1.0 / 128.0);
                const float horizonFraction = saturate(
                    (horizonAngle - horizonBias) * InverseHalfPi);
                const uint occludedBins = min(
                    16u,
                    (uint)ceil(horizonFraction * 16.0));
                const uint sampleMask = occludedBins >= 16u ?
                    0xFFFFu :
                    (occludedBins == 0u ?
                        0u : ((1u << occludedBins) - 1u));
                const uint newBits = sampleMask & ~horizonMask;
                if (newBits != 0u)
                {
                    const float newCoverage =
                        countbits(newBits) * (1.0 / 16.0);
                    const float weightedNewCoverage =
                        newCoverage * rangeWeight;
                    weightedCoverage += weightedNewCoverage;
                    if (indirectEnabled)
                    {
                        accumulatedIndirect += SourceColor.SampleLevel(
                            LinearClamp,
                            sampleUv,
                            0.0).rgb * weightedNewCoverage;
                        indirectWeight += weightedNewCoverage;
                    }
                }
                horizonMask |= sampleMask;
            }
            sideMasks[sideIndex] = horizonMask;
            sideOcclusion[sideIndex] = weightedCoverage;
        }
        const float sliceAngularCoverage =
            (countbits(sideMasks[0]) + countbits(sideMasks[1])) *
            (1.0 / 32.0);
        const float sliceWeightedCoverage =
            (sideOcclusion[0] + sideOcclusion[1]) * 0.5;
        accumulatedOcclusion += min(
            sliceAngularCoverage,
            sliceWeightedCoverage);
    }

    const float normalizedOcclusion = saturate(
        accumulatedOcclusion / sliceCount);
    const float shapedOcclusion = complexAo ?
        1.0 - pow(1.0 - normalizedOcclusion, 1.75) :
        normalizedOcclusion;
    const float occlusionScale = complexAo ? 1.0 : 0.8;
    const float visibility = saturate(
        1.0 - shapedOcclusion * Parameters.y * occlusionScale);
    float3 indirect = 0.0;
    if (indirectEnabled && indirectWeight > 1.0e-5)
    {
        indirect = accumulatedIndirect / indirectWeight *
            saturate(1.0 - visibility) * 0.08;
    }
    return float4(max(indirect, 0.0), visibility);
}
)hlsl";

    inline constexpr char kSsaoFilterPixelShaderSource[] = R"hlsl(
cbuffer SsaoConstants : register(b0)
{
    column_major float4x4 InverseComposite;
    column_major float4x4 LeftComposite;
    column_major float4x4 LeftInverseComposite;
    float4 FullSize;
    float4 AoSize;
    float4 SourceSize;
    float4 Parameters;
    uint4 Flags;
    float4 FilterParameters;
    float4 StereoParameters;
    uint4 StereoFlags;
};

Texture2D<float4> AoIl : register(t0);
Texture2D<float> SceneDepth : register(t1);
Texture2D<float4> NormalDepth : register(t2);
SamplerState PointClamp : register(s0);
SamplerState LinearClamp : register(s1);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float viewDistance(float2 uv)
{
    const float depth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (depth >= 0.999999)
    {
        return 0.0;
    }
    const float4 homogeneous = mul(
        InverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    return abs(homogeneous.w) > 1.0e-7 ?
        length(homogeneous.xyz / homogeneous.w) : 0.0;
}

float3 surfaceNormal(float2 uv)
{
    const float4 surface = NormalDepth.SampleLevel(
        PointClamp,
        uv,
        0.0);
    return surface.w > 0.0 ? normalize(surface.xyz) : 0.0;
}

float geometryWeight(
    float centerDistance,
    float sampleDistance,
    float3 centerNormal,
    float3 sampleNormal)
{
    if (centerDistance <= 0.0 || sampleDistance <= 0.0)
    {
        return centerDistance == sampleDistance ? 1.0 : 0.0;
    }
    // Reject geometry on the other side of a depth edge before spatial
    // filtering. The old two-world-unit floor was wider than nearby FO4VR
    // surfaces and spread foreground AO across silhouettes.
    const float threshold = max(
        0.05,
        min(centerDistance, sampleDistance) * 0.01);
    const float depthWeight = exp2(
        -abs(sampleDistance - centerDistance) / threshold * 2.0);
    const float normalAgreement = dot(centerNormal, sampleNormal);
    const float normalWeight = smoothstep(0.65, 0.98, normalAgreement);
    return depthWeight * normalWeight;
}

float4 main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    const float centerDistance = viewDistance(uv);
    const float3 centerNormal = surfaceNormal(uv);
    const float2 direction = FilterParameters.xy;
    float4 accumulated = 0.0;
    float accumulatedWeight = 0.0;

    if (all(abs(direction) < 0.5))
    {
        [unroll]
        for (int y = -1; y <= 1; ++y)
        {
            [unroll]
            for (int x = -1; x <= 1; ++x)
            {
                const float2 sampleUv = saturate(
                    uv + float2(x, y) * FilterParameters.zw);
                const float spatialWeight = (x == 0 && y == 0) ? 1.0 :
                    ((x == 0 || y == 0) ? 0.625 : 0.375);
                const float weight = spatialWeight * geometryWeight(
                    centerDistance,
                    viewDistance(sampleUv),
                    centerNormal,
                    surfaceNormal(sampleUv));
                accumulated += AoIl.SampleLevel(
                    PointClamp, sampleUv, 0.0) * weight;
                accumulatedWeight += weight;
            }
        }
    }
    else
    {
        const int radius = clamp((int)Flags.z, 1, 6);
        [unroll]
        for (int tap = -6; tap <= 6; ++tap)
        {
            if (abs(tap) > radius)
            {
                continue;
            }
            const float2 sampleUv = saturate(
                uv + direction * tap * FilterParameters.zw);
            const float normalizedTap = tap / max(1.0, (float)radius);
            const float spatialWeight = exp2(-2.0 * normalizedTap * normalizedTap);
            const float weight = spatialWeight * geometryWeight(
                centerDistance,
                viewDistance(sampleUv),
                centerNormal,
                surfaceNormal(sampleUv));
            accumulated += AoIl.SampleLevel(
                PointClamp, sampleUv, 0.0) * weight;
            accumulatedWeight += weight;
        }
    }
    return accumulated / max(accumulatedWeight, 1.0e-5);
}
)hlsl";

    inline constexpr char kContactShadowEvaluatePixelShaderSource[] = R"hlsl(
cbuffer ContactShadowConstants : register(b0)
{
    column_major float4x4 Composite;
    column_major float4x4 InverseComposite;
    column_major float4x4 LeftComposite;
    column_major float4x4 LeftInverseComposite;
    float4 FullSize;
    float4 ShadowSize;
    float4 LightDirection;
    float4 Parameters;
    uint4 Flags;
    float4 StereoParameters;
    uint4 StereoFlags;
};

Texture2D<float> SceneDepth : register(t0);
Texture2D<float> LeftVisibility : register(t1);
Texture2D<float> LeftSceneDepth : register(t2);
SamplerState PointClamp : register(s0);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

bool reconstruct(float2 uv, out float3 position)
{
    const float depth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (!isfinite(depth) || depth >= 0.999999)
    {
        position = 0.0;
        return false;
    }
    const float4 homogeneous = mul(
        InverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool reconstructAtDepth(float2 uv, float depth, out float3 position)
{
    const float4 homogeneous = mul(
        InverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool projectPosition(float3 position, out float2 uv, out float depth)
{
    const float4 clip = mul(Composite, float4(position, 1.0));
    if (!all(isfinite(clip)) || clip.w <= 1.0e-7)
    {
        uv = 0.0;
        depth = 1.0;
        return false;
    }
    const float3 ndc = clip.xyz / clip.w;
    uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    depth = ndc.z;
    return all(isfinite(float3(uv, depth))) &&
        all(uv > 0.0) && all(uv < 1.0) && depth > 0.0 && depth < 1.0;
}

bool projectToLeft(float3 position, out float2 uv, out float depth)
{
    const float4 clip = mul(LeftComposite, float4(position, 1.0));
    if (!all(isfinite(clip)) || clip.w <= 1.0e-7)
    {
        uv = 0.0;
        depth = 1.0;
        return false;
    }
    const float3 ndc = clip.xyz / clip.w;
    uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    depth = ndc.z;
    return all(isfinite(float3(uv, depth))) &&
        all(uv > ShadowSize.zw) && all(uv < 1.0 - ShadowSize.zw) &&
        depth > 0.0 && depth < 1.0;
}

bool reconstructLeft(float2 uv, float depth, out float3 position)
{
    const float4 homogeneous = mul(
        LeftInverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool contactStereoSurfaceMatches(
    float3 rightPosition,
    float worldTolerance,
    out float2 leftUv)
{
    float projectedLeftDepth;
    if (!projectToLeft(rightPosition, leftUv, projectedLeftDepth))
        return false;
    const float submittedLeftDepth = LeftSceneDepth.SampleLevel(
        PointClamp, leftUv, 0.0);
    if (!isfinite(submittedLeftDepth) || submittedLeftDepth >= 0.999999)
        return false;
    const float depthTolerance = max(
        StereoParameters.y,
        abs(projectedLeftDepth) * StereoParameters.y);
    if (abs(projectedLeftDepth - submittedLeftDepth) > depthTolerance)
        return false;
    float3 submittedLeftPosition;
    return reconstructLeft(
            leftUv,
            submittedLeftDepth,
            submittedLeftPosition) &&
        length(submittedLeftPosition - rightPosition) <= worldTolerance;
}

bool contactStereoRayWitnessMatches(
    float3 rayPosition,
    float worldTolerance)
{
    float2 rightUv;
    float rightRayDepth;
    float2 leftUv;
    float leftRayDepth;
    if (!projectPosition(rayPosition, rightUv, rightRayDepth) ||
        !projectToLeft(rayPosition, leftUv, leftRayDepth))
        return false;
    const float rightDepth = SceneDepth.SampleLevel(
        PointClamp, rightUv, 0.0);
    const float leftDepth = LeftSceneDepth.SampleLevel(
        PointClamp, leftUv, 0.0);
    const bool rightSky = !isfinite(rightDepth) || rightDepth >= 0.999999;
    const bool leftSky = !isfinite(leftDepth) || leftDepth >= 0.999999;
    if (rightSky || leftSky)
        return rightSky && leftSky;
    float3 rightSurface;
    float3 leftSurface;
    return reconstruct(rightUv, rightSurface) &&
        reconstructLeft(leftUv, leftDepth, leftSurface) &&
        length(leftSurface - rightSurface) <= worldTolerance;
}

float main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    float3 center;
    float3 right;
    float3 down;
    float3 nearPosition;
    if (!reconstruct(uv, center) ||
        !reconstruct(saturate(uv + float2(FullSize.z, 0.0)), right) ||
        !reconstruct(saturate(uv + float2(0.0, FullSize.w)), down) ||
        !reconstructAtDepth(uv, 0.0, nearPosition))
    {
        return 1.0;
    }

    float3 normal = normalize(cross(right - center, down - center));
    if (!all(isfinite(normal)))
    {
        return 1.0;
    }
    const float3 lightDirection = normalize(LightDirection.xyz);
    if (!all(isfinite(lightDirection)))
    {
        return 1.0;
    }
    const float3 viewDirection = normalize(nearPosition - center);
    if (!all(isfinite(viewDirection)))
    {
        return 1.0;
    }
    if (dot(normal, viewDirection) < 0.0)
    {
        normal = -normal;
    }
    const float normalLight = saturate(dot(normal, lightDirection));
    if (normalLight <= 0.025)
    {
        return 1.0;
    }

    const float worldPerPixel = max(
        1.0e-4,
        0.5 * (length(right - center) + length(down - center)));
    const float maximumDistance = worldPerPixel * Parameters.x;
    const float surfaceBias = worldPerPixel * 1.5;
    const float3 origin = center + normal * surfaceBias +
        lightDirection * surfaceBias;
    if (StereoFlags.y != 0u)
    {
        float2 leftUv;
        bool matchingRay = contactStereoSurfaceMatches(
            center,
            worldPerPixel * StereoParameters.x,
            leftUv);
        [unroll]
        for (uint witness = 0u; witness < 4u && matchingRay; ++witness)
        {
            const float witnessTravel = maximumDistance *
                ((float)witness + 0.5) * 0.25;
            matchingRay = contactStereoRayWitnessMatches(
                origin + lightDirection * witnessTravel,
                worldPerPixel * StereoParameters.x);
        }
        if (matchingRay)
            return LeftVisibility.SampleLevel(PointClamp, leftUv, 0.0);
    }
    const uint sampleCount = clamp(Flags.x, 8u, 32u);
    float occlusion = 0.0;

    [loop]
    for (uint sampleIndex = 0u; sampleIndex < 32u; ++sampleIndex)
    {
        if (sampleIndex >= sampleCount)
        {
            break;
        }
        const float normalizedStep =
            (sampleIndex + 1.0) / sampleCount;
        const float travel = maximumDistance * normalizedStep;
        const float3 rayPosition = origin + lightDirection * travel;
        float2 sampleUv;
        float rayDepth;
        if (!projectPosition(rayPosition, sampleUv, rayDepth))
        {
            break;
        }

        const float submittedDepth = SceneDepth.SampleLevel(
            PointClamp,
            sampleUv,
            0.0);
        if (!isfinite(submittedDepth) || submittedDepth >= 0.999999)
        {
            continue;
        }
        const float depthDelta = rayDepth - submittedDepth;
        if (depthDelta <= 2.0e-5)
        {
            continue;
        }

        float3 submittedPosition;
        if (!reconstruct(sampleUv, submittedPosition))
        {
            continue;
        }
        const float thickness = worldPerPixel *
            (Parameters.y + normalizedStep * 2.0);
        const float separation = length(submittedPosition - rayPosition);
        if (separation <= thickness)
        {
            const float contactFade = 1.0 - normalizedStep;
            const float edgeDistancePixels = min(
                min(sampleUv.x, 1.0 - sampleUv.x) * FullSize.x,
                min(sampleUv.y, 1.0 - sampleUv.y) * FullSize.y);
            const float edgeFade = saturate(
                edgeDistancePixels / max(Parameters.w, 1.0));
            occlusion = max(
                occlusion,
                contactFade * edgeFade * normalLight);
        }
    }
    return saturate(1.0 - occlusion * Parameters.z);
}
)hlsl";

    inline constexpr char kSkylightingEvaluatePixelShaderSource[] = R"hlsl(
cbuffer SkylightingConstants : register(b0)
{
    column_major float4x4 Composite;
    column_major float4x4 InverseComposite;
    column_major float4x4 LeftComposite;
    column_major float4x4 LeftInverseComposite;
    float4 FullSize;
    float4 SkylightSize;
    float4 Parameters;
    uint4 Flags;
    float4 BlurParameters;
    float4 StereoParameters;
    uint4 StereoFlags;
};

cbuffer NativeDFLight : register(b2) { float4 NativeLight[46]; };
cbuffer NativeStereo : register(b8) { float4 NativeStereoData[1]; };
cbuffer NativeCamera : register(b12) { float4 NativeCameraData[51]; };

Texture2D<float> SceneDepth : register(t0);
Texture2DArray<float> DirectionalShadow : register(t1);
Texture2D<float> LeftVisibility : register(t2);
Texture2D<float> LeftSceneDepth : register(t3);
SamplerState PointClamp : register(s0);
SamplerComparisonState ShadowComparison : register(s1);

static const float2 nativeShadowJitter[16] = {
    float2(0.493393, 0.394269), float2(0.798547, 0.885922),
    float2(0.247322, 0.926450), float2(0.051454, 0.140782),
    float2(0.831843, 0.009552), float2(0.428632, 0.017151),
    float2(0.015656, 0.749779), float2(0.758385, 0.496170),
    float2(0.223487, 0.562151), float2(0.011628, 0.406995),
    float2(0.241462, 0.304636), float2(0.430311, 0.727226),
    float2(0.981811, 0.278359), float2(0.407056, 0.500534),
    float2(0.123478, 0.463546), float2(0.809534, 0.682272)
};

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float3 projectShadow(uint eye, uint cascade, float3 relativePosition)
{
    const uint row = eye == 0u ?
        (cascade == 0u ? 13u : 16u) :
        (cascade == 0u ? 25u : 28u);
    const float4 p = float4(relativePosition, 1.0);
    return float3(
        dot(NativeLight[row + 0u], p),
        dot(NativeLight[row + 1u], p),
        dot(NativeLight[row + 2u], p));
}

float sampleCascade(uint cascade, float3 coordinate)
{
    const float2 depthRange = cascade == 0u ?
        NativeLight[38].zw : NativeLight[39].zw;
    const float receiverBias = (cascade == 0u ? 0.275 : 1.0) /
        max(depthRange.y - depthRange.x, 1.0e-6);
    const float filterRadius = NativeLight[37].z * 3.0;
    float visibility = 0.0;
    [loop]
    for (uint sampleIndex = 0u; sampleIndex < 16u; ++sampleIndex)
    {
        const float2 shadowUvOffset =
            (nativeShadowJitter[sampleIndex] - 0.5) *
            filterRadius * 2.0;
        visibility += DirectionalShadow.SampleCmpLevelZero(
            ShadowComparison,
            float3(coordinate.xy + shadowUvOffset, (float)cascade),
            coordinate.z - receiverBias);
    }
    return visibility * 0.0625;
}

float visibilityAt(uint eye, float nativeDepth, float3 position)
{
    const float splitNear = NativeLight[11].x;
    const float splitFar = NativeLight[12].x;
    float first = 1.0;
    float second = 1.0;
    if (nativeDepth < splitFar)
        first = sampleCascade(0u, projectShadow(eye, 0u, position));
    if (nativeDepth > splitNear)
        second = sampleCascade(1u, projectShadow(eye, 1u, position));
    const float blendLinear = saturate(
        (nativeDepth - splitNear) / max(splitFar - splitNear, 1.0e-6));
    const float blend = blendLinear * blendLinear *
        (3.0 - 2.0 * blendLinear);
    return nativeDepth < splitNear ? first :
        (nativeDepth > splitFar ? second : lerp(first, second, blend));
}

bool reconstructStereo(
    float2 uv,
    float depth,
    float4x4 inverseTransform,
    out float3 position)
{
    const float4 homogeneous = mul(
        inverseTransform,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool projectToLeft(float3 position, out float2 uv, out float depth)
{
    const float4 clip = mul(LeftComposite, float4(position, 1.0));
    if (!all(isfinite(clip)) || clip.w <= 1.0e-7)
    {
        uv = 0.0;
        depth = 1.0;
        return false;
    }
    const float3 ndc = clip.xyz / clip.w;
    uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    depth = ndc.z;
    return all(isfinite(float3(uv, depth))) &&
        all(uv > SkylightSize.zw) &&
        all(uv < 1.0 - SkylightSize.zw) &&
        depth > 0.0 && depth < 1.0;
}

bool reconstructNative(
    uint eye,
    float2 uv,
    float depth,
    out float nativeDepth,
    out float3 position)
{
    const bool compressedNearDepth = depth <= 0.01;
    nativeDepth = compressedNearDepth ?
        depth * 100.0 : depth * 1.01 - 0.01;
    const float baseClipX = uv.x + (float)eye - 1.0;
    const float eyeClipOffset = eye == 0u ? 0.5 : -0.5;
    const float nativeClipX =
        (baseClipX + eyeClipOffset * NativeStereoData[0].x) *
        (NativeStereoData[0].x + 1.0);
    const float4 nativeClip = float4(
        nativeClipX,
        1.0 - uv.y * 2.0,
        nativeDepth,
        1.0);
    const uint cameraRow = eye * 4u +
        (compressedNearDepth ? 40u : 32u);
    const float4 homogeneous = float4(
        dot(NativeCameraData[cameraRow + 0u], nativeClip),
        dot(NativeCameraData[cameraRow + 1u], nativeClip),
        dot(NativeCameraData[cameraRow + 2u], nativeClip),
        dot(NativeCameraData[cameraRow + 3u], nativeClip));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool stereoSurfaceMatches(
    float2 rightUv,
    float rightDepth,
    out float2 leftUv)
{
    float3 rightPosition;
    if (!reconstructStereo(
            rightUv,
            rightDepth,
            InverseComposite,
            rightPosition))
        return false;

    float projectedLeftDepth;
    if (!projectToLeft(rightPosition, leftUv, projectedLeftDepth))
        return false;
    // Reuse the exact texel whose raw visibility will be sampled. This avoids
    // qualifying at the continuous reprojected coordinate and then reading a
    // different low-resolution surface through point sampling.
    leftUv = (floor(leftUv * SkylightSize.xy) + 0.5) * SkylightSize.zw;
    const float submittedLeftDepth = LeftSceneDepth.SampleLevel(
        PointClamp, leftUv, 0.0);
    if (!isfinite(submittedLeftDepth) || submittedLeftDepth >= 0.999999)
        return false;
    const float depthTolerance = max(
        StereoParameters.y,
        abs(projectedLeftDepth) * StereoParameters.y);
    if (abs(projectedLeftDepth - submittedLeftDepth) > depthTolerance)
        return false;

    float3 leftPosition;
    if (!reconstructStereo(
            leftUv,
            submittedLeftDepth,
            LeftInverseComposite,
            leftPosition))
        return false;

    float3 rightNeighbor;
    const bool hasNeighbor = reconstructStereo(
        saturate(rightUv + float2(FullSize.z, 0.0)),
        SceneDepth.SampleLevel(
            PointClamp,
            saturate(rightUv + float2(FullSize.z, 0.0)),
            0.0),
        InverseComposite,
        rightNeighbor);
    const float worldPerPixel = hasNeighbor ?
        max(length(rightNeighbor - rightPosition), 1.0e-4) : 1.0e-4;
    if (length(leftPosition - rightPosition) >
        worldPerPixel * StereoParameters.x)
        return false;

    // Geometry agreement alone is insufficient when the captured engine
    // packet contains eye-specific shadow transforms. Require both native
    // projections to address the same filtered shadow footprint; otherwise
    // the right eye performs its original 16 comparison samples.
    float rightNativeDepth;
    float leftNativeDepth;
    float3 rightNativePosition;
    float3 leftNativePosition;
    if (!reconstructNative(
            1u,
            rightUv,
            rightDepth,
            rightNativeDepth,
            rightNativePosition) ||
        !reconstructNative(
            0u,
            leftUv,
            submittedLeftDepth,
            leftNativeDepth,
            leftNativePosition))
        return false;
    const float nativeDepthTolerance = max(
        1.0e-3,
        max(abs(rightNativeDepth), abs(leftNativeDepth)) * 1.0e-3);
    if (abs(rightNativeDepth - leftNativeDepth) > nativeDepthTolerance)
        return false;
    const float shadowUvTolerance = max(
        abs(NativeLight[37].z) * 1.5,
        2.0 / 8192.0);
    [unroll]
    for (uint cascade = 0u; cascade < 2u; ++cascade)
    {
        const float3 rightShadow = projectShadow(
            1u, cascade, rightNativePosition);
        const float3 leftShadow = projectShadow(
            0u, cascade, leftNativePosition);
        if (!all(isfinite(rightShadow)) || !all(isfinite(leftShadow)) ||
            any(abs(rightShadow.xy - leftShadow.xy) > shadowUvTolerance) ||
            abs(rightShadow.z - leftShadow.z) > 1.0e-4)
            return false;
    }
    return true;
}

float main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    const float depth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (!isfinite(depth) || depth >= 0.999999)
        return 1.0;

    if (StereoFlags.y != 0u)
    {
        float2 leftUv;
        if (stereoSurfaceMatches(uv, depth, leftUv))
            return LeftVisibility.SampleLevel(PointClamp, leftUv, 0.0);
    }

    const uint eye = min(Flags.x, 1u);
    float nativeDepth;
    float3 position;
    if (!reconstructNative(eye, uv, depth, nativeDepth, position))
        return 1.0;

    const float visibility = visibilityAt(
        eye,
        nativeDepth,
        position);
    return saturate(lerp(visibility, 1.0, Parameters.x));
}
)hlsl";

    inline constexpr char kSkylightingBlurPixelShaderSource[] = R"hlsl(
cbuffer SkylightingConstants : register(b0)
{
    column_major float4x4 Composite;
    column_major float4x4 InverseComposite;
    column_major float4x4 LeftComposite;
    column_major float4x4 LeftInverseComposite;
    float4 FullSize;
    float4 SkylightSize;
    float4 Parameters;
    uint4 Flags;
    float4 BlurParameters;
    float4 StereoParameters;
    uint4 StereoFlags;
};

Texture2D<float> Visibility : register(t0);
Texture2D<float> SceneDepth : register(t1);
SamplerState PointClamp : register(s0);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    const float centerDepth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    const float center = Visibility.SampleLevel(PointClamp, uv, 0.0);
    if (!isfinite(centerDepth) || centerDepth >= 0.999999)
        return center;

    float total = center * 2.0;
    float weight = 2.0;
    static const float2 directions[8] = {
        float2(1.0, 0.0), float2(0.0, 1.0),
        float2(-1.0, 0.0), float2(0.0, -1.0),
        float2(0.7071, 0.7071), float2(-0.7071, 0.7071),
        float2(-0.7071, -0.7071), float2(0.7071, -0.7071)
    };
    const float radius = clamp(BlurParameters.z, 1.0, 8.0);
    const uint sampleCount = BlurParameters.w >= 0.5 &&
        BlurParameters.w < 1.5 ? 4u : 8u;
    [loop]
    for (uint index = 0u; index < 8u; ++index)
    {
        if (index >= sampleCount) break;
        const float2 sampleUv = saturate(
            uv + directions[index] * radius * SkylightSize.zw);
        const float sampleDepth = SceneDepth.SampleLevel(
            PointClamp, sampleUv, 0.0);
        const float relativeDepth = abs(sampleDepth - centerDepth) /
            max(abs(centerDepth), 1.0e-4);
        const float geometry = exp2(-relativeDepth * 512.0);
        total += Visibility.SampleLevel(PointClamp, sampleUv, 0.0) *
            geometry;
        weight += geometry;
    }
    return saturate(total / max(weight, 1.0e-5));
}
)hlsl";

    // SSAO/SSIL, contact shadows, and skylighting are evaluated independently
    // but share one HDR composition pass. Explicit half conversion preserves
    // the R16G16B16A16 round-trip that separated the original passes.
    inline constexpr char kLightingCompositePixelShaderSource[] = R"hlsl(
cbuffer SsaoConstants : register(b0)
{
    column_major float4x4 SsaoInverseComposite;
    column_major float4x4 SsaoLeftComposite;
    column_major float4x4 SsaoLeftInverseComposite;
    float4 SsaoFullSize;
    float4 SsaoAoSize;
    float4 SsaoSourceSize;
    float4 SsaoParameters;
    uint4 SsaoFlags;
    float4 SsaoFilterParameters;
    float4 SsaoStereoParameters;
    uint4 SsaoStereoFlags;
};

cbuffer ContactShadowConstants : register(b1)
{
    column_major float4x4 ContactComposite;
    column_major float4x4 ContactInverseComposite;
    column_major float4x4 ContactLeftComposite;
    column_major float4x4 ContactLeftInverseComposite;
    float4 ContactFullSize;
    float4 ContactShadowSize;
    float4 ContactLightDirection;
    float4 ContactParameters;
    uint4 ContactFlags;
    float4 ContactStereoParameters;
    uint4 ContactStereoFlags;
};

cbuffer SkylightingConstants : register(b2)
{
    column_major float4x4 SkyComposite;
    column_major float4x4 SkyInverseComposite;
    column_major float4x4 SkyLeftComposite;
    column_major float4x4 SkyLeftInverseComposite;
    float4 SkyFullSize;
    float4 SkySize;
    float4 SkyParameters;
    uint4 SkyFlags;
    float4 SkyBlurParameters;
    float4 SkyStereoParameters;
    uint4 SkyStereoFlags;
};

cbuffer LightingCompositeConstants : register(b3)
{
    uint4 LightingEnabled;
};

cbuffer NativeStereo : register(b8) { float4 NativeStereoData[1]; };
cbuffer NativeCamera : register(b12) { float4 NativeCameraData[51]; };

Texture2D<float4> SceneColor : register(t0);
Texture2D<float4> AoIl : register(t1);
Texture2D<float> ContactVisibility : register(t2);
Texture2D<float> SceneDepth : register(t3);
Texture2D<float> SkyVisibility : register(t4);
Texture2D<float4> SsaoNormalDepth : register(t5);
SamplerState PointClamp : register(s0);
SamplerState LinearClamp : register(s1);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float4 quantizeHalf(float4 value)
{
    return f16tof32(f32tof16(value));
}

float ssaoMixingVisibility(float visibility, uint mixingType)
{
    visibility = saturate(visibility);
    if (mixingType == 1u) return sqrt(visibility);
    if (mixingType == 2u) return visibility;
    if (mixingType == 3u) return visibility * visibility;
    if (mixingType == 4u) return smoothstep(0.0, 1.0, visibility);
    if (mixingType == 5u) return lerp(visibility, 1.0, 0.25);
    if (mixingType == 6u) return lerp(visibility, sqrt(visibility), 0.5);
    if (mixingType == 7u) return saturate((visibility - 0.15) / 0.85);
    return visibility;
}

float ssaoFilterViewDistance(float2 uv)
{
    const float depth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (depth >= 0.999999) return 0.0;
    const float4 homogeneous = mul(
        SsaoInverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    return abs(homogeneous.w) > 1.0e-7 ?
        length(homogeneous.xyz / homogeneous.w) : 0.0;
}

float3 ssaoFilterSurfaceNormal(float2 uv)
{
    const float4 surface = SsaoNormalDepth.SampleLevel(
        PointClamp, uv, 0.0);
    return surface.w > 0.0 ? normalize(surface.xyz) : 0.0;
}

float ssaoFilterGeometryWeight(
    float centerDistance,
    float sampleDistance,
    float3 centerNormal,
    float3 sampleNormal)
{
    if (centerDistance <= 0.0 || sampleDistance <= 0.0)
        return centerDistance == sampleDistance ? 1.0 : 0.0;
    const float threshold = max(
        0.05, min(centerDistance, sampleDistance) * 0.01);
    const float depthWeight = exp2(
        -abs(sampleDistance - centerDistance) / threshold * 2.0);
    const float normalAgreement = dot(centerNormal, sampleNormal);
    const float normalWeight = smoothstep(0.65, 0.98, normalAgreement);
    return depthWeight * normalWeight;
}

float4 ssaoFinalVerticalFilter(float2 uv)
{
    const float centerDistance = ssaoFilterViewDistance(uv);
    const float3 centerNormal = ssaoFilterSurfaceNormal(uv);
    const int radius = clamp((int)SsaoFlags.z, 1, 6);
    float4 accumulated = 0.0;
    float accumulatedWeight = 0.0;
    [unroll]
    for (int tap = -6; tap <= 6; ++tap)
    {
        if (abs(tap) > radius) continue;
        const float2 sampleUv = saturate(
            uv + SsaoFilterParameters.xy * tap *
                SsaoFilterParameters.zw);
        const float normalizedTap = tap / max(1.0, (float)radius);
        const float spatialWeight = exp2(
            -2.0 * normalizedTap * normalizedTap);
        const float weight = spatialWeight * ssaoFilterGeometryWeight(
            centerDistance,
            ssaoFilterViewDistance(sampleUv),
            centerNormal,
            ssaoFilterSurfaceNormal(sampleUv));
        accumulated += AoIl.SampleLevel(
            PointClamp, sampleUv, 0.0) * weight;
        accumulatedWeight += weight;
    }
    return accumulated / max(accumulatedWeight, 1.0e-5);
}

float contactViewDistance(float2 uv)
{
    const float depth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (!isfinite(depth) || depth >= 0.999999) return 0.0;
    const float4 homogeneous = mul(
        ContactInverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    return all(isfinite(homogeneous)) && abs(homogeneous.w) > 1.0e-7 ?
        length(homogeneous.xyz / homogeneous.w) : 0.0;
}

bool reconstructSkyPosition(float2 uv, uint eye, out float3 position)
{
    const float2 sampleUv = saturate(uv);
    const float depth = SceneDepth.SampleLevel(PointClamp, sampleUv, 0.0);
    if (!isfinite(depth) || depth >= 0.999999)
    {
        position = 0.0;
        return false;
    }
    const bool compressedNearDepth = depth <= 0.01;
    const float nativeDepth = compressedNearDepth ?
        depth * 100.0 : depth * 1.01 - 0.01;
    const float baseClipX = sampleUv.x + (float)eye - 1.0;
    const float eyeClipOffset = eye == 0u ? 0.5 : -0.5;
    const float nativeClipX =
        (baseClipX + eyeClipOffset * NativeStereoData[0].x) *
        (NativeStereoData[0].x + 1.0);
    const float4 nativeClip = float4(
        nativeClipX, 1.0 - sampleUv.y * 2.0, nativeDepth, 1.0);
    const uint cameraRow = eye * 4u +
        (compressedNearDepth ? 40u : 32u);
    const float4 homogeneous = float4(
        dot(NativeCameraData[cameraRow + 0u], nativeClip),
        dot(NativeCameraData[cameraRow + 1u], nativeClip),
        dot(NativeCameraData[cameraRow + 2u], nativeClip),
        dot(NativeCameraData[cameraRow + 3u], nativeClip));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

float geometricSkyWeight(float2 uv, uint eye, float3 center)
{
    float3 right;
    float3 down;
    if (!reconstructSkyPosition(
            uv + float2(SkyFullSize.z, 0.0), eye, right) ||
        !reconstructSkyPosition(
            uv + float2(0.0, SkyFullSize.w), eye, down))
        return 0.5;
    float3 normal = normalize(cross(right - center, down - center));
    const float3 toCamera = normalize(-center);
    if (!all(isfinite(normal)) || !all(isfinite(toCamera))) return 0.5;
    if (dot(normal, toCamera) < 0.0) normal = -normal;
    return saturate(normal.z * 0.5 + 0.5);
}

float4 main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    float4 scene = SceneColor.SampleLevel(LinearClamp, uv, 0.0);

    if (LightingEnabled.x != 0u)
    {
        const float4 aoIl = LightingEnabled.w != 0u ?
            quantizeHalf(ssaoFinalVerticalFilter(uv)) :
            AoIl.SampleLevel(LinearClamp, uv, 0.0);
        const bool interior = (SsaoFlags.y & 8u) != 0u;
        const float amount = SsaoParameters.z > 1.0 && !interior ?
            (SsaoParameters.z - 1.0) * 0.25 + 1.0 : SsaoParameters.z;
        const float visibility = ssaoMixingVisibility(
            aoIl.a, SsaoFlags.w);
        const float appliedVisibility = saturate(
            lerp(1.0, visibility, amount));
        const float3 indirect = (SsaoFlags.y & 2u) != 0u ?
            aoIl.rgb * SsaoParameters.w : 0.0;
        scene = quantizeHalf(float4(
            max(scene.rgb * appliedVisibility + indirect, 0.0), scene.a));
    }

    if (LightingEnabled.y != 0u)
    {
        const float centerDistance = contactViewDistance(uv);
        if (centerDistance > 0.0)
        {
            float visibility = 0.0;
            float totalWeight = 0.0;
            [unroll]
            for (int y = -1; y <= 1; ++y)
            {
                [unroll]
                for (int x = -1; x <= 1; ++x)
                {
                    const float2 sampleUv = saturate(
                        uv + float2(x, y) * ContactShadowSize.zw);
                    const float sampleDistance = contactViewDistance(sampleUv);
                    const float relativeDepth =
                        abs(sampleDistance - centerDistance) /
                        max(centerDistance, 0.05);
                    const float geometryWeight = exp2(-relativeDepth * 128.0);
                    const float spatialWeight = (x == 0 && y == 0) ? 1.0 :
                        ((x == 0 || y == 0) ? 0.625 : 0.375);
                    const float weight = geometryWeight * spatialWeight;
                    visibility += ContactVisibility.SampleLevel(
                        PointClamp, sampleUv, 0.0) * weight;
                    totalWeight += weight;
                }
            }
            visibility /= max(totalWeight, 1.0e-5);
            scene = float4(
                max(scene.rgb * saturate(visibility), 0.0), scene.a);
        }
        scene = quantizeHalf(scene);
    }

    if (LightingEnabled.z != 0u)
    {
        const uint eye = min(SkyFlags.x, 1u);
        float3 relativePosition;
        if (reconstructSkyPosition(uv, eye, relativePosition))
        {
            const float visibility = SkyVisibility.SampleLevel(
                LinearClamp, uv, 0.0);
            const float skyWeight = geometricSkyWeight(
                uv, eye, relativePosition);
            const float skyAmbient = SkyFlags.y != 0u ?
                lerp(SkyParameters.w, SkyParameters.z, skyWeight) : 0.0;
            const float targetScale = max(
                SkyParameters.y * saturate(visibility) + skyAmbient, 0.0);
            const float ambientShare = 0.65;
            const float hdrScale = clamp(
                lerp(1.0, targetScale, ambientShare), 0.35, 1.8);
            scene = float4(max(scene.rgb * hdrScale, 0.0), scene.a);
        }
        scene = quantizeHalf(scene);
    }
    return scene;
}
)hlsl";

    // Half-resolution eye-local SSR trace. Scene depth and HDR color are
    // private eye textures. FO4VR's verified normal/material G-buffers remain
    // packed side-by-side atlases and are sampled only from the selected eye.
    inline constexpr char kReflectionTracePixelShaderSource[] = R"hlsl(
cbuffer ReflectionConstants : register(b0)
{
    column_major float4x4 Composite;
    column_major float4x4 InverseComposite;
    float4 FullSize;
    float4 TraceSize;
    float4 Parameters;
    uint4 Flags;
};

Texture2D<float4> SceneColor : register(t0);
Texture2D<float> SceneDepth : register(t1);
Texture2D<float4> PackedNormalAtlas : register(t2);
Texture2D<float4> MaterialAtlas : register(t3);
SamplerState PointClamp : register(s0);
SamplerState LinearClamp : register(s1);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

bool reconstruct(float2 uv, out float3 position)
{
    const float depth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (!isfinite(depth) || depth >= 0.999999)
    {
        position = 0.0;
        return false;
    }
    const float4 homogeneous = mul(
        InverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool reconstructAtDepth(float2 uv, float depth, out float3 position)
{
    const float4 homogeneous = mul(
        InverseComposite,
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-7)
    {
        position = 0.0;
        return false;
    }
    position = homogeneous.xyz / homogeneous.w;
    return all(isfinite(position));
}

bool projectPosition(float3 position, out float2 uv, out float depth)
{
    const float4 clip = mul(Composite, float4(position, 1.0));
    if (!all(isfinite(clip)) || clip.w <= 1.0e-7)
    {
        uv = 0.0;
        depth = 1.0;
        return false;
    }
    const float3 ndc = clip.xyz / clip.w;
    uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    depth = ndc.z;
    return all(isfinite(float3(uv, depth))) &&
        all(uv > FullSize.zw) && all(uv < 1.0 - FullSize.zw) &&
        depth > 0.0 && depth < 1.0;
}

bool geometricNormal(
    float2 uv,
    float3 center,
    float3 toCamera,
    out float3 normal)
{
    float3 leftPosition;
    float3 rightPosition;
    float3 upPosition;
    float3 downPosition;
    const bool leftValid = reconstruct(uv - float2(FullSize.z, 0.0), leftPosition);
    const bool rightValid = reconstruct(uv + float2(FullSize.z, 0.0), rightPosition);
    const bool upValid = reconstruct(uv - float2(0.0, FullSize.w), upPosition);
    const bool downValid = reconstruct(uv + float2(0.0, FullSize.w), downPosition);
    if ((!leftValid && !rightValid) || (!upValid && !downValid))
    {
        normal = 0.0;
        return false;
    }
    const float3 dxLeft = center - leftPosition;
    const float3 dxRight = rightPosition - center;
    const float3 dyUp = center - upPosition;
    const float3 dyDown = downPosition - center;
    const float3 dx = !leftValid ? dxRight :
        (!rightValid ? dxLeft :
            (dot(dxLeft, dxLeft) < dot(dxRight, dxRight) ? dxLeft : dxRight));
    const float3 dy = !upValid ? dyDown :
        (!downValid ? dyUp :
            (dot(dyUp, dyUp) < dot(dyDown, dyDown) ? dyUp : dyDown));
    normal = normalize(cross(dx, dy));
    if (!all(isfinite(normal)) || !all(isfinite(toCamera)))
        return false;
    if (dot(normal, toCamera) < 0.0)
        normal = -normal;
    return true;
}

float packedNormalContinuity(float2 packedUv)
{
    const float2 atlasPixel = float2(FullSize.z * 0.5, FullSize.w);
    const float2 center = PackedNormalAtlas.SampleLevel(
        PointClamp, packedUv, 0.0).xy;
    const float2 left = PackedNormalAtlas.SampleLevel(
        PointClamp, packedUv - float2(atlasPixel.x, 0.0), 0.0).xy;
    const float2 right = PackedNormalAtlas.SampleLevel(
        PointClamp, packedUv + float2(atlasPixel.x, 0.0), 0.0).xy;
    const float2 up = PackedNormalAtlas.SampleLevel(
        PointClamp, packedUv - float2(0.0, atlasPixel.y), 0.0).xy;
    const float2 down = PackedNormalAtlas.SampleLevel(
        PointClamp, packedUv + float2(0.0, atlasPixel.y), 0.0).xy;
    const float horizontal = min(
        dot(center - left, center - left),
        dot(center - right, center - right));
    const float vertical = min(
        dot(center - up, center - up),
        dot(center - down, center - down));
    return exp2(-(horizontal + vertical) * 96.0);
}

float4 main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    const uint eye = min(Flags.x, 1u);
    const float2 packedUv = float2((uv.x + (float)eye) * 0.5, uv.y);
    const float4 material = MaterialAtlas.SampleLevel(
        PointClamp, packedUv, 0.0);
    const float reflectionMask = saturate(material.x);
    const float roughness = saturate(material.z * material.z * 50.0);
    const float smoothness = 1.0 - roughness;
    const float materialResponse =
        reflectionMask * smoothness * smoothness;
    if (materialResponse <= 0.001 || (Flags.w & 3u) == 0u)
        return 0.0;

    float3 center;
    float3 nearPosition;
    float3 normal;
    if (!reconstruct(uv, center) ||
        !reconstructAtDepth(uv, 0.0, nearPosition))
        return 0.0;

    const float3 incident = normalize(center - nearPosition);
    const float3 toCamera = -incident;
    if (!geometricNormal(uv, center, toCamera, normal))
        return 0.0;

    const float puddleWeight = smoothstep(0.45, 0.85, normal.z);
    const float surfaceClass = (Flags.w & 1u) != 0u ? 1.0 :
        ((Flags.w & 2u) != 0u ? puddleWeight : 0.0);
    if (surfaceClass <= 0.01)
        return 0.0;

    const float3 reflected = normalize(reflect(incident, normal));
    if (!all(isfinite(incident)) || !all(isfinite(reflected)))
        return 0.0;

    const uint requestedMaximumSteps = clamp(Flags.y, 4u, 32u);
    const uint requestedRefinementSteps = clamp(Flags.z, 2u, 6u);
    float foveatedQuality = 1.0;
    if ((Flags.w & 4u) != 0u)
    {
        const float2 lensPosition = abs(uv * 2.0 - 1.0);
        const float superellipse = pow(
            pow(lensPosition.x, 4.0) + pow(lensPosition.y, 4.0),
            0.25);
        foveatedQuality = 1.0 - smoothstep(0.55, 1.05, superellipse);
    }
    const uint minimumSteps = max(4u, (requestedMaximumSteps + 1u) / 2u);
    const uint maximumSteps = clamp(
        (uint)round(lerp(
            (float)minimumSteps,
            (float)requestedMaximumSteps,
            foveatedQuality)),
        minimumSteps,
        requestedMaximumSteps);
    const uint minimumRefinementSteps = 2u;
    const uint refinementSteps = clamp(
        (uint)round(lerp(
            (float)minimumRefinementSteps,
            (float)requestedRefinementSteps,
            foveatedQuality)),
        minimumRefinementSteps,
        requestedRefinementSteps);
    const float maximumDistance = max(Parameters.x, 16.0);
    const float baseThickness = max(Parameters.y, 0.25);
    const float minimumTravel = max(baseThickness * 1.5, 2.0);
    const float3 origin = center + normal * baseThickness;
    float previousTravel = minimumTravel;
    float previousGap = 0.0;
    bool previousValid = false;
    float2 hitUv = 0.0;
    float hitConfidence = 0.0;

    [loop]
    for (uint step = 0u; step < 32u && step < maximumSteps; ++step)
    {
        const float normalizedStep = (float)(step + 1u) / (float)maximumSteps;
        const float travel = lerp(
            minimumTravel,
            maximumDistance,
            normalizedStep * normalizedStep);
        float2 rayUv;
        float rayDepth;
        if (!projectPosition(
                origin + reflected * travel, rayUv, rayDepth))
            break;

        const float sceneDepth = SceneDepth.SampleLevel(
            PointClamp, rayUv, 0.0);
        if (!isfinite(sceneDepth) || sceneDepth >= 0.999999)
        {
            previousValid = false;
            continue;
        }
        const float depthGap = rayDepth - sceneDepth;
        float3 scenePosition;
        if (!reconstruct(rayUv, scenePosition))
        {
            previousValid = false;
            continue;
        }
        if (previousValid && previousGap < 0.0 && depthGap >= 0.0)
        {
            float lower = previousTravel;
            float upper = travel;
            float2 refinedUv = rayUv;
            [loop]
            for (uint refine = 0u; refine < 6u &&
                 refine < refinementSteps; ++refine)
            {
                const float candidateTravel = (lower + upper) * 0.5;
                float2 candidateUv;
                float candidateRayDepth;
                if (!projectPosition(
                        origin + reflected * candidateTravel,
                        candidateUv,
                        candidateRayDepth))
                {
                    lower = candidateTravel;
                    continue;
                }
                const float candidateSceneDepth = SceneDepth.SampleLevel(
                    PointClamp, candidateUv, 0.0);
                if (!isfinite(candidateSceneDepth) ||
                    candidateSceneDepth >= 0.999999)
                {
                    lower = candidateTravel;
                    continue;
                }
                if (candidateRayDepth >= candidateSceneDepth)
                {
                    upper = candidateTravel;
                    refinedUv = candidateUv;
                }
                else
                {
                    lower = candidateTravel;
                }
            }
            float3 refinedScene;
            float3 hitNormal;
            const float rayForward = reconstruct(refinedUv, refinedScene) ?
                dot(refinedScene - origin, reflected) : -1.0;
            const float3 closestPoint =
                origin + reflected * max(rayForward, 0.0);
            const float separation = rayForward > minimumTravel ?
                length(refinedScene - closestPoint) : 1.0e9;
            const float thickness = baseThickness +
                max(rayForward * Parameters.z, 0.0);
            float3 hitNearPosition;
            if (rayForward > minimumTravel && separation <= thickness &&
                reconstructAtDepth(
                    refinedUv,
                    0.0,
                    hitNearPosition) &&
                geometricNormal(
                    refinedUv,
                    refinedScene,
                    normalize(hitNearPosition - refinedScene),
                    hitNormal))
            {
                const float hitFacing = saturate(
                    dot(hitNormal, -reflected));
                if (hitFacing > 0.05)
                {
                    hitUv = refinedUv;
                    const float edge = min(
                        min(hitUv.x, 1.0 - hitUv.x),
                        min(hitUv.y, 1.0 - hitUv.y));
                    const float edgeFade = saturate(
                        edge / max(Parameters.w, 1.0e-4));
                    const float travelFade = 1.0 -
                        saturate(upper / maximumDistance);
                    const float selfFade = saturate(
                        length((hitUv - uv) * FullSize.xy) / 6.0);
                    const float separationConfidence =
                        1.0 - saturate(separation / max(thickness, 1.0e-4));
                    const float hitFacingConfidence = smoothstep(
                        0.05, 0.35, hitFacing);
                    const float2 hitPackedUv = float2(
                        (hitUv.x + (float)eye) * 0.5,
                        hitUv.y);
                    hitConfidence = edgeFade * travelFade * selfFade *
                        separationConfidence * hitFacingConfidence *
                        packedNormalContinuity(packedUv) *
                        packedNormalContinuity(hitPackedUv);
                    break;
                }
            }
        }
        previousTravel = travel;
        previousGap = depthGap;
        previousValid = true;
    }

    if (hitConfidence <= 0.0)
        return 0.0;

    const float viewFacing = saturate(dot(normal, -incident));
    const float fresnel = 0.25 + 0.75 * pow(1.0 - viewFacing, 5.0);
    const float strength = saturate(
        materialResponse * surfaceClass * hitConfidence * fresnel);
    const float3 reflectedColor = SceneColor.SampleLevel(
        LinearClamp, hitUv, 0.0).rgb;
    return float4(max(reflectedColor, 0.0), strength);
}
)hlsl";

    // Full-resolution bilateral resolve. It upsamples the private eye trace
    // without crossing FO4VR depth, packed-normal, or material boundaries.
    inline constexpr char kReflectionCompositePixelShaderSource[] = R"hlsl(
cbuffer ReflectionConstants : register(b0)
{
    column_major float4x4 Composite;
    column_major float4x4 InverseComposite;
    float4 FullSize;
    float4 TraceSize;
    float4 Parameters;
    uint4 Flags;
};

Texture2D<float4> SceneColor : register(t0);
Texture2D<float4> ReflectionTrace : register(t1);
Texture2D<float> SceneDepth : register(t2);
Texture2D<float4> PackedNormalAtlas : register(t3);
Texture2D<float4> MaterialAtlas : register(t4);
SamplerState PointClamp : register(s0);
SamplerState LinearClamp : register(s1);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 textureCoordinate : TEXCOORD0;
};

float2 packedUv(float2 eyeUv, uint eye)
{
    return float2((eyeUv.x + (float)eye) * 0.5, eyeUv.y);
}

float4 main(PixelInput input) : SV_TARGET
{
    const float2 uv = saturate(input.textureCoordinate);
    const float4 scene = SceneColor.SampleLevel(LinearClamp, uv, 0.0);
    const float centerDepth = SceneDepth.SampleLevel(PointClamp, uv, 0.0);
    if (!isfinite(centerDepth) || centerDepth >= 0.999999)
        return scene;

    const uint eye = min(Flags.x, 1u);
    const float2 centerPackedUv = packedUv(uv, eye);
    const float2 centerNormal = PackedNormalAtlas.SampleLevel(
        PointClamp, centerPackedUv, 0.0).xy;
    const float4 centerMaterial = MaterialAtlas.SampleLevel(
        PointClamp, centerPackedUv, 0.0);
    const float centerReflectionMask = saturate(centerMaterial.x);
    const float centerRoughness = saturate(
        centerMaterial.z * centerMaterial.z * 50.0);
    const float centerSmoothness = 1.0 - centerRoughness;
    const float centerMaterialResponse =
        centerReflectionMask * centerSmoothness * centerSmoothness;
    if (centerMaterialResponse <= 0.001)
        return scene;

    const float depthSlope = max(
        max(abs(ddx(centerDepth)), abs(ddy(centerDepth))),
        1.0e-6);
    const float depthThreshold = depthSlope * 4.0 + 1.0e-5;
    float3 accumulatedColor = 0.0;
    float accumulatedConfidence = 0.0;
    float eligibleWeight = 0.0;

    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const float2 sampleUv = saturate(
                uv + float2(x, y) * TraceSize.zw);
            const float sampleDepth = SceneDepth.SampleLevel(
                PointClamp, sampleUv, 0.0);
            if (!isfinite(sampleDepth) || sampleDepth >= 0.999999)
                continue;

            const float2 samplePackedUv = packedUv(sampleUv, eye);
            const float2 sampleNormal = PackedNormalAtlas.SampleLevel(
                PointClamp, samplePackedUv, 0.0).xy;
            const float4 sampleMaterial = MaterialAtlas.SampleLevel(
                PointClamp, samplePackedUv, 0.0);
            const float sampleReflectionMask = saturate(sampleMaterial.x);
            const float sampleRoughness = saturate(
                sampleMaterial.z * sampleMaterial.z * 50.0);
            const float2 normalDelta = sampleNormal - centerNormal;
            const float depthWeight = exp2(
                -abs(sampleDepth - centerDepth) /
                    depthThreshold * 2.0);
            const float normalWeight = exp2(
                -dot(normalDelta, normalDelta) * 96.0);
            const float materialWeight = exp2(
                -abs(sampleReflectionMask - centerReflectionMask) * 12.0 -
                abs(sampleRoughness - centerRoughness) * 16.0);
            const float spatialWeight = (x == 0 && y == 0) ? 1.0 :
                ((x == 0 || y == 0) ? 0.625 : 0.375);
            const float weight = depthWeight * normalWeight *
                materialWeight * spatialWeight;
            const float4 trace = ReflectionTrace.SampleLevel(
                PointClamp, sampleUv, 0.0);
            const float confidence = saturate(trace.a);
            accumulatedColor += trace.rgb * weight * confidence;
            accumulatedConfidence += weight * confidence;
            eligibleWeight += weight;
        }
    }

    if (accumulatedConfidence <= 1.0e-5 || eligibleWeight <= 1.0e-5)
        return scene;
    const float3 reflectedColor =
        accumulatedColor / accumulatedConfidence;
    const float strength = saturate(min(
        accumulatedConfidence / eligibleWeight,
        centerMaterialResponse));
    return float4(
        max(lerp(scene.rgb, reflectedColor, strength), 0.0),
        scene.a);
}
)hlsl";
}
