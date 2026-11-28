#pragma once
typedef struct sg_VoxelTraceConstants
{
	sg_Transform ViewToWorld;
	float InvProjection[4];
	float InvOutputDimensions[2];
	sg_DebugGeoConstants DebugGeoConstants;
} sg_VoxelTraceConstants;

