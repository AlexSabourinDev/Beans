#include <ib_math.hsh>
#include <ib_encodings.hsh>
#include "debug_geometry.hsh"
#include "shared_types.hsh.h"

struct VertexInput
{
    uint VertexID : SV_VertexID;
};

struct V2F
{
    float4 ClipPos : SV_Position;
    float4 Color : COLOR;
};


[[vk::binding(0)]] ConstantBuffer<DebugGeoVertexConstants> VertexConstantData;

V2F VS(VertexInput input)
{
    DebugGeoVertex vertex = vk::RawBufferLoad<DebugGeoVertex>(VertexConstantData.VertexBufferAddress + sizeof(IndirectDrawData) + input.VertexID * sizeof(DebugGeoVertex));
    float3 viewSpacePos = invTransformPoint(VertexConstantData.ViewToWorld, vertex.WorldSpacePos);
    float4 clipPos = projection(VertexConstantData.ProjectionConstants, viewSpacePos);

    V2F output;
    output.ClipPos = clipPos;
    output.Color = unpackRGBA(vertex.Color);
    return output;
}

float4 PS(V2F v2f) : SV_Target0
{
    return v2f.Color;
}
