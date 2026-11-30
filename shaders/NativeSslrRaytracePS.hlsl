// FO4VR ImageSpace[129] / BSImagespaceShaderSSLRRaytracing replacement.
// March the reflected ray in one eye-local view space. Project each sample
// through the matching eye matrix and reject all cross-eye coordinates.

cbuffer SslrParameters : register(b0)
{
    float4 SslrParams;
};

cbuffer WorldHistoryParameters : register(b11)
{
    uint2 WorldSourceExtent;
    uint WorldTargetExtent;
    uint WorldHistoryAvailable;
    float WorldHistoryDecay;
    float WorldHistoryBlend;
    uint2 WorldReserved;
    float WorldTeleportDistance;
    float WorldLocalTranslationStart;
    float WorldLocalTranslationEnd;
    float WorldAngularFadeTexels;
    float WorldCurrentHitFullDistance;
    float WorldCurrentHitZeroDistance;
    float WorldCurrentHitMinimumConfidence;
    float WorldSourceBlendReserved;
};

cbuffer CameraParameters : register(b12)
{
    float4 CameraData[85];
};

Texture2D<float> DepthTexture : register(t0);
Texture2D<float2> DirectionTexture : register(t1);
Texture2D<float> ViewDepthTexture : register(t2);
Texture2D<float4> SceneColorTexture : register(t3);
TextureCube<float4> WorldRadianceTexture : register(t4);
TextureCube<float> WorldValidityTexture : register(t5);
TextureCube<float4> WorldGeometryTexture : register(t6);
SamplerState SceneColorSampler : register(s3);
SamplerState WorldRadianceSampler : register(s4);
SamplerState WorldGeometrySampler : register(s5);

struct PixelInput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

float4 multiplyRows(uint firstRow, float4 value)
{
    return float4(
        dot(CameraData[firstRow + 0u], value),
        dot(CameraData[firstRow + 1u], value),
        dot(CameraData[firstRow + 2u], value),
        dot(CameraData[firstRow + 3u], value));
}

float3 transformRows(uint firstRow, float3 value)
{
    return float3(
        dot(CameraData[firstRow + 0u].xyz, value),
        dot(CameraData[firstRow + 1u].xyz, value),
        dot(CameraData[firstRow + 2u].xyz, value));
}

float3 decodeDirection(float2 encoded)
{
    float3 direction = float3(
        encoded,
        1.0f - abs(encoded.x) - abs(encoded.y));
    if (direction.z < 0.0f) {
        const float2 signs = float2(
            direction.x >= 0.0f ? 1.0f : -1.0f,
            direction.y >= 0.0f ? 1.0f : -1.0f);
        direction.xy = (1.0f - abs(direction.yx)) * signs;
    }
    return normalize(direction);
}

float3 cameraPositionAdjust(bool rightEye)
{
    float3 adjustment = CameraData[80u + (rightEye ? 1u : 0u)].xyz;
    if (!all(isfinite(adjustment)) ||
        any(abs(adjustment) >= 8000000.0f)) {
        adjustment = 0.0f;
    }
    return adjustment;
}

bool persistentMidpointOrigin(out float3 origin)
{
    const float3 leftOrigin =
        CameraData[59u].xyz + cameraPositionAdjust(false);
    const float3 rightOrigin =
        CameraData[60u].xyz + cameraPositionAdjust(true);
    origin = (leftOrigin + rightOrigin) * 0.5f;
    return all(isfinite(origin)) && all(abs(origin) < 8000000.0f);
}

bool receiverWorldPosition(
    float3 receiverView,
    bool rightEye,
    out float3 receiverWorld)
{
    const float3 leftOrigin = CameraData[59u].xyz;
    const float3 rightOrigin = CameraData[60u].xyz;
    const float3 midpointOrigin = (leftOrigin + rightOrigin) * 0.5f;
    const float3 eyeOrigin = rightEye ? rightOrigin : leftOrigin;
    if (!all(isfinite(midpointOrigin)) || !all(isfinite(eyeOrigin))) {
        receiverWorld = 0.0f;
        return false;
    }

    const float3 eyeToMidpointWorld = eyeOrigin - midpointOrigin;
    const float3 eyeToMidpointView = transformRows(
        0u,
        eyeToMidpointWorld);
    const float3 midpointRelativeWorld = transformRows(
        20u,
        receiverView + eyeToMidpointView);
    receiverWorld = midpointOrigin + midpointRelativeWorld +
        cameraPositionAdjust(rightEye);
    return all(isfinite(receiverWorld)) &&
        all(abs(receiverWorld) < 8000000.0f);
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
    if (!isfinite(displacement) ||
        displacement >= WorldTeleportDistance) {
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
    const float texelAngle =
        2.0f / max((float)WorldTargetExtent, 1.0f);
    const float angularConfidence = 1.0f - saturate(
        (directionError - texelAngle * 0.5f) /
        max(texelAngle * WorldAngularFadeTexels, 1.0e-5f));
    const float relativeTranslation =
        displacement / max(geometry.w, 1.0f);
    const float translationConfidence = 1.0f - saturate(
        (relativeTranslation - WorldLocalTranslationStart) /
        max(
            WorldLocalTranslationEnd - WorldLocalTranslationStart,
            1.0e-5f));
    return angularConfidence * translationConfidence;
}

float3 correctHistoryDirection(
    float3 worldDirection,
    float3 receiverWorld,
    bool receiverValid)
{
    if (!receiverValid) {
        return worldDirection;
    }
    const float4 hit = WorldGeometryTexture.SampleLevel(
        WorldGeometrySampler,
        worldDirection,
        0.0f);
    if (!all(isfinite(hit)) || hit.w <= 16.5f) {
        return worldDirection;
    }
    const float3 captureOrigin = hit.xyz - worldDirection * hit.w;
    const float3 probeToReceiver = receiverWorld - captureOrigin;
    const float receiverDistanceSquared = dot(
        probeToReceiver,
        probeToReceiver);
    const float projection = dot(probeToReceiver, worldDirection);
    const float discriminant = projection * projection -
        (receiverDistanceSquared - hit.w * hit.w);
    if (!all(isfinite(captureOrigin)) ||
        receiverDistanceSquared >= hit.w * hit.w ||
        discriminant <= 1.0e-4f) {
        return worldDirection;
    }
    const float travel = -projection + sqrt(discriminant);
    const float3 corrected = normalize(
        probeToReceiver + worldDirection * travel);
    return all(isfinite(corrected)) ? corrected : worldDirection;
}

float3 loadWorldRadiance(
    float3 reflectedWorldDirection,
    float3 receiverView,
    bool rightEye,
    out float validity)
{
    const float3 worldDirection = normalize(reflectedWorldDirection);
    if (!all(isfinite(worldDirection))) {
        validity = 0.0f;
        return 0.0f;
    }
    float3 receiverWorld;
    const bool receiverValid = receiverWorldPosition(
        receiverView,
        rightEye,
        receiverWorld);
    const float3 correctedDirection = correctHistoryDirection(
        worldDirection,
        receiverWorld,
        receiverValid);
    const float storedValidity = saturate(WorldValidityTexture.SampleLevel(
        WorldRadianceSampler,
        correctedDirection,
        0.0f));
    const float4 geometry = WorldGeometryTexture.SampleLevel(
        WorldGeometrySampler,
        correctedDirection,
        0.0f);
    float3 currentOrigin;
    const bool currentOriginValid = persistentMidpointOrigin(currentOrigin);
    validity = currentOriginValid ?
        storedValidity * geometryHistoryConfidence(
            geometry,
            correctedDirection,
            currentOrigin) : 0.0f;
    const float3 premultiplied = max(
        WorldRadianceTexture.SampleLevel(
            WorldRadianceSampler,
            correctedDirection,
            0.0f).rgb,
        0.0f);
    return storedValidity > 1.0e-4f ?
        premultiplied / storedValidity : 0.0f;
}

bool loadPrepassData(
    float2 rasterPosition,
    out float2 encodedDirection,
    out float sourceViewDepth)
{
    uint directionWidth;
    uint directionHeight;
    uint depthWidth;
    uint depthHeight;
    DirectionTexture.GetDimensions(directionWidth, directionHeight);
    ViewDepthTexture.GetDimensions(depthWidth, depthHeight);
    if (directionWidth == 0u || directionHeight == 0u ||
        directionWidth != depthWidth || directionHeight != depthHeight) {
        encodedDirection = 0.0f;
        sourceViewDepth = 0.0f;
        return false;
    }
    const uint2 maximumPixel = uint2(
        directionWidth - 1u,
        directionHeight - 1u);
    const uint2 pixel = min(
        (uint2)max(rasterPosition, 0.0f),
        maximumPixel);
    encodedDirection = DirectionTexture.Load(int3(pixel, 0));
    sourceViewDepth = ViewDepthTexture.Load(int3(pixel, 0));
    return true;
}

float loadViewDepth(float2 uv)
{
    uint width;
    uint height;
    DepthTexture.GetDimensions(width, height);
    const uint2 maximumPixel = uint2(width - 1u, height - 1u);
    const uint2 pixel = min(
        (uint2)(saturate(uv) * float2(width, height)),
        maximumPixel);
    return DepthTexture.Load(int3(pixel, 0));
}

float2 eyeLocalUv(float2 packedUv, bool rightEye)
{
    return float2(
        (packedUv.x - (rightEye ? 0.5f : 0.0f)) * 2.0f,
        packedUv.y);
}

float2 packedUv(float2 localUv, bool rightEye)
{
    return float2(
        localUv.x * 0.5f + (rightEye ? 0.5f : 0.0f),
        localUv.y);
}

bool reconstructLinearPosition(
    float2 uv,
    float viewDepth,
    bool rightEye,
    out float3 position)
{
    if (!isfinite(viewDepth) || viewDepth <= 1.0e-5f) {
        position = 0.0f;
        return false;
    }
    const float2 localUv = eyeLocalUv(uv, rightEye);
    const float4 clipPosition = float4(
        localUv.x * 2.0f - 1.0f,
        (1.0f - localUv.y) * 2.0f - 1.0f,
        0.5f,
        1.0f);
    const uint eyeOffset = rightEye ? 4u : 0u;
    const float4 homogeneous = multiplyRows(
        eyeOffset + 32u,
        clipPosition);
    if (!all(isfinite(homogeneous)) || abs(homogeneous.w) <= 1.0e-6f) {
        position = 0.0f;
        return false;
    }
    const float3 eyeRay = homogeneous.xyz / homogeneous.w;
    if (!all(isfinite(eyeRay)) || abs(eyeRay.z) <= 1.0e-6f) {
        position = 0.0f;
        return false;
    }
    position = eyeRay * (viewDepth / eyeRay.z);
    return all(isfinite(position));
}

bool projectPosition(
    float3 position,
    bool rightEye,
    out float2 uv)
{
    const uint eyeOffset = rightEye ? 4u : 0u;
    const float4 clipPosition = multiplyRows(
        eyeOffset + 4u,
        float4(position, 1.0f));
    if (!all(isfinite(clipPosition)) || clipPosition.w <= 1.0e-6f) {
        uv = 0.0f;
        return false;
    }
    const float2 localUv = float2(
        clipPosition.x / clipPosition.w * 0.5f + 0.5f,
        clipPosition.y / clipPosition.w * -0.5f + 0.5f);
    if (!all(isfinite(localUv)) ||
        any(localUv <= 0.0f) || any(localUv >= 1.0f)) {
        uv = 0.0f;
        return false;
    }
    uv = packedUv(localUv, rightEye);
    return rightEye ? uv.x > 0.5f : uv.x < 0.5f;
}

float viewDepthGap(
    float3 rayPosition,
    float2 uv,
    bool rightEye,
    out float3 scenePosition)
{
    const float sceneViewDepth = loadViewDepth(uv);
    if (!isfinite(sceneViewDepth) ||
        !reconstructLinearPosition(
            uv,
            sceneViewDepth,
            rightEye,
            scenePosition)) {
        scenePosition = 0.0f;
        return -1.0e20f;
    }
    return rayPosition.z - scenePosition.z;
}

float4 main(PixelInput input) : SV_TARGET
{
    float2 encodedDirection;
    float sourceViewDepth;
    if (!loadPrepassData(
            input.position.xy,
            encodedDirection,
            sourceViewDepth) ||
        !isfinite(sourceViewDepth) || abs(sourceViewDepth) <= 1.0e-5f) {
        return 0.0f;
    }

    const bool rightEye = input.uv.x >= 0.5f;
    const float3 reflectedWorld = decodeDirection(encodedDirection);
    const float3 reflected = normalize(transformRows(
        0u,
        reflectedWorld));
    float3 receiver;
    if (!all(isfinite(reflectedWorld)) ||
        !all(isfinite(reflected)) ||
        !reconstructLinearPosition(
            input.uv,
            sourceViewDepth,
            rightEye,
            receiver)) {
        return 0.0f;
    }

    static const uint maximumSteps = 32u;
    static const uint refinementSteps = 5u;
    static const float minimumTravel = 2.0f;
    static const float maximumTravel = 1000.0f;
    float previousTravel = minimumTravel;
    float previousGap = 0.0f;
    bool previousValid = false;

    [loop]
    for (uint step = 0u; step < maximumSteps; ++step) {
        const float normalizedStep = (float)(step + 1u) /
            (float)maximumSteps;
        const float travel = lerp(
            minimumTravel,
            maximumTravel,
            normalizedStep * normalizedStep);
        const float3 rayPosition = receiver + reflected * travel;
        float2 rayUv;
        if (!projectPosition(rayPosition, rightEye, rayUv)) {
            break;
        }

        float3 scenePosition;
        const float gap = viewDepthGap(
            rayPosition,
            rayUv,
            rightEye,
            scenePosition);
        if (gap <= -1.0e19f) {
            previousValid = false;
            continue;
        }

        if (previousValid && previousGap < 0.0f && gap >= 0.0f) {
            float lower = previousTravel;
            float upper = travel;
            float2 hitUv = rayUv;
            float3 hitScene = scenePosition;
            [loop]
            for (uint refine = 0u; refine < refinementSteps; ++refine) {
                const float candidateTravel = (lower + upper) * 0.5f;
                const float3 candidateRay =
                    receiver + reflected * candidateTravel;
                float2 candidateUv;
                if (!projectPosition(candidateRay, rightEye, candidateUv)) {
                    lower = candidateTravel;
                    continue;
                }
                float3 candidateScene;
                const float candidateGap = viewDepthGap(
                    candidateRay,
                    candidateUv,
                    rightEye,
                    candidateScene);
                if (candidateGap >= 0.0f) {
                    upper = candidateTravel;
                    hitUv = candidateUv;
                    hitScene = candidateScene;
                } else {
                    lower = candidateTravel;
                }
            }

            const float hitTravel = dot(hitScene - receiver, reflected);
            const float3 closestPoint =
                receiver + reflected * max(hitTravel, 0.0f);
            const float separation = length(hitScene - closestPoint);
            const float thickness = 1.0f + max(hitTravel, 0.0f) * 0.01f;
            if (hitTravel > minimumTravel && separation <= thickness) {
                const float2 localHit = eyeLocalUv(hitUv, rightEye);
                const float edge = min(
                    min(localHit.x, 1.0f - localHit.x),
                    min(localHit.y, 1.0f - localHit.y));
                const float edgeFade = saturate(edge / 0.05f);
                const float travelFade =
                    1.0f - saturate(upper / maximumTravel);
                uint width;
                uint height;
                DepthTexture.GetDimensions(width, height);
                const float selfFade = saturate(
                    length((hitUv - input.uv) * float2(width, height)) /
                    4.0f);
                const float separationFade =
                    1.0f - saturate(separation / thickness);
                const float confidence =
                    edgeFade * travelFade * selfFade * separationFade;
                const float3 color = SceneColorTexture.SampleLevel(
                    SceneColorSampler,
                    hitUv,
                    0.0f).rgb;
                if (confidence >= 1.0f - 1.0e-5f) {
                    return float4(max(color, 0.0f), confidence);
                }
                float worldValidity;
                const float3 worldRadiance = loadWorldRadiance(
                    reflectedWorld,
                    receiver,
                    rightEye,
                    worldValidity);
                if (worldValidity > 0.05f) {
                    // A visible, geometrically qualified hit is authoritative
                    // at any distance. The world cache owns misses and weak
                    // hits, not an arbitrary distance from the receiver.
                    const float confidenceOwnership = saturate(
                        (confidence - WorldCurrentHitMinimumConfidence) /
                        max(
                            1.0f - WorldCurrentHitMinimumConfidence,
                            1.0e-5f));
                    const float currentOwnership = confidenceOwnership;
                    const float3 selectedRadiance = lerp(
                        worldRadiance,
                        max(color, 0.0f),
                        currentOwnership);
                    const float selectedValidity = max(
                        worldValidity,
                        confidence * currentOwnership);
                    return float4(
                        selectedRadiance,
                        selectedValidity);
                }
                return float4(max(color, 0.0f), confidence);
            }
        }

        previousTravel = travel;
        previousGap = gap;
        previousValid = true;
    }
    float worldValidity;
    const float3 worldRadiance = loadWorldRadiance(
        reflectedWorld,
        receiver,
        rightEye,
        worldValidity);
    return float4(worldRadiance, worldValidity);
}
