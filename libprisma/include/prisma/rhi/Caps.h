#pragma once

#include <cstdint>

namespace prisma
{

struct Caps
{
    bool gles = false;
    std::uint32_t versionMajor = 0;
    std::uint32_t versionMinor = 0;
    // The graphics card as its driver names it; browsers may hide it.
    char deviceName[256] = {};
    char deviceVendor[64] = {};
    // Drawing is done by the CPU (llvmpipe, SwiftShader, WARP).
    bool softwareDevice = false;
    // gl_FragCoord.y of the window counts from the top; false: from the bottom. In a texture it
    // counts from the bottom of clip space on every backend.
    bool windowFragCoordFromTop = false;
    bool compute = false;
    bool geometryShaders = false;
    bool tessellation = false;
    bool multipleWindows = false;
    bool indirectDraw = false;
    // drawIndirectCount and drawIndexedIndirectCount.
    bool indirectCount = false;
    bool baseVertex = false;
    bool baseInstance = false;
    bool transformFeedback = false;
    bool storageBuffersInGraphics = false;
    // storageWritesInGraphics: fragment shaders may write storage buffers and images.
    // storageWritesInVertexStages: vertex, tessellation and geometry shaders too.
    bool storageWritesInGraphics = false;
    bool storageWritesInVertexStages = false;
    bool debugOutput = false;
    bool floatColorTargets = false;
    bool halfFloatColorTargets = false;
    bool floatLinearFiltering = false;
    bool wireframe = false;
    bool independentBlend = false;
    bool textureBC = false;
    bool textureETC2 = false;
    bool textureASTC = false;
    bool cubeArrays = false;
    // Textures with several samples may be kTextureSampled: shaders read them through
    // sampler2DMS and texelFetch.
    bool sampledMultisample = false;
    bool compressedTextureCopy = false;
    bool occlusionQueries = false;
    // QueryType::Samples.
    bool sampleQueries = false;
    bool timerQueries = false;
    // Compiled pipelines can be kept between runs through DriverDesc::blobCache.
    bool pipelineCache = false;
    // Shaders may read textures and samplers by index (Driver::bindlessIndex) from descriptor
    // set 4: binding 0 holds every texture, of any type, binding 1 every sampler. Vulkan only.
    bool bindless = false;
    std::uint32_t maxBindlessTextures = 0;
    std::uint32_t maxBindlessSamplers = 0;
    // Shaders may read and write buffers through Driver::bufferAddress
    // (GL_EXT_buffer_reference). Vulkan only.
    bool bufferAddress = false;
    // kTextureTransient render targets take no memory.
    bool memorylessTargets = false;
    // Driver::createTextureView.
    bool textureViews = false;
    // Driver::createCommandList: commands recorded on several threads, and on compute and
    // transfer lists. asyncCompute and asyncTransfer: those lists run on queues of their own,
    // beside the graphics work; without them they run on the graphics queue, in order.
    bool commandLists = false;
    // Driver::memoryUsage gives the budget the system grants the application; without it the
    // budget is an estimate from the size of the memory, or 0 when unknown.
    bool memoryBudget = false;
    // TextureDesc::alias shares memory; without it the texture gets its own.
    bool memoryAliasing = false;
    // PipelineDesc::depthClamp, depthBiasClamp and minSampleShading.
    bool depthClamp = false;
    bool depthBiasClamp = false;
    bool sampleShading = false;
    // BlendFactor::Src1Color and the other second-output factors.
    bool dualSourceBlend = false;
    // Task and mesh shaders; drawMesh takes at most maxMeshGroups groups in each dimension.
    bool meshShaders = false;
    std::uint32_t maxMeshGroups = 0;
    // Acceleration structures read by ray queries in any shader stage.
    bool rayQuery = false;
    bool asyncCompute = false;
    bool asyncTransfer = false;
    std::uint32_t maxTextureSize = 0;
    std::uint32_t maxCubeTextureSize = 0;
    std::uint32_t max3DTextureSize = 0;
    std::uint32_t maxArrayLayers = 0;
    // Texture slots run from 0 to maxTextureBindings - 1; a pipeline samples at most
    // maxStageTextures of them in one shader stage.
    std::uint32_t maxTextureBindings = 0;
    std::uint32_t maxStageTextures = 0;
    std::uint32_t maxUniformBindings = 0;
    std::uint32_t maxStageUniformBlocks = 0;
    std::uint32_t maxUniformBlockSize = 0;
    std::uint32_t maxVertexStride = 0;
    std::uint32_t maxColorTargets = 0;
    std::uint32_t maxSamples = 1;
    std::uint32_t maxPatchControlPoints = 0;
    std::uint32_t uniformBufferOffsetAlignment = 1;
    std::uint32_t storageBufferOffsetAlignment = 1;
    std::uint32_t maxComputeStorageBuffers = 0;
    std::uint32_t maxComputeStorageTextures = 0;
    std::uint32_t maxComputeInvocations = 0;
    // storage buffers and storage textures one compute shader can use together
    std::uint32_t maxComputeOutputResources = 0;
    float maxAnisotropy = 1.0f;
};

} // namespace prisma
