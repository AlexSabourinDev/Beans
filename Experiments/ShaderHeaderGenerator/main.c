#include <spirv_reflect.h>
#define SOKOL_IMPL
#include <sokol/sokol_args.h>

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>

#define STB_DS_IMPLEMENTATION
#include "stb_ds.h"

// Disable type generation. For now, just have shared code manually.
static bool EnableTypeGeneration = false;

static void readWholeFileFromHandle(FILE* file, char** output, size_t* outputSize)
{
    fseek(file, 0, SEEK_END);
    long fileSize = ftell(file);
    fseek(file, 0, SEEK_SET); /* same as rewind(f); */

    *output = realloc(*output, fileSize);
    *outputSize = fileSize;

    fileSize = fread(*output, 1, fileSize, file);
}

static bool readWholeFile(char const* path, char** output, size_t* outputSize)
{
    FILE *file = fopen(path, "rb");
    if (file != NULL)
    {
        readWholeFileFromHandle(file, output, outputSize);
        fclose(file);
        return true;
    }

    return false;
}

static char const* descriptorTypeToString(SpvReflectDescriptorType type)
{
    switch (type)
    {
        case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:
            return "VK_DESCRIPTOR_TYPE_SAMPLER";
        case SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
            return "VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER";
        case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
            return "VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE";
        case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE:
            return "VK_DESCRIPTOR_TYPE_STORAGE_IMAGE";
        case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
            return "VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER";
        case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
            return "VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER";
        case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
            return "VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER";
        case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER:
            return "VK_DESCRIPTOR_TYPE_STORAGE_BUFFER";
        case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
            return "VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC";
        case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
            return "VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC";
        case SPV_REFLECT_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
            return "VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT";
        case SPV_REFLECT_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR:
            return "VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR";
    }

    return "";
}

static char const* shaderModuleToString(SpvReflectShaderStageFlagBits stage)
{
    switch (stage)
    {
        case SPV_REFLECT_SHADER_STAGE_VERTEX_BIT:
            return "VK_SHADER_STAGE_VERTEX_BIT";
        case SPV_REFLECT_SHADER_STAGE_TESSELLATION_CONTROL_BIT:
            return "VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT";
        case SPV_REFLECT_SHADER_STAGE_TESSELLATION_EVALUATION_BIT:
            return "VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT";
        case SPV_REFLECT_SHADER_STAGE_GEOMETRY_BIT:
            return "VK_SHADER_STAGE_GEOMETRY_BIT";
        case SPV_REFLECT_SHADER_STAGE_FRAGMENT_BIT:
            return "VK_SHADER_STAGE_FRAGMENT_BIT";
        case SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT:
            return "VK_SHADER_STAGE_COMPUTE_BIT";
        case SPV_REFLECT_SHADER_STAGE_TASK_BIT_EXT:
            return "VK_SHADER_STAGE_TASK_BIT_EXT";
        case SPV_REFLECT_SHADER_STAGE_MESH_BIT_EXT:
            return "VK_SHADER_STAGE_MESH_BIT_EXT";
        case SPV_REFLECT_SHADER_STAGE_RAYGEN_BIT_KHR:
            return "VK_SHADER_STAGE_RAYGEN_BIT_KHR";
        case SPV_REFLECT_SHADER_STAGE_ANY_HIT_BIT_KHR:
            return "VK_SHADER_STAGE_ANY_HIT_BIT_KHR";
        case SPV_REFLECT_SHADER_STAGE_CLOSEST_HIT_BIT_KHR:
            return "VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR";
        case SPV_REFLECT_SHADER_STAGE_MISS_BIT_KHR:
            return "VK_SHADER_STAGE_MISS_BIT_KHR";
        case SPV_REFLECT_SHADER_STAGE_INTERSECTION_BIT_KHR:
            return "VK_SHADER_STAGE_INTERSECTION_BIT_KHR";
        case SPV_REFLECT_SHADER_STAGE_CALLABLE_BIT_KHR:
            return "VK_SHADER_STAGE_CALLABLE_BIT_KHR";
    }

    return "";
}

void collectTypes(SpvReflectTypeDescription*** typeCollection, SpvReflectTypeDescription* root)
{
    stbds_arrput((*typeCollection), root);
    for (uint32_t i = 0; i < root->member_count; i++)
    {
        collectTypes(typeCollection, &root->members[i]);
    }
}

static void scalarTypeToText(SpvReflectTypeDescription* type, char* typeBuffer)
{
    if (type->type_flags & SPV_REFLECT_TYPE_FLAG_INT)
    {
        char const* scalarType = "Error";
        if (type->traits.numeric.scalar.signedness)
        {
            scalarType = "int";
        }
        else
        {
            scalarType = "uint";
        }
        sprintf(typeBuffer, "%s%u_t", scalarType, type->traits.numeric.scalar.width);
    }
    else if (type->type_flags & SPV_REFLECT_TYPE_FLAG_FLOAT)
    {
        sprintf(typeBuffer, "float");
    }
    else if (type->type_flags & SPV_REFLECT_TYPE_FLAG_BOOL)
    {
        sprintf(typeBuffer, "bool");
    }
    else
    {
        sprintf(typeBuffer, "Error");
    }
}

char const* sanitizeTypeName(char const* name)
{
    for (int32_t i = strlen(name) - 1; i >= 0; i--)
    {
        if (name[i] == '.')
        {
            return name + i + 1;
        }
    }
    return name;
}

void memberToText(SpvReflectTypeDescription* type, char* typeBuffer)
{
    bool isPOD = (type->type_flags & SPV_REFLECT_TYPE_FLAG_BOOL) || (type->type_flags & SPV_REFLECT_TYPE_FLAG_INT) || (type->type_flags & SPV_REFLECT_TYPE_FLAG_FLOAT);
    if (type->type_flags & SPV_REFLECT_TYPE_FLAG_MATRIX)
    {
        char scalarType[32];
        scalarTypeToText(type, scalarType);
        sprintf(typeBuffer, "%s %s[%u][%u]", scalarType, type->struct_member_name, type->traits.numeric.matrix.row_count, type->traits.numeric.matrix.column_count);
    }
    else if (type->type_flags & SPV_REFLECT_TYPE_FLAG_VECTOR)
    {
        char scalarType[32];
        scalarTypeToText(type, scalarType);
        sprintf(typeBuffer, "%s %s[%u]", scalarType, type->struct_member_name, type->traits.numeric.vector.component_count);
    }
    else if (type->type_flags & SPV_REFLECT_TYPE_FLAG_STRUCT)
    {
        sprintf(typeBuffer, "sg_%s %s", sanitizeTypeName(type->type_name), type->struct_member_name);
    }
    else if (isPOD)
    {
        char scalarType[32];
        scalarTypeToText(type, scalarType);
        sprintf(typeBuffer, "%s %s", scalarType, type->struct_member_name);
    }
    else
    {
        assert(false);
    }
}

void printType(FILE *file, SpvReflectTypeDescription* sourceType)
{
    bool isPOD = sourceType->type_flags & (SPV_REFLECT_TYPE_FLAG_INT | SPV_REFLECT_TYPE_FLAG_BOOL | SPV_REFLECT_TYPE_FLAG_FLOAT);
    if ((sourceType->type_flags & SPV_REFLECT_TYPE_FLAG_STRUCT) && !isPOD)
    {
        fprintf(file, "typedef struct sg_%s\n", sanitizeTypeName(sourceType->type_name));
        fprintf(file, "{\n");
        for (uint32_t i = 0; i < sourceType->member_count; i++)
        {
            SpvReflectTypeDescription* member = &sourceType->members[i];

            char memberText[128];
            memberToText(member, memberText);
            fprintf(file, "\t%s;\n", memberText);
        }
        fprintf(file, "} sg_%s;\n", sanitizeTypeName(sourceType->type_name));
        fprintf(file, "\n");
    }
}

char* tokenize(char const** iter, char delim)
{
    char const* iterBegin = *iter;
    for (;**iter != 0 && **iter != delim; (*iter)++)
    {
    }

    if (*iter == iterBegin)
    {
        return NULL;
    }

    size_t tokenLength = *iter - iterBegin;
    char* token = malloc(tokenLength + 1);
    memcpy(token, iterBegin, tokenLength);
    token[tokenLength] = 0;

    // consume the delimiter
    if (**iter == delim)
    {
        (*iter)++;
    }

    return token;
}

typedef struct
{
    SpvReflectTypeDescription* SpvType;
    char* FileName;
} TypeToGenerate;

int compareTypeNames(void const* left, void const* right)
{
    return strcmp(sanitizeTypeName(((TypeToGenerate*)left)->SpvType->type_name), sanitizeTypeName(((TypeToGenerate*)right)->SpvType->type_name));
}

char* standardizeFileName(char const* name)
{
    uint32_t upperCaseCount = 0;
    uint32_t stringSize = 0;
    for (char const* iter = name; (*iter) != 0; iter++)
    {
        if (isupper(*iter))
        {
            upperCaseCount++;
        }
        stringSize++;
    }

    // Add an _ before every upper case letter, except the first
    // Doesn't handle ALL UPPER CASE.
    uint32_t newStringSize = stringSize + upperCaseCount - 1;
    char* newFileName = (char*)malloc(newStringSize + 1);

    char* writeIter = newFileName;
    for (char const* iter = name; (*iter) != 0; iter++, writeIter++)
    {
        // Only underscore on subsequent capital letters
        if (isupper(*iter) && iter != name)
        {
            *writeIter = '_';
            writeIter++;
        }
        *writeIter = tolower(*iter);
    }
    *writeIter = 0;

    return newFileName;
}

int main(int argc, char* argv[])
{
    sargs_setup(&(sargs_desc) {
        .argc = argc,
        .argv = argv
    });

    if (!sargs_exists("-ip")
        || !sargs_exists("-op")
        || !sargs_exists("-if")
        || !sargs_exists("-of")
        || !sargs_exists("-n"))
    {
        printf("One of our arguments is missing.");
        return 1;
    }

    char const * inputPath = sargs_value("-ip");
    char const * outputPath = sargs_value("-op");
    char const * inputFiles = sargs_value("-if");
    char const * outputFiles = sargs_value("-of");
    char const * pipelineNames = sargs_value("-n");

    char const *inputFilesIter = inputFiles;
    char const *outputFilesIter = outputFiles;
    char const *pipelineNamesIter = pipelineNames;

    TypeToGenerate* allGeneratedTypes = NULL;
    SpvReflectShaderModule** activeModules = NULL;

    while (true)
    {
        char* inputFile = tokenize(&inputFilesIter, ',');
        char* outputFile = tokenize(&outputFilesIter, ',');
        char* pipelineName = tokenize(&pipelineNamesIter, ',');

        if(inputFile == NULL || outputFile == NULL || pipelineName == NULL)
        {
            break;
        }

        char inputFilePath[256];
        sprintf(inputFilePath, "%s%s", inputPath, inputFile);

        char outputFilePath[256];
        sprintf(outputFilePath, "%s%s", outputPath, outputFile);

        char* spirvFile = NULL;
        size_t spirvFileSize;
        readWholeFile(inputFilePath, &spirvFile, &spirvFileSize);

        SpvReflectShaderModule* module = malloc(sizeof(SpvReflectShaderModule));
        SpvReflectResult result = spvReflectCreateShaderModule(spirvFileSize, spirvFile, module);
        assert(result == SPV_REFLECT_RESULT_SUCCESS);

        uint32_t descriptorBindingCount = 0;
        result = spvReflectEnumerateDescriptorBindings(module, &descriptorBindingCount, NULL);
        assert(result == SPV_REFLECT_RESULT_SUCCESS);
        SpvReflectDescriptorBinding** descriptorBindings =
            (SpvReflectDescriptorBinding* *)malloc(descriptorBindingCount * sizeof(SpvReflectDescriptorBinding*));
        result = spvReflectEnumerateDescriptorBindings(module, &descriptorBindingCount, descriptorBindings);
        assert(result == SPV_REFLECT_RESULT_SUCCESS);

        FILE *outputHeader = fopen(outputFilePath, "w");
        fprintf(outputHeader, "#pragma once\n");
        fprintf(outputHeader, "// Generated header file for %s.\n", pipelineName);

        fprintf(outputHeader, "#include <iceberg/ib_core.h>\n");
        fprintf(outputHeader, "#include <stdint.h>\n");
        fprintf(outputHeader, "\n");

        SpvReflectTypeDescription** typesToGenerate = NULL;

        // Print input bindings
        if(descriptorBindingCount > 0)
        {
            fprintf(outputHeader, "typedef enum sg_%sInputEnum\n", pipelineName);
            fprintf(outputHeader, "{\n");
            for (uint32_t i = 0; i < descriptorBindingCount; i++)
            {
                fprintf(outputHeader, "\t%s_%s = %u,\n", pipelineName, descriptorBindings[i]->name, i);
            }
            fprintf(outputHeader, "} sg_%sInputEnum;\n", pipelineName);

            fprintf(outputHeader, "\n");

            fprintf(outputHeader, "static ib_ShaderInputDesc const sg_%sInputs[] = \n", pipelineName);
            fprintf(outputHeader, "{\n");
            for (uint32_t i = 0; i < descriptorBindingCount; i++)
            {
                fprintf(outputHeader, "\t{ .Shaders = %s, .Type = %s, .UseImmutableSamplers = %s },\n",
                        shaderModuleToString(module->shader_stage),
                        descriptorTypeToString(descriptorBindings[i]->descriptor_type),
                        descriptorBindings[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER ? "true" : "false");

                if (descriptorBindings[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER)
                {
                    collectTypes(&typesToGenerate, descriptorBindings[i]->type_description);
                }
                else if (descriptorBindings[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER)
                {
                    // The type for storage buffer is the storage buffer type, not the stored type which is what we care about. Thats the first member.
                    SpvReflectTypeDescription* underlyingArrayType = &descriptorBindings[i]->type_description->members[0];
                    collectTypes(&typesToGenerate, underlyingArrayType);
                }
            }
            fprintf(outputHeader, "};\n");
        }

        fprintf(outputHeader, "\n");

        if (module->spirv_execution_model == SpvExecutionModelGLCompute)
        {
            fprintf(outputHeader, "const struct { uint32_t x, y, z; } sg_%sThreadGroupSize = { %u, %u, %u };\n",
                    pipelineName,
                    module->entry_points[0].local_size.x, module->entry_points[0].local_size.y, module->entry_points[0].local_size.z);
            fprintf(outputHeader, "\n");
        }

        if (EnableTypeGeneration)
        {
            for (int32_t i = stbds_arrlen(typesToGenerate) - 1; i >= 0; i--)
            {
                if ((typesToGenerate[i]->type_flags & SPV_REFLECT_TYPE_FLAG_STRUCT))
                {
                    TypeToGenerate typeToGenerate;
                    typeToGenerate.SpvType = typesToGenerate[i];
                    typeToGenerate.FileName = standardizeFileName(sanitizeTypeName(typesToGenerate[i]->type_name));

                    fprintf(outputHeader, "#include \"%s.h\"\n", typeToGenerate.FileName);

                    stbds_arrput(allGeneratedTypes, typeToGenerate);
                }
            }
        }

        stbds_arrfree(typesToGenerate);

        fclose(outputHeader);

        free(descriptorBindings);
        free(inputFile);
        free(outputFile);
        free(pipelineName);
        
        stbds_arrput(activeModules, module);
    }

    if (EnableTypeGeneration)
    {
        if (stbds_arrlen(allGeneratedTypes) > 0)
        {
            qsort(allGeneratedTypes, stbds_arrlen(allGeneratedTypes), sizeof(TypeToGenerate), &compareTypeNames);

            TypeToGenerate* currentTypeForComparison = &allGeneratedTypes[0];
            for (int32_t i = 1; i < stbds_arrlen(allGeneratedTypes); i++)
            {
                char const* leftName = sanitizeTypeName(currentTypeForComparison->SpvType->type_name);

                SpvReflectTypeDescription* rightType = allGeneratedTypes[i].SpvType;
                char const* rightName = sanitizeTypeName(rightType->type_name);

                // Same name? Validate that the types match.
                if (strcmp(leftName, rightName) == 0)
                {
                    bool doTypesMatch = true;
                    bool sameMemberCount = currentTypeForComparison->SpvType->member_count == rightType->member_count;
                    doTypesMatch |= sameMemberCount;

                    if (sameMemberCount)
                    {
                        for (uint32_t m = 0; m < currentTypeForComparison->SpvType->member_count; m++)
                        {
                            SpvReflectTypeDescription* leftMember = &currentTypeForComparison->SpvType->members[m];
                            SpvReflectTypeDescription* rightMember = &rightType->members[m];

                            char leftMemberText[128];
                            char rightMemberText[128];
                            memberToText(leftMember, leftMemberText);
                            memberToText(rightMember, rightMemberText);

                            doTypesMatch |= (strcmp(leftMemberText, rightMemberText) == 0);
                        }
                    }

                    if (!doTypesMatch)
                    {
                        printf("Multiple definitions of %s have different members. Reflection cannot disambiguate. Abandoning generation.", leftName);
                        return 1;
                    }
                }
                else
                {
                    // No ambiguous types, generate header.
                    char outputStructHeader[256];
                    sprintf(outputStructHeader, "%s/%s.h", outputPath, currentTypeForComparison->FileName);
                    free(currentTypeForComparison->FileName);

                    FILE *outputHeader = fopen(outputStructHeader, "w");
                    fprintf(outputHeader, "#pragma once\n");
                    printType(outputHeader, currentTypeForComparison->SpvType);
                    fclose(outputHeader);

                    currentTypeForComparison = &allGeneratedTypes[i];
                }
            }

            // Write out final type.
            // TODO share code
            {
                char outputStructHeader[256];
                sprintf(outputStructHeader, "%s/%s.h", outputPath, currentTypeForComparison->FileName);
                free(currentTypeForComparison->FileName);

                FILE *outputHeader = fopen(outputStructHeader, "w");
                fprintf(outputHeader, "#pragma once\n");
                printType(outputHeader, currentTypeForComparison->SpvType);
                fclose(outputHeader);
            }
        }
        stbds_arrfree(allGeneratedTypes);
    }

    for (int32_t i = 0; i < stbds_arrlen(activeModules); i++)
    {
        spvReflectDestroyShaderModule(activeModules[i]);
    }

    //for (int32_t i = stbds_arrlen(typesToGenerate) - 1; i >= 0; i--)
    //{
    //    printType(outputHeader, typesToGenerate[i]);
    //}
    //stbds_arrfree(typesToGenerate);

    return 0;
}