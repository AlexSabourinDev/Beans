#pragma once
typedef struct sg_VertexConstants
{
	sg_Transform ViewToWorld;
	float ProjectionConstants[4];
	uint64_t VertexBufferAddress;
} sg_VertexConstants;

