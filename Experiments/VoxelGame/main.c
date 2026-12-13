#include <LPP_API_x64_CPP.h>

#define SOKOL_IMPL
#define SOKOL_NOAPI
#include <sokol/sokol_app.h>
#include <sokol/sokol_time.h>

#include <iceberg/ib_core.h>
#include <iceberg/ib_rendergraph.h>

#include <cranberries/cranberry_math.h>

#include "Shaders/shared_types.hsh.h"
#include "ShaderHeaders/clear_color_cs.h"
#include "ShaderHeaders/trace_voxels_cs.h"
#include "ShaderHeaders/debug_geometry_vs.h"
#include "ShaderHeaders/debug_geometry_ps.h"
#include "ShaderHeaders/copy_cs.h"

#include <math.h>

LppDefaultAgent LivePPAgent;
static bool initLivePP()
{
    LivePPAgent = LppCreateDefaultAgent(NULL, L"../../LivePP");
    bool isValidAgent = LppIsValidDefaultAgent(&LivePPAgent);
    assert(isValidAgent);

    if (isValidAgent)
    {
        LivePPAgent.EnableModule(LppGetCurrentModulePath(),  LPP_MODULES_OPTION_ALL_IMPORT_MODULES, NULL, NULL);
    }

    return isValidAgent;
}

static void killLivePP()
{
    LppDestroyDefaultAgent(&LivePPAgent);
}

// Transient allocator begin

static iba_StackAllocator StackAllocator = { 0 };
static void initStackAllocator()
{
    // Use this stack allocator during init for any temporary memory.
    // Might use frame 0's stack allocator instead in the future.
    size_t const transientStackPageSize = 1024u * 1024u;
    iba_initCpuStackAllocator((iba_CpuStackAllocatorDesc)
                           {
                               .PageSize = transientStackPageSize
                           },
                           &StackAllocator);
}

static void killStackAllocator()
{
    iba_killStackAllocator(&StackAllocator);
}

static void* transientAlloc(size_t size, size_t alignment)
{
    iba_StackAllocation allocation = iba_stackAlloc(&StackAllocator, (iba_StackAllocationRequest){ size, alignment });
    return iba_cpuStackAllocToMemory(allocation);
}

// Transient allocator end

ib_Core Core;
ib_Surface Surface;

ibr_DefaultResources DefaultResources;
ibr_RenderGraph Graphs[ib_FramebufferCount];

ibr_RenderGraph* beginRenderGraph(ib_Surface* surface)
{
    static uint32_t activeFrame = 0;
    ibr_RenderGraph* graph = &Graphs[activeFrame]; 
    bool frameBegun = ibr_beginFrame(graph, (ibr_BeginFrameDesc)
                   {
                       .FrameIndex = activeFrame,
                       .Surface = surface
                   });

    activeFrame = (activeFrame + 1) % ib_FramebufferCount;
    return frameBegun ? graph : NULL;
}

// Voxel Page API

uint32_t spreadThirdBits_1024(uint32_t bits)
{
    // Spread bits recursively by doing:
    // 012 345 67x xxx xxx xxx xxx xxx
    // 012 3xx xxx xxx 456 7xx xxx xxx
    // 01x xxx 23x xxx 45x xxx 67x xxx
    // 0xx 1xx 2xx 3xx 4xx 5xx 6xx 7xx

    // we can do this with shifts like:
    // x = ((x << 16) | x) & 0x00FF00FF
    // x = ((x << 8) | x) & 0x00F00F
    // x = ((x << 4) | x) & 003030303
    // x = ((x << 2) | x) & 011111111

    // (Interestingly, octal makes easier masks here)

    // But actually, we can use a multiply instead of a shift and or:
    bits = (bits * 0x00010001) & 0x00FF00FF;
    bits = (bits * 0x0101) & 0x00F00F;
    bits = (bits * 0x11) & 003030303;
    bits = (bits * 0x5) & 011111111;

    return bits;
}

uint32_t spreadThirdBits_256(uint32_t bits)
{
    // Spread bits recursively by doing:
    // 012 345 67x xxx xxx xxx xxx xxx
    // 012 3xx xxx xxx 456 7xx xxx xxx
    // 01x xxx 23x xxx 45x xxx 67x xxx
    // 0xx 1xx 2xx 3xx 4xx 5xx 6xx 7xx

    // we can do this with shifts like:
    // x = ((x << 8) | x) & 0x00F00F
    // x = ((x << 4) | x) & 003030303
    // x = ((x << 2) | x) & 011111111

    // (Interestingly, octal makkes easier masks here)

    // But actually, we can use a multiply instead of a shift and or:
    bits = (bits * 0x0101) & 0x00F00F;
    bits = (bits * 0x11) & 003030303;
    bits = (bits * 0x5) & 011111111;

    return bits;
}

uint32_t spreadThirdBits_16(uint32_t bits)
{
    // Spread bits recursively by doing:
    // 012 3xx xxx xxx
    // 01x xxx 23x xxx
    // 0xx 1xx 2xx 3xx

    // we can do this with shifts like:
    // x = ((x << 4) | x) & 003030303
    // x = ((x << 2) | x) & 011111111

    // (Interestingly, octal makkes easier masks here)

    // But actually, we can use a multiply instead of a shift and or:
    bits = (bits * 0x11) & 00303;
    bits = (bits * 0x5) & 01111;
    return bits;
}

uint32_t zCurve3D_1024(cv3u indices)
{
    return spreadThirdBits_1024(indices.x)
        | (spreadThirdBits_1024(indices.y) << 1u)
        | (spreadThirdBits_1024(indices.z) << 2u);
}

uint32_t zCurve3D_256(cv3u indices)
{
    return spreadThirdBits_256(indices.x)
        | (spreadThirdBits_256(indices.y) << 1u)
        | (spreadThirdBits_256(indices.z) << 2u);
}

uint32_t zCurve3D_16(cv3u indices)
{
    return spreadThirdBits_16(indices.x)
        | (spreadThirdBits_16(indices.y) << 1u)
        | (spreadThirdBits_16(indices.z) << 2u);
}

typedef struct Bitset
{
    uint64_t* Data;
    uint32_t Size;
} Bitset;

const uint32_t bitset_IndexToBitShift = 6u;
const uint32_t bitset_IndexBitMask = 63u;

void bitset_init(Bitset* bitset)
{
    memset(bitset->Data, 0, sizeof(uint64_t) * bitset->Size);
}

uint32_t bitset_alloc(Bitset* bitset)
{
    for (uint32_t i = 0; i < bitset->Size; i++)
    {
        uint64_t freeBits = ~bitset->Data[i];
        if (freeBits != 0u)
        {
            uint32_t allocIndex = ib_firstBitLowU64(freeBits);
            bitset->Data[i] = bitset->Data[i] | (1ull << allocIndex);
            return allocIndex + (i << bitset_IndexToBitShift);
        }
    }
    return UINT_MAX;
}

void bitset_set(Bitset* bitset, uint32_t index)
{
    uint32_t arrayIndex = index >> bitset_IndexToBitShift;
    uint32_t bitIndex = index & bitset_IndexBitMask;
    bitset->Data[arrayIndex] = bitset->Data[arrayIndex] | (1ull << bitIndex);
}

bool bitset_isSet(Bitset* bitset, uint32_t index)
{
    uint32_t arrayIndex = index >> bitset_IndexToBitShift;
    uint32_t bitIndex = index & bitset_IndexBitMask;
    return (bitset->Data[arrayIndex] & (1ull << bitIndex)) != 0u;
}

void bitset_free(Bitset* bitset, uint32_t freeIndex)
{
    uint32_t arrayIndex = freeIndex >> bitset_IndexToBitShift;
    uint32_t bitIndex = freeIndex & bitset_IndexBitMask;
    bitset->Data[arrayIndex] = bitset->Data[arrayIndex] & (~(1ull << bitIndex));
}

#define vox_BrickWidth 4u
#define vox_BrickWidthBitShift 2u
#define vox_BrickWidthBitMask 3u
#define vox_PageWidth 64u
static uint32_t const vox_PageSize = vox_PageWidth * vox_PageWidth * vox_PageWidth;

typedef struct vox_Page
{
    Bitset AllocatedBricks;
    uint32_t* BrickIndices;
} vox_Page;

typedef uint64_t vox_Brick;

static vox_Brick* BrickPool;
static Bitset BrickPoolAllocator;
static vox_Page TempPage;

typedef struct vox_SparseVolume
{
    uint32_t* CompressedVolume;
    uint32_t Width;
    uint32_t CompressedByteSize;
} vox_SparseVolume;

cv2u toBitArrayIndex(uint32_t index)
{
    return (cv2u) { index >> 3, index & 0x7 };
}

// TODO: process in uint32_t chunks
bool writeToBitstream(uint32_t* writeData, uint32_t* writeBit, uint32_t bufferSizeBytes, uint8_t* readData, size_t dataBitSize)
{
    uint32_t readBit = 0u;
    while (readBit < dataBitSize)
    {
        uint32_t writeBitOffset = (*writeBit) & 31u;

        uint32_t readByte = readBit >> 3u;
        uint32_t data = readData[readByte];
        uint32_t readBitOffset = readBit & 7u;

        uint32_t readBitCount = dataBitSize - readBit; 
        readBitCount = ib_min(readBitCount, 8u - readBitOffset);
        readBitCount = ib_min(readBitCount, 32u - writeBitOffset);

        uint32_t readBitMask = ((1u << readBitCount) - 1u);
        data = (data >> readBitOffset) & readBitMask;

        uint32_t writeIndex = (*writeBit) / 32u;
        if (writeIndex * sizeof(uint32_t) > bufferSizeBytes)
        {
            ib_assert(false);
            return false;
        }
        writeData[writeIndex] |= (data << writeBitOffset);

        (*writeBit) += readBitCount;
        readBit += readBitCount;
    }
    return true;
}

void test_bitstream()
{
    {
        uint32_t out = 0u;
        uint32_t writeIter = 0u;
        uint8_t data = 0x12;
        writeToBitstream(&out, &writeIter, 4u, &data, 8u);
        ib_assert(out == 0x12);
    }

    {
        uint32_t out = 0u;
        uint32_t writeIter = 1u;
        uint8_t data = 0x12;
        writeToBitstream(&out, &writeIter, 4u, &data, 8u);
        ib_assert((out >> 1u) == 0x12);
    }

    {
        uint32_t out = 0u;
        uint32_t writeIter = 0u;
        uint8_t data = 0x12;
        writeToBitstream(&out, &writeIter, 4u, &data, 4u);
        ib_assert(out == 0x2);
    }

    {
        uint32_t out = 0u;
        uint32_t writeIter = 0u;
        uint16_t data = 0x1234;
        writeToBitstream(&out, &writeIter, 4u, (uint8_t*)&data, 16u);
        ib_assert(out == 0x1234);
    }

    {
        uint32_t out = 0x1234;
        uint32_t writeIter = 16u;
        uint16_t data = 0x1234;
        writeToBitstream(&out, &writeIter, 4u, (uint8_t*)&data, 16u);
        ib_assert(out == 0x12341234);
    }

    {
        uint32_t out = 0x1234;
        uint32_t writeIter = 16u;
        uint16_t data = 0x1234;
        writeToBitstream(&out, &writeIter, 4u, (uint8_t*)&data, 12u);
        ib_assert(out == 0x02341234);
    }

    {
        uint32_t out[2] = { 0x1234, 0 };
        uint32_t writeIter = 28u;
        uint16_t data = 0x1234;
        writeToBitstream(out, &writeIter, 8u, (uint8_t*)&data, 16u);
        ib_assert(out[0] == 0x40001234 && out[1] == 0x123);
    }
}

#define vox_MaxHierarchyLevels 16
static vox_SparseVolume vox_optimizeDenseVolume(uint8_t* occupancyVolume, uint32_t volumeWidth)
{
    // Volume must be power of 2
    ib_assert(ib_bitCountU32(volumeWidth) == 1u);
    // build dense hierarchy
    // Then traverse down and compact
    // Single bit for occupancy
    // Single bit full block

    // Build material palette
    // Build material similarity hierarchy

    // How to build BVH without exploding memory?
    //  Maybe not BVHs?
    //  BVH follows sparse octree cuts. Also saves memory there :thinking:

    // Create:
    // - Hierarchical bitset
    // - AABB BVH
    // TODO: chunk histogram?
    uint32_t hierarchyLevels = ib_firstBitLowU32(volumeWidth) + 1u;

    typedef struct
    {
        uint8_t ChildMask;
        uint8_t FullOccupancyMask;
        uint32_t ChildOffset;
    } TreeNode;

    uint8_t* denseHierarchyTree[vox_MaxHierarchyLevels];
    uint8_t* fullOccupancyTree[vox_MaxHierarchyLevels];
    // Don't write out the leaf nodes. They store different information.
    TreeNode* denseTree[vox_MaxHierarchyLevels];
    uint32_t activeNodeCounts[vox_MaxHierarchyLevels];
    ib_assert(hierarchyLevels <= vox_MaxHierarchyLevels);

    // TODO: Explain the algorithm

    // Construct hierarchy
    denseHierarchyTree[0] = occupancyVolume;
    fullOccupancyTree[0] = occupancyVolume;
    for (uint32_t level = 1; level < hierarchyLevels; level++)
    {
        uint32_t levelVolumeWidth = volumeWidth >> level;
        uint32_t levelSize = levelVolumeWidth * levelVolumeWidth * levelVolumeWidth;
        denseHierarchyTree[level] = (uint8_t *)calloc(1u, cu_div_ceil(levelSize, 8u));
        fullOccupancyTree[level] = (uint8_t *)calloc(1u, cu_div_ceil(levelSize, 8u));
        denseTree[level] = (TreeNode *)malloc(sizeof(TreeNode) * levelSize);

        uint32_t activeNodeCount = 0u;
        for (uint32_t writeIndex = 0; writeIndex < levelSize; writeIndex++)
        {
            // TODO: Explore chunk indirection
            
            uint32_t const childCount = 8u;
            uint32_t readIndex = writeIndex * childCount;
            cv2u readBitIndex = toBitArrayIndex(readIndex);
            uint8_t childOccupancyMask = denseHierarchyTree[level - 1][readBitIndex.x];
            uint8_t childFullOccupancyBits = fullOccupancyTree[level - 1][readBitIndex.x];

            bool fullOccupancy = childFullOccupancyBits == 0xFF;
            bool isSet = childOccupancyMask != 0u;

            cv2u writeBitIndex = toBitArrayIndex(writeIndex);
            if (isSet)
            {
                denseHierarchyTree[level][writeBitIndex.x] |= (1u << writeBitIndex.y);
                if (fullOccupancy)
                {
                    fullOccupancyTree[level][writeBitIndex.x] |= (1u << writeBitIndex.y);
                }
            }
        }
    }

    // TODO consider level 0 node count.

    // Compact our array
    for (uint32_t level = 1; level < hierarchyLevels; level++)
    {
        uint32_t levelVolumeWidth = volumeWidth >> level;
        uint32_t levelSize = levelVolumeWidth * levelVolumeWidth * levelVolumeWidth;

        uint32_t writeIndex = 0;
        // How many child nodes have we written before our current node.
        uint32_t prefixNodeCount = 0u;
        for (uint32_t readIndex = 0; readIndex < levelSize; readIndex+=8)
        {
            cv2u readBitIndex = toBitArrayIndex(readIndex);
            uint8_t occupancyMask = denseHierarchyTree[level][readBitIndex.x];
            uint8_t fullOccupancyBits = fullOccupancyTree[level][readBitIndex.x];

            // Read the offset of the first set, non full-occupancy child
            uint8_t activeChildNodes = occupancyMask & (~fullOccupancyBits);
            // If there's any active node, then write out our 8 nodes for this level
            if (activeChildNodes != 0u)
            {
                uint8_t firstActiveChild = ib_firstBitLowU32(activeChildNodes);

                // Compact our child elements by writing to our list if:
                // - Any of our children are set
                // - We're not a full occupancy parent
                // Don't write a tree node for leaf nodes.
                denseTree[level][writeIndex] = (TreeNode)
                {
                    .ChildMask = occupancyMask,
                    .FullOccupancyMask = fullOccupancyBits,
                    .ChildOffset = prefixNodeCount + firstActiveChild
                };
                writeIndex++;

                prefixNodeCount += ib_bitCountU32(activeChildNodes);
            }

            activeNodeCounts[level] = writeIndex;
        }
    }

    // Compressed volume header:
    // Level count, u8
    // Level bit count, u8
    typedef struct SparseVolumeHeader
    {
        uint8_t TreeLevelCount;
        uint8_t TreeLevelBitCount[vox_MaxHierarchyLevels];
    } SparseVolumeHeader;

    SparseVolumeHeader header;
    header.TreeLevelCount = hierarchyLevels - 1;

    uint32_t compressedVolumeBitSize = sizeof(SparseVolumeHeader) * 8u;
    for (uint32_t level = 1; level < hierarchyLevels; level++)
    {
        // Compressed data size:
        // - Each offset is bound by the child's volume size
        // - Mask and full occupancy mask also live next to each other
        uint32_t childVolumeCount = activeNodeCounts[level - 1];
        uint32_t childOffsetBitCount = ib_firstBitHighU32(childVolumeCount) + 1;
        header.TreeLevelBitCount[level] = childOffsetBitCount;
        // Child offset + occupancy and full occupancy mask
        uint32_t nodeBitSize = childOffsetBitCount + sizeof(uint8_t) * 8 * 2;
        compressedVolumeBitSize += activeNodeCounts[level] * nodeBitSize;
    }

    // TODO: Reference ryg's Reading bits in too many ways.
    uint32_t dataSize = cu_div_ceil(compressedVolumeBitSize, 32u) * sizeof(uint32_t);
    uint32_t* compressedVolume = (uint32_t *)calloc(1u, dataSize);
    uint32_t writeBit = 0u;

    writeToBitstream(compressedVolume, &writeBit, dataSize, (uint8_t*)&header, sizeof(SparseVolumeHeader) * 8u);
    for (int32_t level = hierarchyLevels - 1; level > 0; level--)
    {
        // TODO: Improve this bit writing scheme once we know this is the algorithm we want. Write in chunks of uint64_t
        for (uint32_t readIndex = 0; readIndex < activeNodeCounts[level]; readIndex++)
        {
            TreeNode* node = &denseTree[level][readIndex];
            writeToBitstream(compressedVolume, &writeBit, dataSize, &node->ChildMask, 8u);
            writeToBitstream(compressedVolume, &writeBit, dataSize, &node->FullOccupancyMask, 8u);
            // Make sure our offsets always fit.
            ib_assert(ib_firstBitHighU32(node->ChildOffset) < header.TreeLevelBitCount[level]);
            writeToBitstream(compressedVolume, &writeBit, dataSize, (uint8_t*)&node->ChildOffset, header.TreeLevelBitCount[level]);
        }
    }
    ib_assert(compressedVolumeBitSize == writeBit);

    for (uint32_t level = 1; level < hierarchyLevels; level++)
    {
        free(denseHierarchyTree[level]);
        free(fullOccupancyTree[level]);
        free(denseTree[level]);
    }

    return (vox_SparseVolume) {
        .CompressedVolume = compressedVolume,
        .CompressedByteSize = dataSize,
        .Width = volumeWidth,
    };
}

static void vox_decompressVolume(vox_SparseVolume* sparseVolume)
{
    // TODO
}

static void vox_sinWaveHeightField(uint8_t* denseVolume, uint32_t volumeWidth, float voxelWorldWidth, float sinFrequency, float sinAmplitude, float heightBase)
{
    for (uint32_t x = 0; x < volumeWidth; x++)
    {
        for (uint32_t y = 0; y < volumeWidth; y++)
        {
            for (uint32_t z = 0; z < volumeWidth; z++)
            {
                cv3 voxelCenter =
                {
                    ((float)x + 0.5f) * voxelWorldWidth,
                    ((float)y + 0.5f) * voxelWorldWidth,
                    ((float)z + 0.5f) * voxelWorldWidth,
                };

                float waveHeight = cosf(cv2_length(cv2_sub((cv2) { voxelCenter.x, voxelCenter.z }, (cv2){32.0f, 32.0f })) * sinFrequency) * sinAmplitude + heightBase;

                if (voxelCenter.y <= waveHeight)
                {
                    cv3u brickId = { x, y, z };
                    uint32_t voxelIndex = zCurve3D_1024(brickId);
                    cv2u bitIndex = toBitArrayIndex(voxelIndex);
                    denseVolume[bitIndex.x] |= (1u << bitIndex.y);
                }
            }
        }
    }
}

static void vox_init()
{
    BrickPool = (vox_Brick*)malloc(sizeof(vox_Brick) * vox_PageSize);
    memset(BrickPool, 0, sizeof(vox_Brick) * vox_PageSize);
    BrickPoolAllocator = (Bitset)
    {
        .Data = (uint64_t*)malloc(sizeof(uint64_t) * (vox_PageSize >> bitset_IndexToBitShift)),
        .Size = vox_PageSize >> bitset_IndexToBitShift
    };
    bitset_init(&BrickPoolAllocator);

    TempPage = (vox_Page)
    {
        .AllocatedBricks = (Bitset)
        {
            .Data = (uint64_t*)malloc(sizeof(uint64_t) * (vox_PageSize >> bitset_IndexToBitShift)),
            .Size = vox_PageSize >> bitset_IndexToBitShift
        },
        .BrickIndices = (uint32_t*)malloc(sizeof(uint32_t) * vox_PageSize)
    };
    memset(TempPage.BrickIndices, 0xFFFFFFFF, sizeof(uint32_t) * vox_PageSize);
    bitset_init(&TempPage.AllocatedBricks);

    // Temp

    uint8_t* denseVolume = (uint8_t*)calloc(1u, cu_div_ceil(256 * 256 * 256, 8u));
    vox_sinWaveHeightField(denseVolume, 256, 1.0f / 16.0f, 1.0f, 0.5f, 2.0f);
    vox_SparseVolume sparseVol = vox_optimizeDenseVolume(denseVolume, 256);
}

static void vox_kill()
{
    free(BrickPool);
    free(BrickPoolAllocator.Data);
    free(TempPage.AllocatedBricks.Data);
    free(TempPage.BrickIndices);
}


ib_ComputePipeline ClearColorShader;
ib_ComputePipeline TraceVoxelsShader;
ib_GraphicsPipeline DebugGeometryShader;
ib_ComputePipeline CopyShader;

static void readWholeFileFromHandle(FILE* file, void** output, size_t* outputSize)
{
    fseek(file, 0, SEEK_END);
    long fileSize = ftell(file);
    fseek(file, 0, SEEK_SET);

    *output = transientAlloc(fileSize, 1u);
    *outputSize = fileSize;

    fread(*output, fileSize, 1, file);
}

static bool readWholeFile(char const* path, void** output, size_t* outputSize)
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

static void loadShaders(void)
{
    void* clearColorSpv;
    size_t clearColorSpvSize;
    readWholeFile("CompiledAssets/Shaders/clear_color_cs.spv", &clearColorSpv, &clearColorSpvSize);
    ib_reloadComputePipeline(&Core, &ClearColorShader, (ib_ComputePipelineDesc)
                            {
                                .ShaderDesc = (ib_ShaderDesc)
                                {
                                    .EntryPoint = "CS",
                                    .Code = clearColorSpv,
                                    .CodeSize = clearColorSpvSize,
                                    .Stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                },
                                .ShaderInputs =
                                {
                                    { ib_staticArrayRange(sg_ClearColorCSInputs) }
                                }
                            });

    void* traceVoxelsSpv;
    size_t traceVoxelsSpvSize;
    readWholeFile("CompiledAssets/Shaders/trace_voxels_cs.spv", &traceVoxelsSpv, &traceVoxelsSpvSize);
    ib_reloadComputePipeline(&Core, &TraceVoxelsShader, (ib_ComputePipelineDesc)
                            {
                                .ShaderDesc = (ib_ShaderDesc)
                                {
                                    .EntryPoint = "CS",
                                    .Code = traceVoxelsSpv,
                                    .CodeSize = traceVoxelsSpvSize,
                                    .Stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                },
                                .ShaderInputs =
                                {
                                    { ib_staticArrayRange(sg_TraceVoxelsCSInputs) }
                                }
                            });

    void* debugGeoVertexSpv;
    size_t debugGeoVertexSpvSize;
    readWholeFile("CompiledAssets/Shaders/debug_geometry_vs.spv", &debugGeoVertexSpv, &debugGeoVertexSpvSize);

    void* debugGeoPixelSpv;
    size_t debugGeoPixelSpvSize;
    readWholeFile("CompiledAssets/Shaders/debug_geometry_ps.spv", &debugGeoPixelSpv, &debugGeoPixelSpvSize);
    ib_reloadGraphicsPipeline(&Core, &DebugGeometryShader, (ib_GraphicsPipelineDesc)
                                                   {
                                                       .ShaderDescs = ib_staticArrayRange((ib_ShaderDesc[])
                                                                                          {
                                                                                              {
                                                                                                  .EntryPoint = "VS",
                                                                                                  .Code = debugGeoVertexSpv,
                                                                                                  .CodeSize = debugGeoVertexSpvSize,
                                                                                                  .Stage = VK_SHADER_STAGE_VERTEX_BIT,
                                                                                              },
                                                                                              {
                                                                                                  .EntryPoint = "PS",
                                                                                                  .Code = debugGeoPixelSpv,
                                                                                                  .CodeSize = debugGeoPixelSpvSize,
                                                                                                  .Stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                                                                                              }
                                                                                          }),
                                                       .ShaderInputs =
                                                       {
                                                           { ib_staticArrayRange(sg_DebugGeometryVSInputs) }
                                                       },
                                                       .VertexDesc = ib_VertexInputNull,
                                                       .InputAssemblyDesc = ib_InputAssemblyLineList,
                                                       .RasterizationDesc = ib_RasterizationNoCull,
                                                       .DepthDesc = ib_DepthStateLessTestWriteNoStencil,
                                                       .RenderTargetDescs = ib_singlePtrRange(&(ib_RenderTargetDesc)
                                                                                              {
                                                                                                  .BlendDesc = ib_BlendDescAlphaBlend,
                                                                                                  .Format = VK_FORMAT_R8G8B8A8_UNORM
                                                                                              })
                                                   });

    void* copySpv;
    size_t copySpvSize;
    readWholeFile("CompiledAssets/Shaders/copy_cs.spv", &copySpv, &copySpvSize);
    ib_reloadComputePipeline(&Core, &CopyShader, (ib_ComputePipelineDesc)
                            {
                                .ShaderDesc = (ib_ShaderDesc)
                                {
                                    .EntryPoint = "CS",
                                    .Code = copySpv,
                                    .CodeSize = copySpvSize,
                                    .Stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                },
                                .PushConstants = ib_staticArrayRange((VkPushConstantRange[])
                                                        {
                                                            {
                                                                .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
                                                                .offset = 0,
                                                                .size = sizeof(CopyConstants)
                                                            }
                                                        })
                            });
}

static uint32_t const MaxDebugGeoVertices = 4096;
static iba_GpuAllocation DebugGeoVertices;
static bool FreezeDebugGeo = false;

static void init(void)
{
    stm_setup();

    initLivePP();
    initStackAllocator();

    ib_initCore((ib_CoreDesc)
                {
                    .Win32MainWindowHandle = sapp_win32_get_hwnd(),
                    .Win32MainInstanceHandle = GetModuleHandle(NULL)
                },
                &Core);
    loadShaders();

    ibr_initRenderGraphs(&Core, Graphs, ib_arrayCount(Graphs));
    Surface = ib_allocWin32Surface(&Core, (ib_SurfaceDesc)
                                   {
                                       .Win32WindowHandle = sapp_win32_get_hwnd(),
                                       .Win32InstanceHandle = GetModuleHandle(NULL),
                                       .UseVSync = true,
                                       .SRGB = true
                                   });


    DebugGeoVertices = ib_allocGpuMemory(&Core, (ib_GpuMemoryDesc)
                                         {
                                             .Size = sizeof(IndirectDrawData) + sizeof(DebugGeoVertex) * MaxDebugGeoVertices,
                                             .RequiredMemoryFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                         });

    // Spin up a graph for GPU-side initialization
    ibr_RenderGraph* graph = beginRenderGraph(NULL);
    if (graph != NULL)
    {
        VkCommandBuffer commands = ibr_allocTransientCommandBuffer(graph, ib_Queue_Graphics);
        ib_beginCommandBuffer(&Core, commands);
        ibr_beginUpload(graph, commands);

        ibr_initDefaultResources(graph, commands, &DefaultResources);

        ib_vkCheck(vkEndCommandBuffer(commands));

        ibr_submitCommandBuffers(graph, (ibr_SubmitCommandBufferDesc)
                                 {
                                     .Queue = ib_Queue_Graphics,
                                     .CommandBuffers = commands,
                                     .SubmitFence = graph->FrameFence
                                 });

        ibr_endUpload(graph);
        ibr_endFrame(graph);
    }

    vox_init();
}

static void kill(void)
{
    vox_kill();

    vkDeviceWaitIdle(Core.LogicalDevice);

    ib_freeGpuMemory(&Core, &DebugGeoVertices);

    ibr_killDefaultResources(&Core, &DefaultResources);
    ibr_killRenderGraphs(&Core, Graphs, ib_arrayCount(Graphs));

    ib_freeComputePipeline(&Core, &CopyShader);
    ib_freeGraphicsPipeline(&Core, &DebugGeometryShader);
    ib_freeComputePipeline(&Core, &ClearColorShader);
    ib_freeComputePipeline(&Core, &TraceVoxelsShader);
    ib_freeSurface(&Core, &Surface);
    ib_killCore(&Core);

    killStackAllocator();
    killLivePP();
}

typedef struct
{
    cq Rotation;
    cv3 Position;
    float Scale;
} Transform;

Transform const IdentityTransform =
{
    .Rotation = { 0.0f, 0.0f, 0.0f, 1.0f },
    .Scale = 1.0f
};

typedef struct
{
    Transform Transform;
    float FOV;
    float NearPlane;
    float FarPlane;
} CameraData;

typedef struct
{
    CameraData Camera;
} SceneFrameData;

static cv2i CursorPos = { 0 };
static void renderScene(SceneFrameData scene)
{
    ibr_RenderGraph* graph = beginRenderGraph(&Surface);
    if (graph != NULL)
    {
        VkCommandBuffer commands = ibr_allocTransientCommandBuffer(graph, ib_Queue_Graphics);
        ib_beginCommandBuffer(&Core, commands);
        ibr_beginUpload(graph, commands);

        ibr_Resource swapchainResource = ibr_allocPassResource(graph, commands,
                                                               ibr_textureResourceDesc(graph->SwapchainTexture, VK_IMAGE_LAYOUT_UNDEFINED));

        ibr_Resource renderOutput = ibr_allocPassResource(graph, commands,
            ibr_transientTextureResourceDesc(ibr_ScreenExtent, VK_FORMAT_R8G8B8A8_UNORM, ibr_TransientTextureFlag_ColorAttachmentBit | ibr_TransientTextureFlag_StorageBit | ibr_TransientTextureFlag_TransferSrcBit, "Render Output"));

        ibr_Resource debugGeoVertices = ibr_allocPassResource(graph, commands, ibr_gpuMemoryResourceDesc(DebugGeoVertices.GPUMemory));

        // GPU memcpy of indirect draw params
        if (!FreezeDebugGeo)
        {
            ibr_TransientGpuMemory transientMemory = ibr_allocTransientGpuMemory(graph, sizeof(IndirectDrawData), 0u);
            memcpy(transientMemory.CpuMemory, &(IndirectDrawData) { .InstanceCount = 1u }, sizeof(IndirectDrawData));

            ibr_beginComputePass(graph, commands, (ibr_BeginComputePassDesc)
                                 {
                                     .ResourceStates =
                                     {
                                         ibr_gpuMemoryState(&debugGeoVertices, ibr_ResourceState_Write, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
                                     },
                                     .PassName = "Copy Indirect Params"
                                 });

            CopyConstants constants = { transientMemory.GpuMemory, debugGeoVertices.GpuMemory, sizeof(IndirectDrawData) };
            vkCmdPushConstants(commands, CopyShader.Layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, CopyShader.VulkanPipeline);
            ib_assert(sizeof(IndirectDrawData) % sizeof(cv4u) == 0);
            vkCmdDispatch(commands, cu_div_ceil(sizeof(IndirectDrawData), sg_CopyCSThreadGroupSize.x), 1u, 1u);

            ibr_endComputePass(graph, commands);
        }

        DebugData frameDebugData =
        {
            .DebugGeo = { .DebugLineBuffer = DebugGeoVertices.GPUMemory, .MaxLineVertices = MaxDebugGeoVertices, .Freeze = FreezeDebugGeo },
            .CursorPos = CursorPos
        };

        float aspectRatio = (float)graph->ScreenExtent.width / (float)graph->ScreenExtent.height;
        cv4 projectionTerms = perspective_projection_terms(scene.Camera.FOV, scene.Camera.NearPlane, scene.Camera.FarPlane, aspectRatio);

        // Clear color renderpass
        {
            ibr_Resource clearColorConstants = ibr_allocTransientBufferResource(graph,
                                                                                commands,
                                                                                &(ClearColorConstants)
                                                                                {
                                                                                    .OutputDimensions = { graph->ScreenExtent.width, graph->ScreenExtent.height },
                                                                                    .Color = cv4_to_cu32((cv4) { 1.0f, 1.0f, 0.0f, 1.0f })
                                                                                },
                                                                                sizeof(ClearColorConstants), ibr_TransientBufferFlag_UniformBufferBit | ibr_TransientBufferFlag_Device, "ClearColor Constants");

            ibr_beginComputePass(graph, commands, (ibr_BeginComputePassDesc)
                                 {
                                     .ResourceStates =
                                     {
                                         ibr_textureState(&renderOutput, ibr_ResourceState_Write, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
                                         ibr_bufferState(&clearColorConstants, ibr_ResourceState_Read, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
                                     },
                                     .PassName = "ClearColor"
                                 });

            ib_ShaderInput shaderData = ibr_resourcesToShaderInput(graph, (ibr_ResourceToShaderInputDesc)
                                                                   {
                                                                       .ShaderInputs = ib_staticArrayRange(sg_ClearColorCSInputs),
                                                                       .Layout = &ClearColorShader.InlineShaderInputLayouts[0],
                                                                       .Resources = ib_staticArrayRange((ibr_Resource*[])
                                                                                                        {
                                                                                                            [ClearColorCS_Output] = &renderOutput,
                                                                                                            [ClearColorCS_Constants] = &clearColorConstants
                                                                                                        })
                                                                   });

            ib_bindShaderInputToCompute(commands, &ClearColorShader, &shaderData);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, ClearColorShader.VulkanPipeline);
            vkCmdDispatch(commands, cu_div_ceil(graph->ScreenExtent.width, sg_ClearColorCSThreadGroupSize.x), cu_div_ceil(graph->ScreenExtent.height, sg_ClearColorCSThreadGroupSize.y), 1u);

            ibr_endComputePass(graph, commands);
        }

        // Trace voxels
        {
            VoxelTraceConstants constants;
            constants.ViewToWorld.Rotation = scene.Camera.Transform.Rotation;
            constants.ViewToWorld.Position = scene.Camera.Transform.Position;
            constants.ViewToWorld.Scale = scene.Camera.Transform.Scale;

            cv4 invProjectionTerms = (cv4) { 1.0f / projectionTerms.x, 1.0f / projectionTerms.y, projectionTerms.z, projectionTerms.w };
            constants.InvProjection = invProjectionTerms;
            constants.InvOutputDimensions.x = 1.0f / (float)graph->ScreenExtent.width;
            constants.InvOutputDimensions.y = 1.0f / (float)graph->ScreenExtent.height;
            constants.Debug = frameDebugData;
            ibr_Resource traceVoxelsConstants = ibr_allocTransientBufferResource(graph,
                                                                                commands,
                                                                                &constants,
                                                                                sizeof(constants), ibr_TransientBufferFlag_UniformBufferBit | ibr_TransientBufferFlag_Device, "TraceVoxels Constants");

            ibr_Resource tracePageBitmask = ibr_allocTransientBufferResource(graph,
                                                                                commands,
                                                                                TempPage.AllocatedBricks.Data,
                                                                                sizeof(uint64_t) * TempPage.AllocatedBricks.Size, ibr_TransientBufferFlag_StorageBufferBit | ibr_TransientBufferFlag_Device, "PageBitmask");


            ibr_Resource tracePageBricks = ibr_allocTransientBufferResource(graph,
                                                                                commands,
                                                                                TempPage.BrickIndices,
                                                                                sizeof(uint32_t) * vox_PageSize, ibr_TransientBufferFlag_StorageBufferBit | ibr_TransientBufferFlag_Device, "PageBricks");

            ibr_Resource traceBrickBitmasks = ibr_allocTransientBufferResource(graph,
                                                                                commands,
                                                                                BrickPool,
                                                                                sizeof(vox_Brick) * vox_PageSize, ibr_TransientBufferFlag_StorageBufferBit | ibr_TransientBufferFlag_Device, "BrickPool");



            ibr_beginComputePass(graph, commands, (ibr_BeginComputePassDesc)
                                 {
                                     .ResourceStates =
                                     {
                                         ibr_textureState(&renderOutput, ibr_ResourceState_Write, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
                                         ibr_bufferState(&traceVoxelsConstants, ibr_ResourceState_Read, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
                                         ibr_bufferState(&tracePageBitmask, ibr_ResourceState_Read, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
                                         ibr_bufferState(&tracePageBricks, ibr_ResourceState_Read, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
                                         ibr_bufferState(&traceBrickBitmasks, ibr_ResourceState_Read, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
                                     },
                                     .PassName = "TraceVoxels"
                                 });

            ib_ShaderInput shaderData = ibr_resourcesToShaderInput(graph, (ibr_ResourceToShaderInputDesc)
                                                                   {
                                                                       .ShaderInputs = ib_staticArrayRange(sg_TraceVoxelsCSInputs),
                                                                       .Layout = &TraceVoxelsShader.InlineShaderInputLayouts[0],
                                                                       .Resources = ib_staticArrayRange((ibr_Resource*[])
                                                                                                        {
                                                                                                            [TraceVoxelsCS_Output] = &renderOutput,
                                                                                                            [TraceVoxelsCS_Constants] = &traceVoxelsConstants,
                                                                                                            [TraceVoxelsCS_VoxelPageBitmasks] = &tracePageBitmask,
                                                                                                            [TraceVoxelsCS_VoxelPageBricks] = &tracePageBricks,
                                                                                                            [TraceVoxelsCS_VoxelBrickBitmasks] = &traceBrickBitmasks,
                                                                                                        })
                                                                   });

            ib_bindShaderInputToCompute(commands, &TraceVoxelsShader, &shaderData);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, TraceVoxelsShader.VulkanPipeline);
            vkCmdDispatch(commands, cu_div_ceil(graph->ScreenExtent.width, sg_TraceVoxelsCSThreadGroupSize.x), cu_div_ceil(graph->ScreenExtent.height, sg_TraceVoxelsCSThreadGroupSize.y), 1u);

            ibr_endComputePass(graph, commands);
        }

        {
            ibr_Resource debugGeoConstants = ibr_allocTransientBufferResource(graph,
                                                                                commands,
                                                                                &(DebugGeoVertexConstants)
                                                                                {
                                                                                    .ViewToWorld =
                                                                                    {
                                                                                        .Rotation = scene.Camera.Transform.Rotation,
                                                                                        .Position = scene.Camera.Transform.Position,
                                                                                        .Scale = scene.Camera.Transform.Scale,
                                                                                    },
                                                                                    .ProjectionConstants = projectionTerms,
                                                                                    .VertexBufferAddress = DebugGeoVertices.GPUMemory
                                                                                },
                                                                                sizeof(DebugGeoVertexConstants), ibr_TransientBufferFlag_UniformBufferBit | ibr_TransientBufferFlag_Device, "ClearColor Constants");

            ibr_beginGraphicsPass(graph, commands, (ibr_BeginGraphicsPassDesc)
                                  {
                                      .RenderTargets.Array[0] =
                                      {
                                          .Resource = &renderOutput,
                                          .LoadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                          .StoreOp = VK_ATTACHMENT_STORE_OP_STORE,
                                      },
                                      .OtherResourceStates =
                                      {
                                          ibr_gpuMemoryState(&debugGeoVertices, ibr_ResourceState_IndirectDraw, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT)
                                      },
                                      .PassName = "DebugGeo"
                                  });

            ib_ShaderInput vertexShaderData = ibr_resourcesToShaderInput(graph, (ibr_ResourceToShaderInputDesc)
                                                                         {
                                                                             .ShaderInputs = ib_staticArrayRange(sg_DebugGeometryVSInputs),
                                                                             .Layout = &DebugGeometryShader.InlineShaderInputLayouts[0],
                                                                             .Resources = ib_staticArrayRange((ibr_Resource*[])
                                                                                                              {
                                                                                                                  [DebugGeometryVS_VertexConstantData] = &debugGeoConstants,
                                                                                                              })
                                                                         });


            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    DebugGeometryShader.Layout,
                                    0u,
                                    1u,
                                    &vertexShaderData.DescriptorSet,
                                    0u,
                                    NULL);

            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, DebugGeometryShader.VulkanPipeline);
            vkCmdDrawIndirect(commands, DebugGeoVertices.VulkanBuffer, DebugGeoVertices.Offset, 1u, 1u);

            ibr_endGraphicsPass(graph, commands);
        }


        // Render output to swapchain
        {
            ibr_beginTransferPass(graph, commands, (ibr_BeginTransferPassDesc)
                                  {
                                      .ResourceStates =
                                      {
                                          ibr_textureState(&renderOutput, ibr_ResourceState_TransferSrc, VK_PIPELINE_STAGE_TRANSFER_BIT),
                                          ibr_textureState(&swapchainResource, ibr_ResourceState_TransferDst, VK_PIPELINE_STAGE_TRANSFER_BIT)
                                      },
                                      .PassName = "CopyToSwapchain"
                                  });

            vkCmdCopyImage2(commands, &(VkCopyImageInfo2)
                            {
                                .sType = VK_STRUCTURE_TYPE_COPY_IMAGE_INFO_2,
                                .srcImage = renderOutput.Texture->Image,
                                .srcImageLayout = renderOutput.TextureLayout,
                                .dstImage = swapchainResource.Texture->Image,
                                .dstImageLayout = swapchainResource.TextureLayout,
                                .regionCount = 1,
                                .pRegions = &(VkImageCopy2)
                                {
                                    .sType = VK_STRUCTURE_TYPE_IMAGE_COPY_2,
                                    .srcSubresource = (VkImageSubresourceLayers)
                                    {
                                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                        .layerCount = 1u,
                                    },
                                    .dstSubresource = (VkImageSubresourceLayers)
                                    {
                                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                        .layerCount = 1u,
                                    },
                                    .extent = renderOutput.Texture->Extent
                                }
                            });

            ibr_endTransferPass(graph, commands);
        }

        ibr_barriers(graph, commands, (ibr_BarriersDesc)
                     {
                         ibr_textureToPresentState(&swapchainResource)
                     });

        ib_vkCheck(vkEndCommandBuffer(commands));

        ibr_submitCommandBuffers(graph, (ibr_SubmitCommandBufferDesc)
                                 {
                                     .Queue = ib_Queue_Graphics,
                                     .CommandBuffers = commands,
                                     .WaitSemaphores = (ibr_SemaphoreSubmit) { graph->SwapchainAcquireSemaphore },
                                     .SignalSemaphores = (ibr_SemaphoreSubmit) { graph->PresentSemaphore },
                                     .SubmitFence = graph->FrameFence
                                 });

        ibr_present((ibr_PresentDesc) { &Surface, graph });
        ibr_endUpload(graph);
        ibr_endFrame(graph);
    }
}

static Transform SceneCameraTransform =
{
    .Position = { 32.0f, 8.0f, 16.0f },
    .Rotation = { 0.0f, 0.0f, 0.0f, 1.0f },
    .Scale = 1.0f,
};

typedef struct
{
    cq Rotation;
    cv3 Direction;
    float Speed;
} FlyCameraController;

static FlyCameraController FlyCam = { { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f }, 1.0f };
static bool MouseDown = false;
void flyCameraControllerInput(FlyCameraController* controller, sapp_event const* event)
{
    switch (event->type)
    {
        case SAPP_EVENTTYPE_MOUSE_MOVE:
        {
            if (MouseDown)
            {
                float panSpeed = 180.0f * 0.5f;
                float const rotationSpeed = panSpeed * cran_deg_to_rad;
                cv2 mouseDelta = (cv2) { -event->mouse_dx / (float)event->window_width, -event->mouse_dy / (float)event->window_height };
                mouseDelta = cv2_mulf(mouseDelta, 2.0f);
                cq rotation = cq_mul(cq_axis_angle((cv3) { 0.0f, 1.0f, 0.0f }, -mouseDelta.x * rotationSpeed), controller->Rotation);
                controller->Rotation = cq_mul(rotation, cq_axis_angle((cv3) { 1.0f, 0.0f, 0.0f }, -mouseDelta.y * rotationSpeed));
            }
        }
        break;
        case SAPP_EVENTTYPE_KEY_UP:
        {
            if (event->key_code == SAPP_KEYCODE_W || event->key_code == SAPP_KEYCODE_S)
            {
                controller->Direction.z = 0.0f;
            }

            if (event->key_code == SAPP_KEYCODE_A || event->key_code == SAPP_KEYCODE_D)
            {
                controller->Direction.x = 0.0f;
            }
        }
        break;
        case SAPP_EVENTTYPE_KEY_DOWN:
        {
            if (event->key_code == SAPP_KEYCODE_W)
            {
                controller->Direction.z = 1.0f;
            }

            if (event->key_code == SAPP_KEYCODE_S)
            {
                controller->Direction.z = -1.0f;
            }

            if (event->key_code == SAPP_KEYCODE_A)
            {
                controller->Direction.x = -1.0f;
            }

            if (event->key_code == SAPP_KEYCODE_D)
            {
                controller->Direction.x = 1.0f;
            }
        }
        break;
    }
}

void flyCameraControllerTick(FlyCameraController* controller, float deltaTime)
{
    SceneCameraTransform.Rotation = controller->Rotation;

    float const speed = controller->Speed;
    cv3 const step = cv3_mul(cv3_normalize(controller->Direction), (cv3) { speed * deltaTime, speed * deltaTime, speed * deltaTime });
    cv3 const translation = cq_rotate(SceneCameraTransform.Rotation, step);
    SceneCameraTransform.Position = cv3_add(translation, SceneCameraTransform.Position);
}

static bool Pause = false;
static float CurrentTime = 0.0f;
static void update(void)
{
    static uint64_t lastLapTime = 0u;
    uint64_t lapTime = stm_laptime(&lastLapTime);
    if (!Pause)
    {
        CurrentTime = (float)stm_sec(stm_now());
    }

    float deltaTime = (float)stm_sec(lapTime);
    flyCameraControllerTick(&FlyCam, deltaTime);

    SceneFrameData sceneFrameData = (SceneFrameData){0};
    sceneFrameData.Camera.FOV = tanf(1.22173f * 0.5f);
    sceneFrameData.Camera.NearPlane = 0.1f;
    sceneFrameData.Camera.FarPlane = 1000.0f;
    sceneFrameData.Camera.Transform = SceneCameraTransform;
    renderScene(sceneFrameData);
}

static void events(sapp_event const* event)
{
    flyCameraControllerInput(&FlyCam, event);
    if (event->type == SAPP_EVENTTYPE_RESIZED)
    {
        ib_rebuildSurface(&Core, &Surface);
    }
    else if (event->type == SAPP_EVENTTYPE_KEY_DOWN)
    {
        if (event->key_code == SAPP_KEYCODE_R)
        {
            vkDeviceWaitIdle(Core.LogicalDevice);

            char CurrentWorkingDirectory[256];
            GetCurrentDirectoryA(ib_arrayCount(CurrentWorkingDirectory), CurrentWorkingDirectory);
            char shaderCompilation[1024];
            snprintf(shaderCompilation, ib_arrayCount(shaderCompilation), "py %s/../Python/compile_voxel_game_assets.py -only_shaders=True\n", CurrentWorkingDirectory);
            printf("Running: %s\n", shaderCompilation);
            system(shaderCompilation);

            loadShaders();
        }
        else if (event->key_code == SAPP_KEYCODE_P)
        {
            Pause = !Pause;
        }
        else if (event->key_code == SAPP_KEYCODE_F)
        {
            FreezeDebugGeo = !FreezeDebugGeo;
        }
    }
    else if (event->type == SAPP_EVENTTYPE_MOUSE_DOWN)
    {
        CursorPos.x = (uint32_t)event->mouse_x;
        CursorPos.y = (int32_t)event->mouse_y;
        MouseDown = true;
    }
    else if (event->type == SAPP_EVENTTYPE_MOUSE_UP)
    {
        MouseDown = false;
    }
    if (event->type == SAPP_EVENTTYPE_MOUSE_MOVE && MouseDown)
    {
        CursorPos.x = (uint32_t)event->mouse_x;
        CursorPos.y = (int32_t)event->mouse_y;
    }
}

sapp_desc sokol_main(int argc, char* argv[]) {
    test_bitstream();

    return (sapp_desc) {
        .init_cb = &init,
        .frame_cb = &update,
        .cleanup_cb = &kill,
        .event_cb = &events,
        .win32.console_attach = true,
        .window_title = "Voxel Game"
    };
}
