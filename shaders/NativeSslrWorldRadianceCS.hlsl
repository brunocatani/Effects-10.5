// Standalone GPFIX world-direction radiance history for FO4VR SSLR.
// Project both packed eyes into one shared cube and retain directions that
// leave the current stereo frusta. Radiance is stored premultiplied by
// directional validity so cube filtering cannot amplify sparse samples.

Texture2D<float3> SourceRadiance : register(t0);
Texture2D<float> SourceViewDepth : register(t1);
TextureCube<float4> PreviousRadiance : register(t2);
TextureCube<float> PreviousValidity : register(t3);
TextureCube<float4> PreviousGeometry : register(t4);
RWTexture2DArray<float4> OutputRadiance : register(u0);
RWTexture2DArray<float> OutputValidity : register(u1);
RWTexture2DArray<float4> OutputGeometry : register(u2);
SamplerState LinearClampSampler : register(s0);
SamplerState PointClampSampler : register(s1);

cbuffer WorldRadianceConstants : register(b11)
{
    uint2 SourceExtent;
    uint TargetExtent;
    uint HistoryAvailable;
    float HistoryDecay;
    float HistoryBlend;
    uint2 Reserved;
    float TeleportDistance;
    float LocalTranslationStart;
    float LocalTranslationEnd;
    float AngularFadeTexels;
    float CurrentHitFullDistance;
    float CurrentHitZeroDistance;
    float CurrentHitMinimumConfidence;
    float SourceBlendReserved;
};

cbuffer Fo4VrSceneConstants : register(b12)
{
    float4 Scene[85];
};

float3 cubeDirection(uint face, float2 coordinate)
{
    // D3D TextureCube addressing uses -Y as increasing face V on the
    // four lateral faces. The +/-Y faces use +Z/-Z respectively for V.
    // This is the exact inverse of the direction-to-face sampler mapping.
    float3 direction;
    switch (face) {
    case 0u:
        direction = float3(1.0f, -coordinate.y, -coordinate.x);
        break;
    case 1u:
        direction = float3(-1.0f, -coordinate.y, coordinate.x);
        break;
    case 2u:
        direction = float3(coordinate.x, 1.0f, coordinate.y);
        break;
    case 3u:
        direction = float3(coordinate.x, -1.0f, -coordinate.y);
        break;
    case 4u:
        direction = float3(coordinate.x, -coordinate.y, 1.0f);
        break;
    default:
        direction = float3(-coordinate.x, -coordinate.y, -1.0f);
        break;
    }
    return normalize(direction);
}

float3 cameraPositionAdjust(uint eye)
{
    float3 adjustment = Scene[80u + eye].xyz;
    if (!all(isfinite(adjustment)) ||
        any(abs(adjustment) >= 8000000.0f)) {
        adjustment = 0.0f;
    }
    return adjustment;
}

bool persistentEyeOrigin(uint eye, out float3 origin)
{
    origin = Scene[59u + eye].xyz + cameraPositionAdjust(eye);
    return all(isfinite(origin)) && all(abs(origin) < 8000000.0f);
}

bool persistentMidpointOrigin(out float3 origin)
{
    float3 leftOrigin;
    float3 rightOrigin;
    const bool leftValid = persistentEyeOrigin(0u, leftOrigin);
    const bool rightValid = persistentEyeOrigin(1u, rightOrigin);
    origin = (leftOrigin + rightOrigin) * 0.5f;
    return leftValid && rightValid && all(isfinite(origin));
}

bool projectEye(
    float3 worldDirection,
    uint eye,
    out float2 localUv,
    out float edgeWeight)
{
    const float3 viewDirection = float3(
        dot(Scene[0u].xyz, worldDirection),
        dot(Scene[1u].xyz, worldDirection),
        dot(Scene[2u].xyz, worldDirection));
    const float4 viewVector = float4(viewDirection, 0.0f);
    const uint projectionBase = 4u + eye * 4u;
    const float4 clipDirection = float4(
        dot(Scene[projectionBase + 0u], viewVector),
        dot(Scene[projectionBase + 1u], viewVector),
        dot(Scene[projectionBase + 2u], viewVector),
        dot(Scene[projectionBase + 3u], viewVector));
    if (!all(isfinite(clipDirection)) || clipDirection.w <= 1.0e-5f) {
        localUv = 0.0f;
        edgeWeight = 0.0f;
        return false;
    }
    const float2 ndc = clipDirection.xy / clipDirection.w;
    const float2 edge = 1.0f - abs(ndc);
    if (min(edge.x, edge.y) <= 0.0f) {
        localUv = 0.0f;
        edgeWeight = 0.0f;
        return false;
    }
    localUv = ndc * float2(0.5f, -0.5f) + 0.5f;
    edgeWeight = saturate(min(edge.x, edge.y) * 8.0f);
    edgeWeight *= edgeWeight;
    return true;
}

bool sampleEye(
    float3 worldDirection,
    uint eye,
    out float3 radiance,
    out float4 geometry,
    out float weight)
{
    float2 localUv;
    if (!projectEye(worldDirection, eye, localUv, weight)) {
        radiance = 0.0f;
        geometry = 0.0f;
        return false;
    }
    const float2 halfTexel = 0.5f / float2(SourceExtent);
    float2 packedUv = float2(
        (localUv.x + (float)eye) * 0.5f,
        localUv.y);
    const float eyeMinimum = (float)eye * 0.5f + halfTexel.x;
    const float eyeMaximum = ((float)eye + 1.0f) * 0.5f - halfTexel.x;
    packedUv.x = clamp(packedUv.x, eyeMinimum, eyeMaximum);
    packedUv.y = clamp(packedUv.y, halfTexel.y, 1.0f - halfTexel.y);

    const float viewDepth = SourceViewDepth.SampleLevel(
        LinearClampSampler,
        packedUv,
        0.0f);
    radiance = SourceRadiance.SampleLevel(
        LinearClampSampler,
        packedUv,
        0.0f);
    const bool validDepth = isfinite(viewDepth) && viewDepth >= 0.0f;
    const bool validRadiance = all(isfinite(radiance)) &&
        all(radiance >= 0.0f) && all(radiance < 65504.0f);
    if (!validDepth || !validRadiance) {
        radiance = 0.0f;
        geometry = 0.0f;
        weight = 0.0f;
        return false;
    }

    float3 eyeOrigin;
    float3 sharedOrigin;
    if (!persistentEyeOrigin(eye, eyeOrigin) ||
        !persistentMidpointOrigin(sharedOrigin)) {
        radiance = 0.0f;
        geometry = 0.0f;
        weight = 0.0f;
        return false;
    }
    if (viewDepth <= 1.0e-5f) {
        geometry = float4(sharedOrigin, -1.0f);
        return true;
    }

    const float4 clipPosition = float4(
        localUv.x * 2.0f - 1.0f,
        (1.0f - localUv.y) * 2.0f - 1.0f,
        0.5f,
        1.0f);
    const uint inverseProjectionBase = 32u + eye * 4u;
    const float4 eyeRayH = float4(
        dot(Scene[inverseProjectionBase + 0u], clipPosition),
        dot(Scene[inverseProjectionBase + 1u], clipPosition),
        dot(Scene[inverseProjectionBase + 2u], clipPosition),
        dot(Scene[inverseProjectionBase + 3u], clipPosition));
    if (!all(isfinite(eyeRayH)) || abs(eyeRayH.w) <= 1.0e-6f) {
        radiance = 0.0f;
        geometry = 0.0f;
        weight = 0.0f;
        return false;
    }
    const float3 eyeRay = eyeRayH.xyz / eyeRayH.w;
    if (!all(isfinite(eyeRay)) || abs(eyeRay.z) <= 1.0e-6f) {
        radiance = 0.0f;
        geometry = 0.0f;
        weight = 0.0f;
        return false;
    }
    const float distance = length(eyeRay * (viewDepth / eyeRay.z));
    const float3 worldPosition = eyeOrigin + worldDirection * distance;
    if (!isfinite(distance) || distance <= 1.0e-4f ||
        !all(isfinite(worldPosition))) {
        radiance = 0.0f;
        geometry = 0.0f;
        weight = 0.0f;
        return false;
    }
    geometry = float4(worldPosition, distance);
    return true;
}

float geometryHistoryConfidence(
    float4 geometry,
    float3 worldDirection,
    float3 currentOrigin)
{
    if (!all(isfinite(geometry)) || !all(isfinite(currentOrigin)) ||
        geometry.w == 0.0f) {
        return 0.0f;
    }

    const bool localSample = geometry.w > 0.0f;
    const float3 captureOrigin = localSample ?
        geometry.xyz - worldDirection * geometry.w : geometry.xyz;
    const float displacement = length(currentOrigin - captureOrigin);
    if (!isfinite(displacement) || displacement >= TeleportDistance) {
        return 0.0f;
    }
    if (!localSample) {
        return 1.0f;
    }

    const float3 toPosition = geometry.xyz - currentOrigin;
    const float currentDistance = length(toPosition);
    if (!isfinite(currentDistance) || currentDistance <= 1.0e-4f) {
        return 0.0f;
    }
    const float directionError = length(cross(
        toPosition / currentDistance,
        worldDirection));
    const float texelAngle = 2.0f / max((float)TargetExtent, 1.0f);
    const float angularConfidence = 1.0f - saturate(
        (directionError - texelAngle * 0.5f) /
        max(texelAngle * AngularFadeTexels, 1.0e-5f));
    const float relativeTranslation =
        displacement / max(geometry.w, 1.0f);
    const float translationConfidence = 1.0f - saturate(
        (relativeTranslation - LocalTranslationStart) /
        max(LocalTranslationEnd - LocalTranslationStart, 1.0e-5f));
    return angularConfidence * translationConfidence;
}

[numthreads(8, 8, 1)]
void main(uint3 dispatchId : SV_DispatchThreadID)
{
    if (dispatchId.x >= TargetExtent ||
        dispatchId.y >= TargetExtent || dispatchId.z >= 6u) {
        return;
    }

    const float2 coordinate =
        ((float2(dispatchId.xy) + 0.5f) / (float)TargetExtent) * 2.0f -
        1.0f;
    const float3 worldDirection = cubeDirection(dispatchId.z, coordinate);

    float3 accumulated = 0.0f;
    float totalWeight = 0.0f;
    float3 accumulatedLocalPosition = 0.0f;
    float accumulatedLocalDistance = 0.0f;
    float localWeight = 0.0f;
    float3 accumulatedDistantOrigin = 0.0f;
    float distantWeight = 0.0f;
    [unroll]
    for (uint eye = 0u; eye < 2u; ++eye) {
        float3 eyeRadiance;
        float4 eyeGeometry;
        float eyeWeight;
        if (sampleEye(
                worldDirection,
                eye,
                eyeRadiance,
                eyeGeometry,
                eyeWeight)) {
            accumulated += eyeRadiance * eyeWeight;
            totalWeight += eyeWeight;
            if (eyeGeometry.w > 0.0f) {
                accumulatedLocalPosition += eyeGeometry.xyz * eyeWeight;
                accumulatedLocalDistance += eyeGeometry.w * eyeWeight;
                localWeight += eyeWeight;
            } else {
                accumulatedDistantOrigin += eyeGeometry.xyz * eyeWeight;
                distantWeight += eyeWeight;
            }
        }
    }

    const float currentValidity = saturate(totalWeight);
    const float3 currentRadiance = totalWeight > 0.0f ?
        accumulated / totalWeight : 0.0f;
    const float4 currentGeometry =
        localWeight > 0.0f && localWeight >= distantWeight ?
        float4(
            accumulatedLocalPosition / localWeight,
            accumulatedLocalDistance / localWeight) :
        (distantWeight > 0.0f ?
            float4(accumulatedDistantOrigin / distantWeight, -1.0f) :
            0.0f);
    const float sampledPreviousValidity = HistoryAvailable != 0u ?
        saturate(PreviousValidity.SampleLevel(
            LinearClampSampler,
            worldDirection,
            0.0f)) : 0.0f;
    const float4 previousGeometry = HistoryAvailable != 0u ?
        PreviousGeometry.SampleLevel(
            PointClampSampler,
            worldDirection,
            0.0f) : 0.0f;
    float3 currentOrigin;
    const bool currentOriginValid = persistentMidpointOrigin(currentOrigin);
    const float geometryConfidence =
        HistoryAvailable != 0u && currentOriginValid ?
        geometryHistoryConfidence(
            previousGeometry,
            worldDirection,
            currentOrigin) : 0.0f;
    const float previousValidity =
        sampledPreviousValidity * geometryConfidence;
    const float retainedValidity = previousValidity *
        saturate(HistoryDecay);
    const float3 retainedRadiance = retainedValidity > 0.0f ?
        max(0.0f, PreviousRadiance.SampleLevel(
            LinearClampSampler,
            worldDirection,
            0.0f).rgb) /
            max(sampledPreviousValidity, 1.0e-4f) : 0.0f;
    const float combinedValidity = saturate(
        currentValidity + retainedValidity * (1.0f - currentValidity));
    const float historyWeight = retainedValidity *
        (currentValidity > 0.0f ? saturate(HistoryBlend) : 1.0f);
    const float currentWeight = currentValidity *
        (historyWeight > 0.0f ? 1.0f - saturate(HistoryBlend) : 1.0f);
    const float totalBlendWeight = currentWeight + historyWeight;
    const float3 blendedRadiance = totalBlendWeight > 0.0f ?
        (currentRadiance * currentWeight +
            retainedRadiance * historyWeight) / totalBlendWeight : 0.0f;

    OutputRadiance[dispatchId] = float4(
        max(0.0f, blendedRadiance) * combinedValidity,
        combinedValidity);
    OutputValidity[dispatchId] = combinedValidity;
    const bool publishCurrentGeometry = currentValidity > 0.0f &&
        (sampledPreviousValidity <= 0.0f || currentValidity >= 0.5f);
    OutputGeometry[dispatchId] = publishCurrentGeometry ?
        currentGeometry : previousGeometry;
}
