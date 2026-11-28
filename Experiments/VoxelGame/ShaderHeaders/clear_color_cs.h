#pragma once
// Generated header file for ClearColorCS.
#include <iceberg/ib_core.h>
#include <stdint.h>

typedef enum sg_ClearColorCSInputEnum
{
	ClearColorCS_Output = 0,
	ClearColorCS_Constants = 1,
} sg_ClearColorCSInputEnum;

static ib_ShaderInputDesc const sg_ClearColorCSInputs[] = 
{
	{ .Shaders = VK_SHADER_STAGE_COMPUTE_BIT, .Type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .UseImmutableSamplers = false },
	{ .Shaders = VK_SHADER_STAGE_COMPUTE_BIT, .Type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .UseImmutableSamplers = false },
};

const struct { uint32_t x, y, z; } sg_ClearColorCSThreadGroupSize = { 8, 8, 1 };

#include "clear_color_constants.h"
