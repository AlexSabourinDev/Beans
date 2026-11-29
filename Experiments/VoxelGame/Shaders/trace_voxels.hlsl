#include <ib_math.hsh>
#include <ib_encodings.hsh>
#include "debug_geometry.hsh"
#include "shared_types.hsh.h"

// https://www.researchgate.net/publication/233899848_Efficient_implementation_of_the_3D-DDA_ray_traversal_algorithm_on_GPU_and_its_application_in_radiation_dose_calculation
float dda(float3 rayDir, float3 invRayDir, inout float3 voxel, inout float3 rayTracking)
{
    float minDist = min(min(rayTracking.x, rayTracking.y), rayTracking.z);

    if(rayTracking.x == minDist)
    {
        rayTracking.x += abs(invRayDir.x);
        voxel.x += rayDir.x > 0.0 ? 1.0 : -1.0;
    }
    else if(rayTracking.y == minDist)
    {
        rayTracking.y += abs(invRayDir.y);
        voxel.y += rayDir.y > 0.0 ? 1.0 : -1.0;
    }
    else if (rayTracking.z == minDist)
    {
        rayTracking.z += abs(invRayDir.z);
        voxel.z += rayDir.z > 0.0 ? 1.0 : -1.0;
    }

    return minDist;
}


[[vk::binding(0)]] RWTexture2D<float4> Output;
[[vk::binding(1)]] ConstantBuffer<VoxelTraceConstants> Constants;
[[vk::binding(2)]] StructuredBuffer<uint> VoxelPageBitmasks;
[[vk::binding(3)]] StructuredBuffer<uint> VoxelPageBricks;
[[vk::binding(4)]] StructuredBuffer<uint> VoxelBrickBitmasks;

struct TraceHit
{
    float3 ID;
    float HitT;
};

struct BrickCheck
{
    bool isValid(uint3 brickId)
    {
        uint brickIndex = packZCurve3D_256(brickId);
        uint arrIndex = (brickIndex >> 5u) + PageOffset;
        uint bitIndex = brickIndex & 31u;
        return (VoxelPageBitmasks[arrIndex] & (1u << bitIndex)) != 0;
    }

    uint PageOffset;
};


struct VoxelCheck
{
    bool isValid(uint3 voxelId)
    {
        uint voxelIndex = packZCurve3D_16(voxelId);
        uint arrIndex = (voxelIndex >> 5u) + BrickOffset;
        uint bitIndex = voxelIndex & 31u;
        uint bitMask = VoxelBrickBitmasks[arrIndex];
        return (bitMask & (1u << bitIndex)) != 0;
    }

    uint BrickOffset;
};

struct DDAState
{
    float3 VoxelID;
    float3 RayTracking;
};

DDAState initDDA(float3 origin,
                 float3 viewDir,
                 float voxelWidth,
                 float volumeWidth,
                 float3 volumeOrigin)
{
    // Traversal is much simpler in unit space where one voxel is one unit wide.
    float3 rescaledOrigin = (origin - volumeOrigin) / voxelWidth;

    float3 voxelEdge = select(viewDir > 0.0f, 1.0f, 0.0f);
    float3 distanceToEdge = voxelEdge - frac(rescaledOrigin);
    float3 rayTracking = select(viewDir == 0.0f, FltMax, distanceToEdge / viewDir);
    float3 localVoxel = floor(rescaledOrigin);

    DDAState state;
    state.VoxelID = localVoxel;
    state.RayTracking = rayTracking;
    return state;
}

template<typename VoxelCheck>
TraceHit traceVolume(inout DDAState state,
    float3 viewDir,
    float voxelWidth,
    float volumeWidth,
    VoxelCheck check)
{
    TraceHit hit = (TraceHit)0;
    hit.HitT = -1.0f;

    while (true)
    {
        float rayT = dda(viewDir, 1.0f / viewDir, state.VoxelID, state.RayTracking);

        bool3 traceBoundary = select(viewDir > 0.0f, state.VoxelID >= volumeWidth, state.VoxelID < 0.0f);
        if (any(traceBoundary))
        {
            break;
        }

        if (all(state.VoxelID >= 0.0f) && all(state.VoxelID < volumeWidth))
        {
            uint3 intVoxelId = (uint3)state.VoxelID;
            bool hitVoxel = check.isValid(intVoxelId);
            if (hitVoxel)
            {
                hit.ID = state.VoxelID;
                // Make sure to rescale our hit to world scale
                hit.HitT = rayT * voxelWidth;
                break;
            }
        }
    }

    return hit;
}

[numthreads(8, 8, 1)]
void CS(uint2 dispatchThreadID : SV_DispatchThreadID)
{
    float2 uv = ((float2)dispatchThreadID + 0.5f) * Constants.InvOutputDimensions;
    if (any(uv >= 1.0f))
    {
        return;
    }

    // TODO: Why does setting depth to anything less than 1 break our inverse projection?
    float3 farPosView = invProjection(Constants.InvProjection, float3(mad(uv, 2.0f, -1.0f), 1.0f));
    float3 farPosWorld = transformPoint(Constants.ViewToWorld, farPosView);
    float3 viewDir = normalize(farPosWorld);

    float3 rayOrigin = Constants.ViewToWorld.Position;

    if (all(dispatchThreadID == Constants.Debug.CursorPos))
    {
        debugGeo_AddLine(Constants.Debug.DebugGeo, rayOrigin + viewDir * 2.0f, 0xFFFFFFFF,  rayOrigin + viewDir * 2.0f + float3(1.0f, 0.0f, 0.0f), 0xFFFFFFFF);
        printf("%v3f", farPosView);
    }

    // TODO: Change 64 to page width
    // TODO: Add max step count?
    float brickWidth = 1.0f;
    BrickCheck brickCheck;
    brickCheck.PageOffset = 0u; // temp

    float3 pageOrigin = 0.0f;
    DDAState pageDDA = initDDA(rayOrigin, viewDir, brickWidth, 64.0f, pageOrigin);

    TraceHit brickHit = (TraceHit)0;
    while(true)
    {
        brickHit = traceVolume(pageDDA, viewDir, brickWidth, 64.0f, brickCheck);
        if (brickHit.HitT <= 0.0f)
        {
            break;
        }
        else
        {
            // rayOrigin = rayOrigin + brickHit.HitT * viewDir;

            uint pageBrickIndex = packZCurve3D_256((uint3)brickHit.ID);
            uint brickIndex = VoxelPageBricks[pageBrickIndex];

            float voxelWidth = brickWidth / 4.0f;
            float3 brickOrigin = brickHit.ID * brickWidth;

            VoxelCheck voxelCheck;
            voxelCheck.BrickOffset = brickIndex * 2u; // account for 64 bits

            DDAState brickDDA = initDDA(rayOrigin, viewDir, voxelWidth, 4.0f, brickOrigin);
            TraceHit voxelHit = traceVolume(brickDDA, viewDir, voxelWidth, 4.0f, voxelCheck);
            if (voxelHit.HitT >= 0.0f)
            {
                float3 voxelOrigin = (voxelHit.ID + 0.5f) * voxelWidth + brickOrigin;

                float3 hitPos = rayOrigin + voxelHit.HitT * viewDir;
                float3 voxelToHit = hitPos - voxelOrigin;

                float maxComponent = max(abs(voxelToHit.x), max(abs(voxelToHit.y), abs(voxelToHit.z)));
                float3 normal;
                if (abs(voxelToHit.x) == maxComponent)
                {
                    normal = float3(sign(voxelToHit.x), 0.0f, 0.0f);
                }
                else if (abs(voxelToHit.y) == maxComponent)
                {
                    normal = float3(0.0f, sign(voxelToHit.y), 0.0f);
                }
                else if (abs(voxelToHit.z) == maxComponent)
                {
                    normal = float3(0.0f, 0.0f, sign(voxelToHit.z));
                }

                Output[dispatchThreadID] = float4(normal, 1.0f);
                return;
            }
        }
    }

    Output[dispatchThreadID] = float4(viewDir, 1.0f);
}
