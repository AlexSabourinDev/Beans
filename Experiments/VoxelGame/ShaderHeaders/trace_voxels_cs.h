#pragma once
// Generated header file for TraceVoxelsCS.
#include <iceberg/ib_core.h>
#include <stdint.h>

typedef enum sg_TraceVoxelsCSInputEnum
{
	TraceVoxelsCS_Output = 0,
	TraceVoxelsCS_Constants = 1,
	TraceVoxelsCS_VoxelPageBitmasks = 2,
	TraceVoxelsCS_VoxelPageBricks = 3,
	TraceVoxelsCS_VoxelBrickBitmasks = 4,
} sg_TraceVoxelsCSInputEnum;

static ib_ShaderInputDesc const sg_TraceVoxelsCSInputs[] = 
{
	{ .Shaders = VK_SHADER_STAGE_COMPUTE_BIT, .Type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .UseImmutableSamplers = false },
	{ .Shaders = VK_SHADER_STAGE_COMPUTE_BIT, .Type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .UseImmutableSamplers = false },
	{ .Shaders = VK_SHADER_STAGE_COMPUTE_BIT, .Type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .UseImmutableSamplers = false },
	{ .Shaders = VK_SHADER_STAGE_COMPUTE_BIT, .Type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .UseImmutableSamplers = false },
	{ .Shaders = VK_SHADER_STAGE_COMPUTE_BIT, .Type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .UseImmutableSamplers = false },
};

const struct { uint32_t x, y, z; } sg_TraceVoxelsCSThreadGroupSize = { 8, 8, 1 };

#include "debug_geo_constants.h"
#include "transform.h"
#include "voxel_trace_constants.h"
