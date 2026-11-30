#ifndef EFFECTS_10_5_LAND_LOD_BLEND
#define EFFECTS_10_5_LAND_LOD_BLEND 0
#endif

#ifndef EFFECTS_10_5_INSTANCED_LANDSCAPE
#define EFFECTS_10_5_INSTANCED_LANDSCAPE 0
#endif

#ifndef EFFECTS_10_5_PARALLAX_QUALITY
#define EFFECTS_10_5_PARALLAX_QUALITY 1
#endif

#ifndef EFFECTS_10_5_MESH_PARALLAX
#define EFFECTS_10_5_MESH_PARALLAX 0
#endif

#ifndef EFFECTS_10_5_MESH_VERTEX_COLOR
#define EFFECTS_10_5_MESH_VERTEX_COLOR 0
#endif

#if !EFFECTS_10_5_MESH_PARALLAX

cbuffer PerMaterial : register(b2)
{
    float4 cb2[9];
};

#if EFFECTS_10_5_LAND_LOD_BLEND
cbuffer LandscapeLodGlobals : register(b0)
{
    float4 cb0[1];
};
#endif

// Quality is compiled into one exact replacement variant. Runtime quality
// switches select another variant instead of touching an engine constant-
// buffer slot around every landscape draw.
static const float parallaxDepth = 0.035;
static const float grazingClamp = 0.18;
static const float fadeStart = 2048.0;
static const float fadeEnd = 8192.0;
#if EFFECTS_10_5_PARALLAX_QUALITY == 0
static const float minimumSteps = 8.0;
static const float maximumSteps = 12.0;
#elif EFFECTS_10_5_PARALLAX_QUALITY == 2
static const float minimumSteps = 16.0;
static const float maximumSteps = 28.0;
#else
static const float minimumSteps = 12.0;
static const float maximumSteps = 20.0;
#endif

cbuffer PerGeometry : register(b12)
{
    float4 cb12[71];
};

#if EFFECTS_10_5_INSTANCED_LANDSCAPE
struct LandscapeLayerIndices
{
    float4 reserved0;
    float2 reserved1;
    uint lodTextureSlice;
    uint diffuse0;
    uint normal0;
    uint specular0;
    uint diffuse1;
    uint normal1;
    uint specular1;
    uint diffuse2;
    uint normal2;
    uint specular2;
    uint diffuse3;
    uint normal3;
    uint specular3;
};

Texture2DArray<float4> TexDiffuseLayers : register(t0);
Texture2DArray<float4> TexNormalLayers : register(t1);
Texture2DArray<float4> TexSpecularLayers : register(t2);
Texture2DArray<float4> TexLodMultiplierLayers : register(t3);
StructuredBuffer<LandscapeLayerIndices> LandscapeIndices : register(t4);
#else
Texture2D<float4> TexDiffuse0 : register(t0);
Texture2D<float4> TexDiffuse1 : register(t1);
Texture2D<float4> TexDiffuse2 : register(t2);
Texture2D<float4> TexDiffuse3 : register(t3);
Texture2D<float4> TexNormal0 : register(t4);
Texture2D<float4> TexNormal1 : register(t5);
Texture2D<float4> TexNormal2 : register(t6);
Texture2D<float4> TexNormal3 : register(t7);
Texture2D<float4> TexSpecular0 : register(t8);
Texture2D<float4> TexSpecular1 : register(t9);
Texture2D<float4> TexSpecular2 : register(t10);
Texture2D<float4> TexSpecular3 : register(t11);
#if EFFECTS_10_5_LAND_LOD_BLEND
Texture2D<float4> TexLodMultiplier : register(t14);
#endif
#endif

#if EFFECTS_10_5_LAND_LOD_BLEND
Texture2D<float4> TexLandscapeLodDiffuse : register(t13);
Texture2D<float4> TexLandscapeLodNormal : register(t15);
#endif

SamplerState Samp0 : register(s0);
SamplerState Samp1 : register(s1);
SamplerState Samp2 : register(s2);
SamplerState Samp3 : register(s3);
#if !EFFECTS_10_5_INSTANCED_LANDSCAPE
SamplerState Samp4 : register(s4);
SamplerState Samp5 : register(s5);
SamplerState Samp6 : register(s6);
SamplerState Samp7 : register(s7);
SamplerState Samp8 : register(s8);
SamplerState Samp9 : register(s9);
SamplerState Samp10 : register(s10);
SamplerState Samp11 : register(s11);
#endif
#if EFFECTS_10_5_LAND_LOD_BLEND
SamplerState SampLandscapeLodDiffuse : register(s13);
#if !EFFECTS_10_5_INSTANCED_LANDSCAPE
SamplerState SampLodMultiplier : register(s14);
#endif
SamplerState SampLandscapeLodNormal : register(s15);
#endif

struct PSInput
{
    float4 position : SV_POSITION;
    float3 tangent : TEXCOORD0;
    float3 bitangent : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float4 currentPosition : TEXCOORD3;
    float4 previousPosition : TEXCOORD4;
    float4 vertexColor : COLOR0;
#if EFFECTS_10_5_INSTANCED_LANDSCAPE
    uint landscapeRecordIndex : COLOR2;
    uint eyeIndex : EYEINDEX;
#endif
    float2 lodMultiplierUv : TEXCOORD6;
    float4 layerWeights : TEXCOORD7;
    float3 landscapeLodCoordinatesAndBlend : TEXCOORD8;
#if !EFFECTS_10_5_INSTANCED_LANDSCAPE
    uint eyeIndex : EYEINDEX;
#endif
    bool isFrontFace : SV_IsFrontFace;
};

struct PSOutput
{
    float4 target0 : SV_Target0;
    float2 target1 : SV_Target1;
    float4 target2 : SV_Target2;
    float4 target3 : SV_Target3;
    float3 target4 : SV_Target4;
    float2 target5 : SV_Target5;
};

float4 NormalizeLandscapeWeights(float4 weights)
{
    const float4 positive = max(weights, 0.0);
    const float sum = dot(positive, 1.0);
    return positive / max(sum, 1.0e-5);
}

#if EFFECTS_10_5_INSTANCED_LANDSCAPE
float BlendedDepth(
    float2 uv,
    float2 gradientX,
    float2 gradientY,
    float4 weights,
    LandscapeLayerIndices indices)
{
    float4 height = 0.0;
    [branch]
    if (weights.x > 0.0)
        height.x = TexSpecularLayers.SampleGrad(
            Samp2, float3(uv, float(indices.specular0)),
            gradientX, gradientY).a;
    [branch]
    if (weights.y > 0.0)
        height.y = TexSpecularLayers.SampleGrad(
            Samp2, float3(uv, float(indices.specular1)),
            gradientX, gradientY).a;
    [branch]
    if (weights.z > 0.0)
        height.z = TexSpecularLayers.SampleGrad(
            Samp2, float3(uv, float(indices.specular2)),
            gradientX, gradientY).a;
    [branch]
    if (weights.w > 0.0)
        height.w = TexSpecularLayers.SampleGrad(
            Samp2, float3(uv, float(indices.specular3)),
            gradientX, gradientY).a;
    // Complex-parallax landscape textures store elevation in specular alpha:
    // white protrudes and black recedes. The intersection loop advances
    // through depth, so elevation must be inverted exactly once here.
    return 1.0 - dot(height, weights);
}
#else
float BlendedDepth(
    float2 uv,
    float2 gradientX,
    float2 gradientY,
    float4 weights)
{
    float4 height = 0.0;
    [branch]
    if (weights.x > 0.0)
        height.x = TexSpecular0.SampleGrad(
            Samp8, uv, gradientX, gradientY).a;
    [branch]
    if (weights.y > 0.0)
        height.y = TexSpecular1.SampleGrad(
            Samp9, uv, gradientX, gradientY).a;
    [branch]
    if (weights.z > 0.0)
        height.z = TexSpecular2.SampleGrad(
            Samp10, uv, gradientX, gradientY).a;
    [branch]
    if (weights.w > 0.0)
        height.w = TexSpecular3.SampleGrad(
            Samp11, uv, gradientX, gradientY).a;
    return 1.0 - dot(height, weights);
}
#endif

float2 ApplyComplexParallax(
    PSInput input,
    float2 uv,
    float2 gradientX,
    float2 gradientY
#if EFFECTS_10_5_INSTANCED_LANDSCAPE
    , LandscapeLayerIndices indices
#endif
    )
{
    const float distanceSquared = dot(
        input.currentPosition.xyz,
        input.currentPosition.xyz);
    if (distanceSquared >= fadeEnd * fadeEnd || parallaxDepth <= 0.0)
    {
        return uv;
    }
    float fade = 1.0;
    if (distanceSquared > fadeStart * fadeStart)
    {
        const float distanceFromEye = sqrt(distanceSquared);
        fade = 1.0 - saturate(
            (distanceFromEye - fadeStart) /
            max(fadeEnd - fadeStart, 1.0));
    }
#if EFFECTS_10_5_LAND_LOD_BLEND
    fade *= 1.0 - saturate(input.landscapeLodCoordinatesAndBlend.z);
#endif
    if (fade <= 0.0) {
        return uv;
    }

    // The paired FO4VR landscape VS emits an eye-relative position in world
    // axes and a tangent basis already rotated by b12[0..2]. Rotate the ray
    // into the same basis before projection. The eye-relative translation is
    // already distinct per EYEINDEX, so no monoscopic CPU camera is involved.
    const float3 eyeRelativeViewPosition = float3(
        dot(cb12[0].xyz, input.currentPosition.xyz),
        dot(cb12[1].xyz, input.currentPosition.xyz),
        dot(cb12[2].xyz, input.currentPosition.xyz));
    const float3 viewDirection = normalize(-eyeRelativeViewPosition);
    // TEXCOORD0/1/2 are the rows of the tangent-to-view matrix, not the
    // tangent, bitangent, and normal axes themselves. The inverse of this
    // orthonormal matrix is its transpose, whose columns are assembled here.
    const float3 tangentAxis = normalize(float3(
        input.tangent.x,
        input.bitangent.x,
        input.normal.x));
    const float3 bitangentAxis = normalize(float3(
        input.tangent.y,
        input.bitangent.y,
        input.normal.y));
    const float3 normalAxis = normalize(float3(
        input.tangent.z,
        input.bitangent.z,
        input.normal.z));
    float3 tangentView;
    tangentView.x = dot(viewDirection, tangentAxis);
    tangentView.y = dot(viewDirection, bitangentAxis);
    tangentView.z = dot(viewDirection, normalAxis);
    tangentView.z = input.isFrontFace ? tangentView.z : -tangentView.z;

    const float viewZ = max(abs(tangentView.z), grazingClamp);
    const float grazing = 1.0 - saturate(viewZ);
    const float stepCount = round(lerp(
        max(minimumSteps, 1.0),
        max(maximumSteps, minimumSteps),
        grazing));
    const float layerStep = 1.0 / stepCount;
    const float2 rayStep =
        (tangentView.xy / viewZ) * (parallaxDepth * fade / stepCount);
    const float4 weights = NormalizeLandscapeWeights(input.layerWeights);

    float2 currentUv = uv;
    float currentLayer = 0.0;
#if EFFECTS_10_5_INSTANCED_LANDSCAPE
    float sampledDepth = BlendedDepth(
        currentUv, gradientX, gradientY, weights, indices);
#else
    float sampledDepth = BlendedDepth(
        currentUv, gradientX, gradientY, weights);
#endif
    float2 previousUv = currentUv + rayStep;
    float previousLayer = currentLayer - layerStep;
    float previousDepth = 0.0;
    bool marched = false;
    [loop]
    for (uint step = 0u; step < 32u &&
         float(step) < stepCount && currentLayer < sampledDepth; ++step) {
        previousUv = currentUv;
        previousLayer = currentLayer;
        previousDepth = sampledDepth;
        marched = true;
        currentUv -= rayStep;
        currentLayer += layerStep;
#if EFFECTS_10_5_INSTANCED_LANDSCAPE
        sampledDepth = BlendedDepth(
            currentUv, gradientX, gradientY, weights, indices);
#else
        sampledDepth = BlendedDepth(
            currentUv, gradientX, gradientY, weights);
#endif
    }

    if (!marched)
    {
#if EFFECTS_10_5_INSTANCED_LANDSCAPE
        previousDepth = BlendedDepth(
            previousUv, gradientX, gradientY, weights, indices);
#else
        previousDepth = BlendedDepth(
            previousUv, gradientX, gradientY, weights);
#endif
    }
    const float after = sampledDepth - currentLayer;
    const float before = previousDepth - previousLayer;
    const float crossingSpan = after - before;
    const float interpolation = saturate(
        after / ((abs(crossingSpan) > 1.0e-5) ?
            crossingSpan : -1.0e-5));
    return lerp(currentUv, previousUv, interpolation);
}

void AccumulateLandscapeLayer(
    float weight,
    float3 sampledDiffuse,
    float2 sampledNormal,
    float2 sampledSpecular,
    inout float3 diffuse,
    inout float3 normal,
    inout float2 specular)
{
    [branch]
    if (weight > 0.0) {
        const float2 normalXY = (sampledNormal * 2.0) - 1.0;
        const float normalZ = sqrt(
            1.0 - min(dot(normalXY, normalXY), 1.0));
        diffuse += sampledDiffuse * weight;
        normal += float3(normalXY, normalZ) * weight;
        specular += sampledSpecular * weight;
    }
}

#if !EFFECTS_10_5_LAND_LOD_BLEND
[earlydepthstencil]
#endif
PSOutput PSMain(PSInput input)
{
    PSOutput output;
    const float2 baseUv = float2(
        input.currentPosition.w,
        input.previousPosition.w);
    const float2 gradientX = ddx(baseUv);
    const float2 gradientY = ddy(baseUv);

#if EFFECTS_10_5_INSTANCED_LANDSCAPE
    const LandscapeLayerIndices layerIndices =
        LandscapeIndices[input.landscapeRecordIndex];
    const float2 uv = ApplyComplexParallax(
        input, baseUv, gradientX, gradientY, layerIndices);
    const float3 diffuse0 = TexDiffuseLayers.SampleGrad(
        Samp0, float3(uv, float(layerIndices.diffuse0)),
        gradientX, gradientY).xyz;
    const float3 diffuse1 = TexDiffuseLayers.SampleGrad(
        Samp0, float3(uv, float(layerIndices.diffuse1)),
        gradientX, gradientY).xyz;
    const float3 diffuse2 = TexDiffuseLayers.SampleGrad(
        Samp0, float3(uv, float(layerIndices.diffuse2)),
        gradientX, gradientY).xyz;
    const float3 diffuse3 = TexDiffuseLayers.SampleGrad(
        Samp0, float3(uv, float(layerIndices.diffuse3)),
        gradientX, gradientY).xyz;
    const float2 normal0 = TexNormalLayers.SampleGrad(
        Samp1, float3(uv, float(layerIndices.normal0)),
        gradientX, gradientY).xy;
    const float2 normal1 = TexNormalLayers.SampleGrad(
        Samp1, float3(uv, float(layerIndices.normal1)),
        gradientX, gradientY).xy;
    const float2 normal2 = TexNormalLayers.SampleGrad(
        Samp1, float3(uv, float(layerIndices.normal2)),
        gradientX, gradientY).xy;
    const float2 normal3 = TexNormalLayers.SampleGrad(
        Samp1, float3(uv, float(layerIndices.normal3)),
        gradientX, gradientY).xy;
    const float2 specular0 = TexSpecularLayers.SampleGrad(
        Samp2, float3(uv, float(layerIndices.specular0)),
        gradientX, gradientY).xy;
    const float2 specular1 = TexSpecularLayers.SampleGrad(
        Samp2, float3(uv, float(layerIndices.specular1)),
        gradientX, gradientY).xy;
    const float2 specular2 = TexSpecularLayers.SampleGrad(
        Samp2, float3(uv, float(layerIndices.specular2)),
        gradientX, gradientY).xy;
    const float2 specular3 = TexSpecularLayers.SampleGrad(
        Samp2, float3(uv, float(layerIndices.specular3)),
        gradientX, gradientY).xy;
#else
    const float2 uv = ApplyComplexParallax(
        input, baseUv, gradientX, gradientY);
    const float3 diffuse0 = TexDiffuse0.SampleGrad(
        Samp0, uv, gradientX, gradientY).xyz;
    const float3 diffuse1 = TexDiffuse1.SampleGrad(
        Samp1, uv, gradientX, gradientY).xyz;
    const float3 diffuse2 = TexDiffuse2.SampleGrad(
        Samp2, uv, gradientX, gradientY).xyz;
    const float3 diffuse3 = TexDiffuse3.SampleGrad(
        Samp3, uv, gradientX, gradientY).xyz;
    const float2 normal0 = TexNormal0.SampleGrad(
        Samp4, uv, gradientX, gradientY).xy;
    const float2 normal1 = TexNormal1.SampleGrad(
        Samp5, uv, gradientX, gradientY).xy;
    const float2 normal2 = TexNormal2.SampleGrad(
        Samp6, uv, gradientX, gradientY).xy;
    const float2 normal3 = TexNormal3.SampleGrad(
        Samp7, uv, gradientX, gradientY).xy;
    const float2 specular0 = TexSpecular0.SampleGrad(
        Samp8, uv, gradientX, gradientY).xy;
    const float2 specular1 = TexSpecular1.SampleGrad(
        Samp9, uv, gradientX, gradientY).xy;
    const float2 specular2 = TexSpecular2.SampleGrad(
        Samp10, uv, gradientX, gradientY).xy;
    const float2 specular3 = TexSpecular3.SampleGrad(
        Samp11, uv, gradientX, gradientY).xy;
#endif

    float3 diffuse = 0.0;
    float3 detailNormal = 0.0;
    float2 specular = 0.0;
    AccumulateLandscapeLayer(input.layerWeights.x, diffuse0, normal0,
        specular0, diffuse, detailNormal, specular);
    AccumulateLandscapeLayer(input.layerWeights.y, diffuse1, normal1,
        specular1, diffuse, detailNormal, specular);
    AccumulateLandscapeLayer(input.layerWeights.z, diffuse2, normal2,
        specular2, diffuse, detailNormal, specular);
    AccumulateLandscapeLayer(input.layerWeights.w, diffuse3, normal3,
        specular3, diffuse, detailNormal, specular);

#if EFFECTS_10_5_LAND_LOD_BLEND
    const float2 landscapeLodBase =
        input.landscapeLodCoordinatesAndBlend.xy + cb0[0].zw;
    const float blendFactor = input.landscapeLodCoordinatesAndBlend.z;
    const float3 landscapeLodDiffuse =
        (TexLandscapeLodDiffuse.Sample(
            SampLandscapeLodDiffuse,
            landscapeLodBase * 0.00025).xyz * 3.777778) - 2.006;
#if EFFECTS_10_5_INSTANCED_LANDSCAPE
    const float3 lodMultiplier = TexLodMultiplierLayers.Sample(
        Samp3,
        float3(input.lodMultiplierUv,
            float(layerIndices.lodTextureSlice))).xyz;
#else
    const float3 lodMultiplier = TexLodMultiplier.Sample(
        SampLodMultiplier, input.lodMultiplierUv).xyz;
#endif
    diffuse = lerp(diffuse, lodMultiplier * landscapeLodDiffuse,
        blendFactor);

    const float2 landscapeLodNormalXY =
        (TexLandscapeLodNormal.Sample(
            SampLandscapeLodNormal,
            landscapeLodBase * 0.00035).xy * 2.0) - 1.0;
    const float landscapeLodNormalZ = sqrt(
        1.0 - min(dot(landscapeLodNormalXY, landscapeLodNormalXY), 1.0));
    const float3 landscapeLodNormal = float3(
        landscapeLodNormalXY, landscapeLodNormalZ);
    const float3 detailBitangentBase = normalize(
        cross(float3(1.0, 0.0, 0.0), detailNormal));
    const float3 detailTangent = normalize(
        cross(detailBitangentBase, detailNormal));
    const float3 detailBitangent = normalize(
        cross(detailNormal, detailTangent));
    const float3 transformedLandscapeLodNormal = float3(
        dot(detailTangent, landscapeLodNormal),
        dot(detailBitangent, landscapeLodNormal),
        dot(normalize(detailNormal), landscapeLodNormal));
    detailNormal = normalize(lerp(
        detailNormal, transformedLandscapeLodNormal, blendFactor));
    specular = lerp(specular, cb0[0].yx, blendFactor);
#endif

    diffuse *= input.vertexColor.xyz;
    const float3 sourceNormal = normalize(input.normal);
    const float3 tangentNormal = float3(
        detailNormal.xy,
        input.isFrontFace ? detailNormal.z : -detailNormal.z);
    float3 projectedNormal;
    projectedNormal.x = dot(normalize(input.tangent), tangentNormal);
    projectedNormal.y = dot(normalize(input.bitangent), tangentNormal);
    projectedNormal.z = min(dot(sourceNormal, tangentNormal), 0.0);
    projectedNormal = normalize(projectedNormal);
    const float normalPackScale = sqrt(
        (projectedNormal.z * -8.0) + 8.0);
    output.target1.xy = (projectedNormal.xy / normalPackScale) + 0.5;

    float4 layerProperties =
        max(cb2[4], 0.0) * input.layerWeights.x +
        max(cb2[5], 0.0) * input.layerWeights.y +
        max(cb2[6], 0.0) * input.layerWeights.z;
    layerProperties = layerProperties.zxyw +
        (max(cb2[7], 0.0).zxyw * input.layerWeights.w);

    float2 materialXY =
        ((cb2[2].xy - cb2[0].xy) * cb12[50].xx) + cb2[0].xy;
    materialXY *= cb2[0].xy;
    materialXY = (cb2[2].xy >= 0.0) ? materialXY : cb2[0].xy;
    const float2 propertyBlend =
        (layerProperties.zy == -1.0) ? 0.0 : cb12[50].xx;
    materialXY = lerp(materialXY, layerProperties.zy, propertyBlend);

    const float layerPropertyX = saturate(layerProperties.x);
    const float specularBlend =
        (specular.x * (1.0 - (cb12[50].x * layerPropertyX))) +
        (cb12[50].x * layerPropertyX);
    output.target3.x = materialXY.x * specular.y;
    output.target3.y = materialXY.y * specularBlend;
    output.target3.z = cb2[0].w * 0.01;
    output.target3.w = 1.0;

    const float depthSwitch = (cb2[8].w < 0.0) ? 0.0 : cb12[50].x;
    const float depthRange = cb2[8].w - cb2[8].z;
    const float depthValue = (cb2[8].y != 0.0) ?
        (depthSwitch * depthRange) + cb2[8].z :
        depthSwitch * cb2[8].w;
    output.target2.x =
        (cb12[50].x != 0.0 && cb2[3].x != 0.0) ? cb2[3].x : 0.0;
    output.target2.y = cb2[8].x * 0.003922;
    output.target2.z = sqrt(depthValue * 0.02);
    output.target2.w = saturate(cb2[8].x);

    const float fade = (layerProperties.w == -1.0) ?
        1.0 : saturate(1.0 - (cb12[50].x * layerProperties.w));
    output.target0.xyz = fade * diffuse;
    output.target0.w = cb2[0].z;
    output.target4.xyz = cb2[1].xyz;

    const uint matrixBase = input.eyeIndex * 4u;
    const float4 currentPosition = float4(input.currentPosition.xyz, 1.0);
    const float currentW = dot(
        cb12[matrixBase + 66u], currentPosition);
    const float2 currentNdc = float2(
        dot(cb12[matrixBase + 63u], currentPosition),
        dot(cb12[matrixBase + 64u], currentPosition)) / currentW;
    const float4 previousPosition = float4(
        input.previousPosition.xyz, 1.0);
    const float previousW = dot(
        cb12[matrixBase + 54u], previousPosition);
    const float2 previousNdc = float2(
        dot(cb12[matrixBase + 51u], previousPosition),
        dot(cb12[matrixBase + 52u], previousPosition)) / previousW;
    output.target5.xy =
        (currentNdc - previousNdc) * float2(-0.5, 0.5);
    return output;
}
#else
cbuffer MeshLandscapeLodGlobals : register(b0)
{
    float4 meshCb0[1];
};

cbuffer MeshPerMaterial : register(b2)
{
    float4 meshCb2[6];
};

cbuffer MeshPerGeometry : register(b12)
{
    float4 meshCb12[71];
};

Texture2D<float4> MeshDiffuse : register(t0);
Texture2D<float4> MeshNormal : register(t1);
Texture2D<float4> MeshSpecularHeight : register(t2);
Texture2D<float4> MeshLandscapeLodDiffuse : register(t13);
Texture2D<float4> MeshLandscapeLodNormal : register(t15);

SamplerState MeshDiffuseSampler : register(s0);
SamplerState MeshNormalSampler : register(s1);
SamplerState MeshSpecularSampler : register(s2);
SamplerState MeshLandscapeLodDiffuseSampler : register(s13);
SamplerState MeshLandscapeLodNormalSampler : register(s15);

// Solid-material height maps use a much narrower encoded alpha range than
// landscape height maps. Use the object POM traversal extent so brick and
// stone relief is not flattened into the broad material baseline.
static const float meshParallaxDepth = 0.1;
static const float meshGrazingClamp = 0.18;
static const float meshFadeStart = 2048.0;
static const float meshFadeEnd = 8192.0;
static const float meshHeightEpsilon = 4.0 / 255.0;
#if EFFECTS_10_5_PARALLAX_QUALITY == 0
static const float meshMinimumSteps = 8.0;
static const float meshMaximumSteps = 12.0;
#elif EFFECTS_10_5_PARALLAX_QUALITY == 2
static const float meshMinimumSteps = 16.0;
static const float meshMaximumSteps = 28.0;
#else
static const float meshMinimumSteps = 12.0;
static const float meshMaximumSteps = 20.0;
#endif

struct MeshPSInput
{
    float4 position : SV_POSITION;
    float3 tangent : TEXCOORD0;
    float3 bitangent : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float4 currentPosition : TEXCOORD3;
    float4 previousPosition : TEXCOORD4;
#if EFFECTS_10_5_MESH_VERTEX_COLOR
    float4 vertexColor : COLOR0;
#endif
    float2 landscapeLodCoordinates : TEXCOORD9;
    uint eyeIndex : EYEINDEX;
    bool isFrontFace : SV_IsFrontFace;
};

struct MeshPSOutput
{
    float4 target0 : SV_Target0;
    float2 target1 : SV_Target1;
    float4 target2 : SV_Target2;
    float4 target3 : SV_Target3;
    float3 target4 : SV_Target4;
    float2 target5 : SV_Target5;
};

float SampleMeshDepth(
    float2 uv,
    float2 gradientX,
    float2 gradientY)
{
    return MeshSpecularHeight.SampleGrad(
        MeshSpecularSampler,
        uv,
        gradientX,
        gradientY).a;
}

float MeshParallaxWarpingFlatten(
    MeshPSInput input,
    float3 viewDirection)
{
    const float3 vertexNormal = normalize(input.normal);
    const float3 normalDerivativeX = ddx(vertexNormal);
    const float3 normalDerivativeY = ddy(vertexNormal);
    const float3 positionDerivativeX = ddx(input.currentPosition.xyz);
    const float3 positionDerivativeY = ddy(input.currentPosition.xyz);
    const float fragmentScale = rcp(max(
        length(max(abs(positionDerivativeX), abs(positionDerivativeY))),
        1.0e-4));
    const float curvature = length(max(
        abs(normalDerivativeX),
        abs(normalDerivativeY))) * fragmentScale;
    const float3 flatNormal = normalize(-cross(
        positionDerivativeX,
        positionDerivativeY));
    const float normalSmoothness = saturate(
        1.0 - abs(dot(vertexNormal, flatNormal)));
    const float facing = saturate(abs(dot(vertexNormal, viewDirection)));
    const float grazing = 1.0 - facing;
    const float bend = saturate(normalSmoothness + curvature);
    const float silhouette = saturate(grazing - facing);
    return saturate(
        silhouette * bend * rcp(max(facing, 0.0625)));
}

float2 ApplyMeshComplexParallax(
    MeshPSInput input,
    float2 uv,
    float2 gradientX,
    float2 gradientY)
{
    const float terminalHeight = MeshSpecularHeight.SampleLevel(
        MeshSpecularSampler,
        uv,
        15.0).a;
    if (terminalHeight <= meshHeightEpsilon ||
        terminalHeight >= 1.0 - meshHeightEpsilon) {
        return uv;
    }

    const float distanceSquared = dot(
        input.currentPosition.xyz,
        input.currentPosition.xyz);
    if (distanceSquared >= meshFadeEnd * meshFadeEnd ||
        meshParallaxDepth <= 0.0) {
        return uv;
    }

    float fade = 1.0;
    if (distanceSquared > meshFadeStart * meshFadeStart) {
        const float distanceFromEye = sqrt(distanceSquared);
        fade = 1.0 - saturate(
            (distanceFromEye - meshFadeStart) /
            max(meshFadeEnd - meshFadeStart, 1.0));
    }
    if (fade <= 0.0) {
        return uv;
    }

    const float3 eyeRelativeViewPosition = float3(
        dot(meshCb12[0].xyz, input.currentPosition.xyz),
        dot(meshCb12[1].xyz, input.currentPosition.xyz),
        dot(meshCb12[2].xyz, input.currentPosition.xyz));
    const float3 viewDirection = normalize(-eyeRelativeViewPosition);
    const float3 tangentAxis = normalize(float3(
        input.tangent.x,
        input.bitangent.x,
        input.normal.x));
    const float3 bitangentAxis = normalize(float3(
        input.tangent.y,
        input.bitangent.y,
        input.normal.y));
    const float3 normalAxis = normalize(float3(
        input.tangent.z,
        input.bitangent.z,
        input.normal.z));
    float3 tangentView;
    tangentView.x = dot(viewDirection, tangentAxis);
    tangentView.y = dot(viewDirection, bitangentAxis);
    tangentView.z = dot(viewDirection, normalAxis);
    tangentView.z = input.isFrontFace ? tangentView.z : -tangentView.z;

    const float viewZ = max(abs(tangentView.z), meshGrazingClamp);
    const float grazing = 1.0 - saturate(viewZ);
    const float stepCount = round(lerp(
        max(meshMinimumSteps, 1.0),
        max(meshMaximumSteps, meshMinimumSteps),
        grazing));
    const float layerStep = 1.0 / stepCount;
    const float flatten = MeshParallaxWarpingFlatten(
        input,
        viewDirection);
    const float projectionDenominator =
        (viewZ * 0.7) + 0.3 + flatten;
    const float2 projectedView =
        tangentView.xy / projectionDenominator;
    const float scaledDepth = meshParallaxDepth * fade;
    const float2 rayStep =
        projectedView * (scaledDepth / stepCount);

    // Start on the half-depth plane so a nonzero texture baseline does not
    // become a constant UV slide across the wall. The FO4 solid-material
    // alpha is consumed as ray depth here; do not apply the landscape
    // elevation inversion a second time.
    float2 currentUv = uv + projectedView * (scaledDepth * 0.5);
    float currentLayer = 0.0;
    float sampledDepth = SampleMeshDepth(
        currentUv,
        gradientX,
        gradientY);
    float2 previousUv = currentUv + rayStep;
    float previousLayer = currentLayer - layerStep;
    float previousDepth = sampledDepth;
    bool marched = false;
    [loop]
    for (uint step = 0u;
         step < 32u && float(step) < stepCount &&
         currentLayer < sampledDepth;
         ++step) {
        previousUv = currentUv;
        previousLayer = currentLayer;
        previousDepth = sampledDepth;
        marched = true;
        currentUv -= rayStep;
        currentLayer += layerStep;
        sampledDepth = SampleMeshDepth(
            currentUv,
            gradientX,
            gradientY);
    }
    if (!marched) {
        return uv;
    }
    const float after = sampledDepth - currentLayer;
    const float before = previousDepth - previousLayer;
    const float crossingSpan = after - before;
    const float interpolation = saturate(
        after / ((abs(crossingSpan) > 1.0e-5) ?
            crossingSpan : -1.0e-5));
    return lerp(currentUv, previousUv, interpolation);
}

MeshPSOutput PSMain(MeshPSInput input)
{
    MeshPSOutput output;
    const float2 baseUv = float2(
        input.currentPosition.w,
        input.previousPosition.w);
    const float2 gradientX = ddx(baseUv);
    const float2 gradientY = ddy(baseUv);
    const float2 uv = ApplyMeshComplexParallax(
        input,
        baseUv,
        gradientX,
        gradientY);

    const float4 diffuseSample = MeshDiffuse.SampleGrad(
        MeshDiffuseSampler,
        uv,
        gradientX,
        gradientY);
    float alpha = diffuseSample.a;
#if EFFECTS_10_5_MESH_VERTEX_COLOR
    alpha *= input.vertexColor.a;
#endif
    clip(alpha - meshCb2[1].w);

    const float alphaFade = (meshCb2[4].w == -1.0) ?
        1.0 : (1.0 - (meshCb2[4].w * meshCb12[50].x));
    const float2 landscapeLodBase =
        input.landscapeLodCoordinates + meshCb0[0].zw;
    const float3 landscapeLodDiffuse =
        (MeshLandscapeLodDiffuse.Sample(
            MeshLandscapeLodDiffuseSampler,
            landscapeLodBase * 0.00025).xyz * 3.777778) - 2.006;
    float3 diffuse = diffuseSample.xyz * landscapeLodDiffuse;
#if EFFECTS_10_5_MESH_VERTEX_COLOR
    diffuse *= input.vertexColor.xyz;
#endif
    output.target0.xyz = alphaFade * diffuse;
    output.target0.w = meshCb2[0].z;

    const float2 landscapeLodNormalXY =
        (MeshLandscapeLodNormal.Sample(
            MeshLandscapeLodNormalSampler,
            landscapeLodBase * 0.00035).xy * 2.0) - 1.0;
    const float landscapeLodNormalZ = sqrt(
        1.0 - min(dot(
            landscapeLodNormalXY,
            landscapeLodNormalXY), 1.0));
    const float3 landscapeLodNormal = float3(
        landscapeLodNormalXY,
        landscapeLodNormalZ);

    const float2 normalXY =
        (MeshNormal.SampleGrad(
            MeshNormalSampler,
            uv,
            gradientX,
            gradientY).xy * 2.0) - 1.0;
    const float normalZ = sqrt(
        1.0 - min(dot(normalXY, normalXY), 1.0));
    const float3 detailNormal = float3(normalXY, normalZ);
    const float3 detailBitangentBase = normalize(
        cross(float3(1.0, 0.0, 0.0), detailNormal));
    const float3 detailTangent = normalize(
        cross(detailBitangentBase, detailNormal));
    const float3 detailBitangent = normalize(
        cross(detailNormal, detailTangent));
    const float detailNormalContribution = dot(
        normalize(detailNormal),
        landscapeLodNormal);
    const float3 tangentNormal = float3(
        dot(detailTangent, landscapeLodNormal),
        dot(detailBitangent, landscapeLodNormal),
        input.isFrontFace ?
            detailNormalContribution : -detailNormalContribution);

    const float3 sourceNormal = normalize(input.normal);
    float3 projectedNormal;
    projectedNormal.x = dot(normalize(input.tangent), tangentNormal);
    projectedNormal.y = dot(normalize(input.bitangent), tangentNormal);
    projectedNormal.z = min(dot(sourceNormal, tangentNormal), 0.0);
    projectedNormal = normalize(projectedNormal);
    const float normalPackScale = sqrt(
        (projectedNormal.z * -8.0) + 8.0);
    output.target1.xy =
        (projectedNormal.xy / normalPackScale) + 0.5;

    const float depthRange = meshCb2[5].w - meshCb2[5].z;
    const float depthSwitch = (meshCb2[5].w < 0.0) ?
        0.0 : meshCb12[50].x;
    const float depthValue = (meshCb2[5].y != 0.0) ?
        (depthSwitch * depthRange) + meshCb2[5].z :
        depthSwitch * meshCb2[5].w;
    output.target2.x =
        ((meshCb12[50].x != 0.0 && meshCb2[4].y != 0.0) ||
         meshCb2[4].x != 0.0) ? 1.0 : 0.0;
    output.target2.y = meshCb2[5].x * 0.003922;
    output.target2.z = sqrt(depthValue * 0.02);
    output.target2.w = saturate(meshCb2[5].x);

    const float4 specularMaterial = MeshSpecularHeight.SampleGrad(
        MeshSpecularSampler,
        uv,
        gradientX,
        gradientY);
    const float specularBlend =
        (specularMaterial.x *
            (1.0 - (meshCb12[50].x * meshCb2[4].z))) +
        (meshCb12[50].x * meshCb2[4].z);
    float2 materialXY =
        ((meshCb2[2].xy - meshCb2[0].xy) * meshCb12[50].xx) +
        meshCb2[0].xy;
    materialXY *= meshCb2[0].xy;
    materialXY = (meshCb2[2].xy >= 0.0) ?
        materialXY : meshCb2[0].xy;
    output.target3.x = materialXY.x * specularMaterial.y;
    output.target3.y = materialXY.y * specularBlend;
    output.target3.z = meshCb2[0].w * 0.01;
    output.target3.w = 1.0;
    output.target4.xyz = meshCb2[1].xyz;

    const uint matrixBase = input.eyeIndex * 4u;
    const float4 currentPosition = float4(
        input.currentPosition.xyz,
        1.0);
    const float currentW = dot(
        meshCb12[matrixBase + 66u],
        currentPosition);
    const float2 currentNdc = float2(
        dot(meshCb12[matrixBase + 63u], currentPosition),
        dot(meshCb12[matrixBase + 64u], currentPosition)) / currentW;
    const float4 previousPosition = float4(
        input.previousPosition.xyz,
        1.0);
    const float previousW = dot(
        meshCb12[matrixBase + 54u],
        previousPosition);
    const float2 previousNdc = float2(
        dot(meshCb12[matrixBase + 51u], previousPosition),
        dot(meshCb12[matrixBase + 52u], previousPosition)) / previousW;
    output.target5.xy =
        (currentNdc - previousNdc) * float2(-0.5, 0.5);
    return output;
}
#endif
