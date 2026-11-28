#pragma once
// Generated header file for DebugGeometryVS.
#include <iceberg/ib_core.h>
#include <stdint.h>

typedef enum sg_DebugGeometryVSInputEnum
{
	DebugGeometryVS_VertexConstantData = 0,
} sg_DebugGeometryVSInputEnum;

static ib_ShaderInputDesc const sg_DebugGeometryVSInputs[] = 
{
	{ .Shaders = VK_SHADER_STAGE_VERTEX_BIT, .Type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .UseImmutableSamplers = false },
};

#include "transform.h"
#include "vertex_constants.h"
