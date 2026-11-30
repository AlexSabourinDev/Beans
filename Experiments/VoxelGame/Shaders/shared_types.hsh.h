#pragma once

#ifdef __HLSL_VERSION
    #define IS_GPU
#else
    #define IS_CPU
#endif

#ifdef IS_CPU

#include <cranberries/cranberry_math.h>

typedef cv2 sh_float2;
typedef cv3 sh_float3;
typedef cv4 sh_float4;
typedef cv2u sh_uint2;
typedef cv2i sh_int2;
typedef cq sh_cq;

// Since Transform is exposed in ib_math, we can't move it here.
// Replicate it only for CPU.
typedef struct
{
    sh_cq Rotation;
    sh_float3 Position;
    float Scale;
} sh_Transform;

#else // IS_GPU

#include "ib_math.hsh"

typedef float2 sh_float2;
typedef float3 sh_float3;
typedef float4 sh_float4;
typedef uint2 sh_uint2;
typedef int2 sh_int2;
typedef float4 sh_cq;
typedef Transform sh_Transform;

#endif // IS_GPU

typedef struct DebugGeoConstants
{
    uint64_t DebugLineBuffer;
    uint32_t MaxLineVertices;
    uint32_t Freeze;
} DebugGeoConstants;

typedef struct DebugData
{
    DebugGeoConstants DebugGeo;
    sh_int2 CursorPos;
} DebugData;

typedef struct VoxelTraceConstants
{
    sh_Transform ViewToWorld;
    sh_float4 InvProjection;
    sh_float2 InvOutputDimensions;

    DebugData Debug;
} VoxelTraceConstants;

typedef struct DebugGeoVertexConstants
{
    sh_Transform ViewToWorld;
    sh_float4 ProjectionConstants;
    uint64_t VertexBufferAddress;
} DebugGeoVertexConstants;

typedef struct DebugGeoVertex
{
    sh_float3 WorldSpacePos;
    uint32_t Color;
} DebugGeoVertex;

typedef struct ClearColorConstants
{
    sh_uint2 OutputDimensions;
    uint32_t Color;
} ClearColorConstants;

// VkDrawIndirectCommand
typedef struct IndirectDrawData
{
    uint32_t VertexCount;
    uint32_t InstanceCount;
    uint32_t FirstVertex;
    uint32_t FirstInstance;
} IndirectDrawData;

typedef struct CopyConstants
{
    uint64_t SourceAddress;
    uint64_t DestinationAddress;
    uint32_t Size;
} CopyConstants;