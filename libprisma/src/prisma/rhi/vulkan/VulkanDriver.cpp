#include "prisma/rhi/Driver.h"
#include "prisma/rhi/Format.h"
#include "prisma/rhi/HandleCast.h"
#include "prisma/rhi/vulkan/PointCoord.h"
#include "prisma/rhi/vulkan/StorageWrites.h"
#include "prisma/rhi/vulkan/VulkanFunctions.h"
#include "prisma/rhi/vulkan/VulkanMemory.h"

#include <ct/hashmap.hpp>
#include <ct/thread.hpp>
#include <ct/threadpool.hpp>
#include <ct/vector.hpp>

#include <stdio.h>
#include <string.h>

namespace prisma
{

namespace
{

const std::uint32_t kFramesInFlight = 2;
const std::uint32_t kBindlessTextureCapacity = 500000;
const std::uint32_t kBindlessSamplerCapacity = 256;
const VkDescriptorBindingFlags kBindlessFlags = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
                                                VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                                VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
// Frames without a new pipeline before the pipeline cache is handed to the application: the first
// frames of a scene create pipelines frame after frame, and saving inside that burst would only
// mean saving again.
const std::uint32_t kPipelineCacheQuietFrames = 120;
const unsigned kPipelineThreads = 4;
const char kPipelineCacheKey[] = "prisma.vulkan.VkPipelineCache";
const std::uint64_t kStagingBudget = 64u * 1024u * 1024u;
const char* const kValidationLayer = "VK_LAYER_KHRONOS_validation";

struct Recording;

struct Frame
{
    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    VkFence inFlight = VK_NULL_HANDLE;
    ct::Vector<VkCommandBuffer> mainBuffers;
    std::size_t usedMain = 0;
    ct::Vector<Recording*> lists;
    std::size_t usedLists = 0;
    std::uint64_t queueValues[3] = {};
};

struct SwapchainImage
{
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSemaphore renderFinished = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VulkanAllocation allocation;
};

const std::uint64_t kNeverUsed = UINT64_MAX;
const std::uint64_t kPreparedLifetimeMillis = 30000;

struct BufferVersion
{
    VkBuffer buffer = VK_NULL_HANDLE;
    VulkanAllocation allocation;
    void* mapped = nullptr;
    std::uint64_t lastUsedFrame = kNeverUsed;
    VkDeviceAddress address = 0;
};

struct BufferVersions
{
    BufferVersion& operator[](std::size_t i) { return i == 0 ? first_ : rest_[i - 1]; }
    const BufferVersion& operator[](std::size_t i) const { return i == 0 ? first_ : rest_[i - 1]; }

    void push_back(const BufferVersion& version)
    {
        if (!first_.buffer) first_ = version;
        else
            rest_.push_back(version);
    }

    BufferVersion first_;
    ct::Vector<BufferVersion> rest_;
};

struct VulkanBuffer
{
    enum : std::uint32_t
    {
        kMaxVersions = 256
    };

    VkBufferUsageFlags vkUsage = 0;
    std::uint32_t current = 0;
    std::uint32_t versionCount = 0;
    std::uint32_t size = 0;
    BufferUsage usage = BufferUsage::Vertex;
    IndexFormat indexFormat = IndexFormat::UInt16;
    bool gpuWritten = false;
    // The address of the current version was handed out, so the GPU may reach it unseen.
    mutable bool addressed = false;
    // In the list of buffers the next shader that writes through addresses may write.
    mutable bool listed = false;
    BufferVersions versions;
    // Empty while nothing needs the contents: never written, or replaced since.
    ct::Vector<unsigned char> shadow;
    // End of what was ever written: the bytes past it are still the zeros of creation.
    std::uint32_t written = 0;
    // Set by replaceBuffer: no updates of parts until the whole buffer is written again.
    bool replaced = false;
    bool mapped = false;
    std::uint32_t mapOffset = 0;
    std::uint32_t mapSize = 0;
    BufferVersion mapStaging;
};

struct VulkanShader
{
    VkShaderModule module = VK_NULL_HANDLE;
    // The same shader for pipelines that draw into textures, when it reads gl_PointCoord.
    VkShaderModule textureModule = VK_NULL_HANDLE;
    ShaderStage stage = ShaderStage::Vertex;
    std::uint32_t slotCount[4] = {};
    std::uint32_t slots[4][PipelineDesc::kMaxTextures] = {};
    std::uint32_t pushSize = 0;
    std::uint32_t storageReadOnly = 0;
    std::uint32_t accelerationSlots = 0;
    std::uint32_t boolCount = 0;
    std::uint32_t boolIds[ShaderDesc::kMaxBindings] = {};
    bool bindless = false;
    bool addresses = false;
    bool writesAddresses = false;
};

struct VulkanSpecialization
{
    VkSpecializationMapEntry entries[kMaxSpecializationConstants] = {};
    std::uint32_t data[kMaxSpecializationConstants] = {};
    VkSpecializationInfo info = {};

    const VkSpecializationInfo* fill(const SpecializationConstant* constants, std::uint32_t count,
            const VulkanShader* const* shaders, std::uint32_t shaderCount)
    {
        if (count == 0) return nullptr;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            entries[i].constantID = constants[i].id;
            entries[i].offset = i * 4;
            entries[i].size = 4;
            data[i] = constants[i].u;
            for (std::uint32_t j = 0; j < shaderCount; ++j)
                for (std::uint32_t k = 0; shaders[j] && k < shaders[j]->boolCount; ++k)
                    if (shaders[j]->boolIds[k] == constants[i].id)
                        data[i] = constants[i].u ? VK_TRUE : VK_FALSE;
        }
        info.mapEntryCount = count;
        info.pMapEntries = entries;
        info.dataSize = count * 4;
        info.pData = data;
        return &info;
    }
};

// What vkCreateGraphicsPipelines reads; the structures point at each other, so it never moves.
struct VulkanGraphicsState
{
    VkPipelineShaderStageCreateInfo stages[5] = {};
    VulkanSpecialization specialization;
    VkPipelineTessellationDomainOriginStateCreateInfo domainOrigin = {};
    VkPipelineTessellationStateCreateInfo tessellation = {};
    VkVertexInputBindingDescription bindings[PipelineDesc::kMaxVertexBuffers] = {};
    VkVertexInputAttributeDescription attributes[PipelineDesc::kMaxAttributes] = {};
    VkPipelineVertexInputStateCreateInfo vertexInput = {};
    VkPipelineInputAssemblyStateCreateInfo assembly = {};
    VkPipelineViewportStateCreateInfo viewport = {};
    VkPipelineRasterizationStateCreateInfo raster = {};
    VkPipelineMultisampleStateCreateInfo multisample = {};
    VkPipelineDepthStencilStateCreateInfo depthStencil = {};
    VkFormat colorFormats[TargetFormats::kMaxColors] = {};
    VkPipelineColorBlendAttachmentState blends[TargetFormats::kMaxColors] = {};
    VkPipelineColorBlendStateCreateInfo blend = {};
    VkDynamicState dynamicStates[5] = {};
    VkPipelineDynamicStateCreateInfo dynamic = {};
    VkPipelineRenderingCreateInfo rendering = {};
    VkGraphicsPipelineCreateInfo info = {};

    VulkanGraphicsState() = default;
    VulkanGraphicsState(const VulkanGraphicsState&) = delete;
    VulkanGraphicsState& operator=(const VulkanGraphicsState&) = delete;
};

struct VulkanPendingPipeline
{
    VulkanGraphicsState state;
    bool compute = false;
    VkComputePipelineCreateInfo computeInfo = {};
    VulkanSpecialization computeConstants;
    ct::Vector<char> name;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult result = VK_NOT_READY;
    ct::Atomic<bool> done{ false };
};

// Pipelines with the same shaders and constants, built one after the other: the first one
// leaves the code in the cache, instead of several threads compiling it at once.
struct VulkanPendingGroup
{
    std::uint64_t key = 0;
    ct::Vector<VulkanPendingPipeline*> waiting;
};

struct VulkanPipeline
{
    VulkanPendingPipeline* pending = nullptr;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    TargetFormats targets;
    VkFrontFace frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    std::uint32_t vertexBufferCount = 0;
    VertexBufferLayout vertexBuffers[PipelineDesc::kMaxVertexBuffers];
    std::uint32_t uniformCount = 0;
    std::uint32_t uniformSlots[PipelineDesc::kMaxUniformBlocks] = {};
    VkDescriptorSetLayout textureSetLayout = VK_NULL_HANDLE;
    std::uint32_t textureCount = 0;
    std::uint32_t textureSlots[PipelineDesc::kMaxTextures] = {};
    bool compute = false;
    VkDescriptorSetLayout storageSetLayout = VK_NULL_HANDLE;
    std::uint32_t storageCount = 0;
    std::uint32_t storageSlots[PipelineDesc::kMaxStorageBuffers] = {};
    // Storage slots that every stage declaring them only reads.
    std::uint32_t storageReadOnly = 0;
    VkDescriptorSetLayout imageSetLayout = VK_NULL_HANDLE;
    std::uint32_t imageCount = 0;
    std::uint32_t imageSlots[ComputePipelineDesc::kMaxStorageTextures] = {};
    std::uint32_t pushSize = 0;
    VkShaderStageFlags pushStages = 0;
    bool bindless = false;
    bool addresses = false;
    bool writesAddresses = false;
    bool mesh = false;
    std::uint32_t accelerationSlots = 0;
};

struct ReadSource
{
    VkImage image = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    std::uint32_t layers = 1;
    std::int32_t slice = 0;
    bool fromTexture = false;
    bool swapRedBlue = false;
};

struct VulkanReadback
{
    VkBuffer buffer = VK_NULL_HANDLE;
    VulkanAllocation allocation;
    void* mapped = nullptr;
    std::uint64_t frame = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t bytes = 0;
    // Of the buffer.
    std::uint32_t size = 0;
    bool flip = false;
    bool swapRedBlue = false;
    // Its result was read: the GPU is done with the buffer.
    bool done = false;
};

// The buffers of destroyed readbacks, kept for the next ones of the same size.
constexpr std::size_t kSpareReadbacks = 8;
constexpr std::uint64_t kSpareReadbackBytes = 64 * 1024 * 1024;

struct VulkanWindow
{
    VulkanPlatform platform;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D extent = { 0, 0 };
    ct::Vector<SwapchainImage> images;
    std::uint32_t imageIndex = 0;
    std::uint32_t requestedWidth = 0;
    std::uint32_t requestedHeight = 0;
    bool canRead = false;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImage depthImage = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;
    VkImageLayout depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VulkanAllocation depthAllocation;
    VkSemaphore imageAvailable[kFramesInFlight] = {};
    bool acquired = false;
    bool waited = false;
};

const std::uint32_t kMaxWindows = 8;

struct ImageSlot
{
    TextureHandle texture;
    std::uint32_t mip = 0;
    StorageAccess access = StorageAccess::ReadWrite;
};

// A buffer version or an image mip that the compute pass touched since its last barrier.
struct ComputeAccess
{
    std::uint64_t object = 0;
    std::uint32_t mip = 0;

    bool operator==(const ComputeAccess& other) const
    {
        return object == other.object && mip == other.mip;
    }
};

const std::uint64_t kAnyBuffer = 1;
const ComputeAccess kAnyAccess = { kAnyBuffer, ~0u };
const std::uint32_t kCapabilityPhysicalStorageBufferAddresses = 5347;

const char* vendorName(std::uint32_t id)
{
    switch (id)
    {
        case 0x1002: return "AMD";
        case 0x1010: return "Imagination";
        case 0x106B: return "Apple";
        case 0x10DE: return "NVIDIA";
        case 0x13B5: return "ARM";
        case 0x1414: return "Microsoft";
        case 0x5143: return "Qualcomm";
        case 0x8086: return "Intel";
        case 0x10005: return "Mesa";
        default: return "";
    }
}

bool usesCapability(const std::uint32_t* words, std::uint32_t count, std::uint32_t capability)
{
    const std::uint32_t kOpCapability = 17;
    for (std::uint32_t i = 5; i < count;)
    {
        const std::uint32_t length = words[i] >> 16;
        const std::uint32_t opcode = words[i] & 0xFFFFu;
        if (length == 0) return false;
        if (opcode == kOpCapability && i + 1 < count && words[i + 1] == capability) return true;
        if (opcode != kOpCapability && opcode != 11 && opcode != 10 && opcode != 14) return false;
        i += length;
    }
    return false;
}

// Whether the module may write through a physical storage buffer pointer. Every such write
// takes a value of a pointer type of that class, so any use of one that is not known to only
// read it counts, whichever function or access chain the value came from.
bool writesThroughAddresses(const std::uint32_t* words, std::uint32_t count)
{
    const std::uint32_t kPhysicalStorageBuffer = 5349;
    const std::uint8_t kType = 1;
    const std::uint8_t kValue = 2;
    const std::uint32_t bound = count > 5 ? words[3] : 0;
    if (bound == 0 || bound > 0x400000) return true;
    ct::Vector<std::uint8_t> ids;
    ids.resize(bound);
    memset(ids.data(), 0, bound);
    const auto is = [&](std::uint32_t id, std::uint8_t kind) {
        return id < bound && (ids[id] & kind) != 0;
    };
    bool inFunction = false;
    for (std::uint32_t i = 5; i < count;)
    {
        const std::uint32_t length = words[i] >> 16;
        const std::uint32_t opcode = words[i] & 0xFFFFu;
        if (length == 0 || length > count - i) return true;
        if (opcode == 54) inFunction = true; // OpFunction
        // OpTypePointer, OpTypeUntypedPointerKHR
        if ((opcode == 32 || opcode == 4417) && length >= 3 &&
                words[i + 2] == kPhysicalStorageBuffer && words[i + 1] < bound)
            ids[words[i + 1]] |= kType;
        // Values: what a function computes, OpUndef, OpConstantNull and OpSpecConstantOp.
        else if ((inFunction || opcode == 1 || opcode == 46 || opcode == 52) && length >= 3 &&
                 is(words[i + 1], kType) && words[i + 2] < bound)
            ids[words[i + 2]] |= kValue;
        i += length;
    }
    inFunction = false;
    for (std::uint32_t i = 5; i < count;)
    {
        const std::uint32_t length = words[i] >> 16;
        const std::uint32_t opcode = words[i] & 0xFFFFu;
        std::uint32_t first = 1;
        std::uint32_t end = length;
        if (opcode == 54) inFunction = true;
        switch (opcode)
        {
            // OpStore, OpCopyMemory, OpCopyMemorySized: only the target is written.
            case 62:
            case 63:
            case 64:
                end = length < 2 ? length : 2;
                break;
            case 12: // OpExtInst: the instruction number is a literal
                first = 5;
                break;
            // Only read the pointer, or make another one that is checked where it is used.
            case 1:   // OpUndef
            case 8:   // OpLine
            case 55:  // OpFunctionParameter
            case 57:  // OpFunctionCall
            case 59:  // OpVariable
            case 61:  // OpLoad
            case 65:  // OpAccessChain
            case 66:  // OpInBoundsAccessChain
            case 67:  // OpPtrAccessChain
            case 68:  // OpArrayLength
            case 70:  // OpInBoundsPtrAccessChain
            case 79:  // OpVectorShuffle
            case 80:  // OpCompositeConstruct
            case 81:  // OpCompositeExtract
            case 82:  // OpCompositeInsert
            case 83:  // OpCopyObject
            case 117: // OpConvertPtrToU
            case 120: // OpConvertUToPtr
            case 124: // OpBitcast
            case 169: // OpSelect
            case 227: // OpAtomicLoad
            case 245: // OpPhi
            case 246: // OpLoopMerge
            case 247: // OpSelectionMerge
            case 248: // OpLabel
            case 249: // OpBranch
            case 250: // OpBranchConditional
            case 251: // OpSwitch
            case 254: // OpReturnValue
            case 400: // OpCopyLogical
            case 401: // OpPtrEqual
            case 402: // OpPtrNotEqual
            case 403: // OpPtrDiff
                end = 0;
                break;
            default:
                break;
        }
        for (std::uint32_t w = first; inFunction && w < end; ++w)
            if (is(words[i + w], kValue)) return true;
        i += length;
    }
    return false;
}

struct UniformBinding
{
    BufferHandle handle;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

struct AttachmentView
{
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    VkImageView view = VK_NULL_HANDLE;
};

struct VulkanTexture
{
    enum : std::uint32_t
    {
        kMaxMipViews = 16
    };

    VkImage image = VK_NULL_HANDLE;
    VulkanAllocation allocation;
    VkImageView view = VK_NULL_HANDLE;
    TextureType type = TextureType::Texture2D;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::uint32_t mipLevels = 1;
    std::uint32_t samples = 1;
    bool copyDestination = false;
    TextureFormat format = TextureFormat::RGBA8;
    std::uint32_t usage = 0;
    ct::Vector<AttachmentView> attachmentViews;
    VkImageView mipViews[kMaxMipViews] = {};
    std::uint32_t bindlessIndex = 0;
    std::uint64_t viewFormats = 0;
    std::uint32_t requestedUsage = 0;
    VkImageUsageFlags imageUsage = 0;
    VkImageCreateFlags imageFlags = 0;
    std::uint32_t aliasGroup = 0;
};

// Textures sharing one piece of memory: it is freed with the last of them, and active is the
// image that last took it over.
struct AliasGroup
{
    VulkanAllocation allocation;
    std::uint32_t members = 0;
    VkImage active = VK_NULL_HANDLE;
};

struct PreparedTexture
{
    TextureDesc desc;
    VulkanTexture texture;
    std::uint64_t created = 0;
};

struct PassTarget
{
    VkImage image = VK_NULL_HANDLE;
    VkImageAspectFlags aspect = 0;
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    std::uint32_t layers = 1;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool transient = false;
};

struct VulkanSampler
{
    VkSampler sampler = VK_NULL_HANDLE;
    std::uint32_t bindlessIndex = 0;
};

const std::uint32_t kAllMips = 0xFFFFFFFFu;

struct TextureSlot
{
    TextureHandle texture;
    SamplerHandle sampler;
    std::uint32_t mip = kAllMips;
};

const std::uint32_t kQuerySlots = 4;
const std::uint32_t kPoolQueries = 4096;

struct VulkanQuery
{
    QueryType type = QueryType::Occlusion;
    std::uint32_t slots[kQuerySlots] = {};
    std::uint64_t sequence[kQuerySlots] = {};
    std::uint64_t usedFrame[kQuerySlots] = {};
    bool used[kQuerySlots] = {};
    std::uint32_t next = 0;
    std::int32_t active = -1;
};

struct VulkanAccel
{
    VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
    BufferVersion storage;
    VkDeviceAddress address = 0;
    bool top = false;
    bool built = false;
    std::uint32_t maxInstances = 0;
    VkDeviceSize scratchSize = 0;
    VkDeviceSize updateScratchSize = 0;
    VkBuildAccelerationStructureFlagsKHR flags = 0;
    ct::Vector<RayGeometry> geometries;
};

struct Garbage
{
    std::uint64_t frame = 0;
    VkAccelerationStructureKHR accel = VK_NULL_HANDLE;
    std::uint32_t querySlot = 0;
    std::uint8_t queryKind = 0;
    VkBuffer buffer = VK_NULL_HANDLE;
    VulkanAllocation allocation;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    std::uint32_t bindlessTexture = 0;
    std::uint32_t bindlessSampler = 0;
};

// What a texture set holds: the same bindings with the same views and samplers
// give the same set, whichever pipeline asks.
struct TextureSetKey
{
    std::uint32_t count = 0;
    bool compute = false;
    std::uint32_t slots[PipelineDesc::kMaxTextures];
    VkImageView views[PipelineDesc::kMaxTextures];
    VkSampler samplers[PipelineDesc::kMaxTextures];

    bool operator==(const TextureSetKey& other) const
    {
        if (count != other.count || compute != other.compute) return false;
        for (std::uint32_t i = 0; i < count; ++i)
            if (slots[i] != other.slots[i] || views[i] != other.views[i] ||
                    samplers[i] != other.samplers[i])
                return false;
        return true;
    }

    std::uint64_t hash() const
    {
        std::uint64_t value = count * 2u + (compute ? 1u : 0u);
        for (std::uint32_t i = 0; i < count; ++i)
        {
            value = ct::hash_combine(value, static_cast<std::uint64_t>(slots[i]));
            value = ct::hash_combine(value, reinterpret_cast<std::uint64_t>(views[i]));
            value = ct::hash_combine(value, reinterpret_cast<std::uint64_t>(samplers[i]));
        }
        return value;
    }
};

struct SetLayoutKey
{
    enum : std::uint32_t
    {
        kMaxSlots = 64
    };

    std::uint32_t type = 0;
    std::uint32_t stages = 0;
    std::uint32_t count = 0;
    std::uint32_t slots[kMaxSlots];

    bool operator==(const SetLayoutKey& other) const
    {
        if (type != other.type || stages != other.stages || count != other.count) return false;
        for (std::uint32_t i = 0; i < count; ++i)
            if (slots[i] != other.slots[i]) return false;
        return true;
    }

    std::uint64_t hash() const
    {
        std::uint64_t value = (static_cast<std::uint64_t>(type) << 40) ^
                              (static_cast<std::uint64_t>(stages) << 8) ^ count;
        for (std::uint32_t i = 0; i < count; ++i)
            value = ct::hash_combine(value, static_cast<std::uint64_t>(slots[i]));
        return value;
    }
};

struct PipelineLayoutKey
{
    std::uint32_t count = 0;
    VkDescriptorSetLayout sets[5] = {};
    std::uint32_t pushSize = 0;
    VkShaderStageFlags pushStages = 0;

    bool operator==(const PipelineLayoutKey& other) const
    {
        if (count != other.count || pushSize != other.pushSize ||
                pushStages != other.pushStages)
            return false;
        for (std::uint32_t i = 0; i < count; ++i)
            if (sets[i] != other.sets[i]) return false;
        return true;
    }

    std::uint64_t hash() const
    {
        std::uint64_t value = ct::hash_combine(count, (std::uint64_t(pushSize) << 32) | pushStages);
        for (std::uint32_t i = 0; i < count; ++i)
            value = ct::hash_combine(value, reinterpret_cast<std::uint64_t>(sets[i]));
        return value;
    }
};

std::uint32_t mipSize(std::uint32_t size, std::uint32_t mip)
{
    const std::uint32_t reduced = size >> mip;
    return reduced > 0 ? reduced : 1;
}

std::uint32_t imageLayers(const VulkanTexture& texture)
{
    if (texture.type == TextureType::TextureCube) return 6;
    if (texture.type == TextureType::TextureCubeArray) return texture.depth * 6;
    if (texture.type == TextureType::Texture2DArray) return texture.depth;
    return 1;
}

// A barrier on a 3D image covers every depth slice; with maintenance9 a count of 1 would mean
// one slice, so the whole volume is asked for by name.
std::uint32_t barrierLayers(const VulkanTexture& texture)
{
    return texture.type == TextureType::Texture3D ? VK_REMAINING_ARRAY_LAYERS
                                                  : imageLayers(texture);
}

std::uint32_t layerCount(const VulkanTexture& texture, std::uint32_t mip)
{
    if (texture.type == TextureType::Texture3D) return mipSize(texture.depth, mip);
    return imageLayers(texture);
}

VkImageAspectFlags aspectOf(TextureFormat format)
{
    if (format == TextureFormat::Depth32F) return VK_IMAGE_ASPECT_DEPTH_BIT;
    if (format == TextureFormat::Depth24Stencil8)
        return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    return VK_IMAGE_ASPECT_COLOR_BIT;
}

VkPipelineStageFlags2 layoutStage(VkImageLayout layout)
{
    switch (layout)
    {
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            return VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT |
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        case VK_IMAGE_LAYOUT_GENERAL:
            return VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
            return VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
            return VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
            return VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                   VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        default:
            return VK_PIPELINE_STAGE_2_NONE;
    }
}

VkAccessFlags2 layoutAccess(VkImageLayout layout)
{
    switch (layout)
    {
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            return VK_ACCESS_2_SHADER_READ_BIT;
        case VK_IMAGE_LAYOUT_GENERAL:
            return VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
            return VK_ACCESS_2_TRANSFER_READ_BIT;
        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
            return VK_ACCESS_2_TRANSFER_WRITE_BIT;
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
            return VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
            return VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                   VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        default:
            return 0;
    }
}

std::uint32_t fullMipCount(std::uint32_t width, std::uint32_t height)
{
    std::uint32_t size = width > height ? width : height;
    std::uint32_t levels = 1;
    while (size > 1)
    {
        size >>= 1;
        ++levels;
    }
    return levels;
}

VkSamplerAddressMode toVkAddress(AddressMode mode)
{
    switch (mode)
    {
        case AddressMode::Repeat:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case AddressMode::MirroredRepeat:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case AddressMode::ClampToEdge:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

bool sameTargets(const TargetFormats& a, const TargetFormats& b)
{
    if (a.window != b.window) return false;
    if (a.window) return true;
    if (a.colorCount != b.colorCount || a.depth != b.depth || a.samples != b.samples) return false;
    for (std::uint32_t i = 0; i < a.colorCount; ++i)
        if (a.colors[i] != b.colors[i]) return false;
    return true;
}

bool isCube(TextureType type)
{
    return type == TextureType::TextureCube || type == TextureType::TextureCubeArray;
}

bool validSamples(const TextureDesc& desc, std::uint32_t maxSamples)
{
    if (desc.samples == 1) return true;
    return (desc.samples == 2 || desc.samples == 4 || desc.samples == 8) &&
           desc.samples <= maxSamples && desc.type == TextureType::Texture2D &&
           desc.mipLevels == 1 && (desc.usage & kTextureRenderTarget) &&
           !(desc.usage & kTextureStorage) &&
           !desc.data;
}

VkSampleCountFlagBits toSampleCount(std::uint32_t samples)
{
    if (samples == 2) return VK_SAMPLE_COUNT_2_BIT;
    if (samples == 4) return VK_SAMPLE_COUNT_4_BIT;
    if (samples == 8) return VK_SAMPLE_COUNT_8_BIT;
    return VK_SAMPLE_COUNT_1_BIT;
}

VkFormat toVkFormat(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::None:
            return VK_FORMAT_UNDEFINED;
        case TextureFormat::R8:
            return VK_FORMAT_R8_UNORM;
        case TextureFormat::RG8:
            return VK_FORMAT_R8G8_UNORM;
        case TextureFormat::RGBA8:
            return VK_FORMAT_R8G8B8A8_UNORM;
        case TextureFormat::RGBA8Srgb:
            return VK_FORMAT_R8G8B8A8_SRGB;
        case TextureFormat::RGB10A2:
            return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        case TextureFormat::RGBA16F:
            return VK_FORMAT_R16G16B16A16_SFLOAT;
        case TextureFormat::R11G11B10F:
            return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        case TextureFormat::R16F:
            return VK_FORMAT_R16_SFLOAT;
        case TextureFormat::RG16F:
            return VK_FORMAT_R16G16_SFLOAT;
        case TextureFormat::R32F:
            return VK_FORMAT_R32_SFLOAT;
        case TextureFormat::RG32F:
            return VK_FORMAT_R32G32_SFLOAT;
        case TextureFormat::RGBA32F:
            return VK_FORMAT_R32G32B32A32_SFLOAT;
        case TextureFormat::R32UInt:
            return VK_FORMAT_R32_UINT;
        case TextureFormat::RGBA32UInt:
            return VK_FORMAT_R32G32B32A32_UINT;
        case TextureFormat::Depth32F:
            return VK_FORMAT_D32_SFLOAT;
        case TextureFormat::Depth24Stencil8:
            return VK_FORMAT_D24_UNORM_S8_UINT;
        case TextureFormat::BC1:
            return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case TextureFormat::BC1Srgb:
            return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
        case TextureFormat::BC2:
            return VK_FORMAT_BC2_UNORM_BLOCK;
        case TextureFormat::BC2Srgb:
            return VK_FORMAT_BC2_SRGB_BLOCK;
        case TextureFormat::BC3:
            return VK_FORMAT_BC3_UNORM_BLOCK;
        case TextureFormat::BC3Srgb:
            return VK_FORMAT_BC3_SRGB_BLOCK;
        case TextureFormat::BC4:
            return VK_FORMAT_BC4_UNORM_BLOCK;
        case TextureFormat::BC5:
            return VK_FORMAT_BC5_UNORM_BLOCK;
        case TextureFormat::BC6H:
            return VK_FORMAT_BC6H_UFLOAT_BLOCK;
        case TextureFormat::BC7:
            return VK_FORMAT_BC7_UNORM_BLOCK;
        case TextureFormat::BC7Srgb:
            return VK_FORMAT_BC7_SRGB_BLOCK;
        case TextureFormat::ETC2RGB8:
            return VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK;
        case TextureFormat::ETC2RGB8Srgb:
            return VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK;
        case TextureFormat::ETC2RGBA8:
            return VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK;
        case TextureFormat::ETC2RGBA8Srgb:
            return VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK;
        case TextureFormat::EACR11:
            return VK_FORMAT_EAC_R11_UNORM_BLOCK;
        case TextureFormat::EACRG11:
            return VK_FORMAT_EAC_R11G11_UNORM_BLOCK;
        case TextureFormat::ASTC4x4:
            return VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
        case TextureFormat::ASTC4x4Srgb:
            return VK_FORMAT_ASTC_4x4_SRGB_BLOCK;
        case TextureFormat::ASTC6x6:
            return VK_FORMAT_ASTC_6x6_UNORM_BLOCK;
        case TextureFormat::ASTC6x6Srgb:
            return VK_FORMAT_ASTC_6x6_SRGB_BLOCK;
        case TextureFormat::ASTC8x8:
            return VK_FORMAT_ASTC_8x8_UNORM_BLOCK;
        case TextureFormat::ASTC8x8Srgb:
            return VK_FORMAT_ASTC_8x8_SRGB_BLOCK;
    }
    return VK_FORMAT_UNDEFINED;
}

VkFormat toVkFormat(VertexFormat format)
{
    switch (format)
    {
        case VertexFormat::Float1:
            return VK_FORMAT_R32_SFLOAT;
        case VertexFormat::Float2:
            return VK_FORMAT_R32G32_SFLOAT;
        case VertexFormat::Float3:
            return VK_FORMAT_R32G32B32_SFLOAT;
        case VertexFormat::Float4:
            return VK_FORMAT_R32G32B32A32_SFLOAT;
        case VertexFormat::Half2:
            return VK_FORMAT_R16G16_SFLOAT;
        case VertexFormat::Half4:
            return VK_FORMAT_R16G16B16A16_SFLOAT;
        case VertexFormat::UByte4Norm:
            return VK_FORMAT_R8G8B8A8_UNORM;
        case VertexFormat::Byte4Norm:
            return VK_FORMAT_R8G8B8A8_SNORM;
        case VertexFormat::UShort2Norm:
            return VK_FORMAT_R16G16_UNORM;
        case VertexFormat::UShort4Norm:
            return VK_FORMAT_R16G16B16A16_UNORM;
        case VertexFormat::Short2Norm:
            return VK_FORMAT_R16G16_SNORM;
        case VertexFormat::Short4Norm:
            return VK_FORMAT_R16G16B16A16_SNORM;
        case VertexFormat::Int1010102Norm:
            return VK_FORMAT_A2B10G10R10_SNORM_PACK32;
        case VertexFormat::UByte4:
            return VK_FORMAT_R8G8B8A8_UINT;
        case VertexFormat::UShort4:
            return VK_FORMAT_R16G16B16A16_UINT;
        case VertexFormat::UInt1:
            return VK_FORMAT_R32_UINT;
        case VertexFormat::UInt2:
            return VK_FORMAT_R32G32_UINT;
        case VertexFormat::UInt3:
            return VK_FORMAT_R32G32B32_UINT;
        case VertexFormat::UInt4:
            return VK_FORMAT_R32G32B32A32_UINT;
    }
    return VK_FORMAT_UNDEFINED;
}

VkPrimitiveTopology toVkTopology(Topology topology)
{
    switch (topology)
    {
        case Topology::Triangles:
            return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        case Topology::TriangleStrip:
            return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        case Topology::Lines:
            return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
        case Topology::LineStrip:
            return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
        case Topology::Points:
            return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
        case Topology::LinesAdjacency:
            return VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY;
        case Topology::LineStripAdjacency:
            return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY;
        case Topology::TrianglesAdjacency:
            return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY;
        case Topology::TriangleStripAdjacency:
            return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY;
        case Topology::Patches:
            return VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
    }
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

VkStencilOp toVkStencilOp(StencilOp op)
{
    switch (op)
    {
        case StencilOp::Keep:
            return VK_STENCIL_OP_KEEP;
        case StencilOp::Zero:
            return VK_STENCIL_OP_ZERO;
        case StencilOp::Replace:
            return VK_STENCIL_OP_REPLACE;
        case StencilOp::IncrementClamp:
            return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
        case StencilOp::DecrementClamp:
            return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
        case StencilOp::Invert:
            return VK_STENCIL_OP_INVERT;
        case StencilOp::IncrementWrap:
            return VK_STENCIL_OP_INCREMENT_AND_WRAP;
        case StencilOp::DecrementWrap:
            return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    }
    return VK_STENCIL_OP_KEEP;
}

VkBlendOp toVkBlendOp(BlendOp op)
{
    switch (op)
    {
        case BlendOp::Add:
            return VK_BLEND_OP_ADD;
        case BlendOp::Subtract:
            return VK_BLEND_OP_SUBTRACT;
        case BlendOp::ReverseSubtract:
            return VK_BLEND_OP_REVERSE_SUBTRACT;
        case BlendOp::Min:
            return VK_BLEND_OP_MIN;
        case BlendOp::Max:
            return VK_BLEND_OP_MAX;
    }
    return VK_BLEND_OP_ADD;
}

VkCompareOp toVkCompare(CompareOp op)
{
    switch (op)
    {
        case CompareOp::Never:
            return VK_COMPARE_OP_NEVER;
        case CompareOp::Less:
            return VK_COMPARE_OP_LESS;
        case CompareOp::Equal:
            return VK_COMPARE_OP_EQUAL;
        case CompareOp::LessEqual:
            return VK_COMPARE_OP_LESS_OR_EQUAL;
        case CompareOp::Greater:
            return VK_COMPARE_OP_GREATER;
        case CompareOp::NotEqual:
            return VK_COMPARE_OP_NOT_EQUAL;
        case CompareOp::GreaterEqual:
            return VK_COMPARE_OP_GREATER_OR_EQUAL;
        case CompareOp::Always:
            return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_LESS;
}

VkBlendFactor toVkBlendFactor(BlendFactor factor)
{
    switch (factor)
    {
        case BlendFactor::Zero:
            return VK_BLEND_FACTOR_ZERO;
        case BlendFactor::One:
            return VK_BLEND_FACTOR_ONE;
        case BlendFactor::SrcColor:
            return VK_BLEND_FACTOR_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case BlendFactor::SrcAlpha:
            return VK_BLEND_FACTOR_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstColor:
            return VK_BLEND_FACTOR_DST_COLOR;
        case BlendFactor::OneMinusDstColor:
            return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case BlendFactor::DstAlpha:
            return VK_BLEND_FACTOR_DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha:
            return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case BlendFactor::ConstantColor:
            return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case BlendFactor::OneMinusConstantColor:
            return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case BlendFactor::SrcAlphaSaturate:
            return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case BlendFactor::Src1Color:
            return VK_BLEND_FACTOR_SRC1_COLOR;
        case BlendFactor::OneMinusSrc1Color:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR;
        case BlendFactor::Src1Alpha:
            return VK_BLEND_FACTOR_SRC1_ALPHA;
        case BlendFactor::OneMinusSrc1Alpha:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
    }
    return VK_BLEND_FACTOR_ONE;
}

const std::uint32_t kUniformSlotCount = 16;
const std::uint32_t kGraphicsStages = 6;
const std::uint32_t kRaySet = 5;
const std::uint32_t kMaxSegments = 255;
const std::uint32_t kMaxListWaits = 8;

struct FramePools
{
    ct::Vector<VkDescriptorPool> pools;
    std::size_t current = 0;
};

// What is bound in a command list, and its open pass.
struct RecordingState
{
    bool passActive_ = false;
    bool passSkipped_ = false;
    bool computeActive_ = false;
    ct::Vector<ImageSlot> generalImages_;
    ct::Vector<ComputeAccess> computeWrites_;
    ct::Vector<ComputeAccess> computeReads_;
    bool storageUsedInPass_ = false;
    bool bindlessDirty_ = true;
    bool accelerationDirty_ = true;
    AccelerationStructureHandle accelerations_[kMaxAccelerationStructures];
    bool storageDirty_ = true;
    bool imageDirty_ = true;
    UniformBinding storageBindings_[PipelineDesc::kMaxStorageBuffers];
    ImageSlot imageBindings_[ComputePipelineDesc::kMaxStorageTextures];
    TargetFormats passFormats_;
    std::uint32_t passWidth_ = 0;
    std::uint32_t passHeight_ = 0;
    std::uint32_t openLabels_ = 0;
    PipelineHandle pipeline_;
    VkPipeline boundPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout boundLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout pushLayout_ = VK_NULL_HANDLE;
    std::uint32_t pushData_[kMaxPushConstantSize / 4] = {};
    BufferHandle vertexBuffers_[PipelineDesc::kMaxVertexBuffers];
    std::uint32_t vertexOffsets_[PipelineDesc::kMaxVertexBuffers] = {};
    BufferHandle indexBuffer_;
    bool vertexDirty_ = true;
    bool indexDirty_ = true;
    bool uniformDirty_ = true;
    UniformBinding uniformBindings_[kUniformSlotCount];
    VkDescriptorSet lastSet_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout lastSetLayout_ = VK_NULL_HANDLE;
    VkBuffer lastSetBuffers_[PipelineDesc::kMaxUniformBlocks] = {};
    std::uint32_t lastSetRanges_[PipelineDesc::kMaxUniformBlocks] = {};
    VkDescriptorSet lastStorageSet_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout lastStorageSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorBufferInfo lastStorageInfos_[PipelineDesc::kMaxStorageBuffers] = {};
    TextureSlot textureBindings_[PipelineDesc::kMaxTextures];
    bool textureDirty_ = true;
    VkDescriptorSet lastTextureSet_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout lastTextureSetLayout_ = VK_NULL_HANDLE;
    VkImageView lastViews_[PipelineDesc::kMaxTextures] = {};
    VkSampler lastSamplers_[PipelineDesc::kMaxTextures] = {};
    bool occlusionActive_ = false;
    QueryHandle openOcclusion_;
    bool passOffscreen_ = false;
    PassTarget passTargets_[RenderPassDesc::kMaxColorTargets * 2 + 2];
    std::uint32_t passTargetCount_ = 0;
};

// A command list: its command buffer and RecordingState. The frame's own list is one Recording
// kept across frames; every other list is one of a frame's, reused frame after frame.
struct Recording : RecordingState
{
    const void* owner = nullptr;
    Queue queue = Queue::Graphics;
    bool implicit = false;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer buffer = VK_NULL_HANDLE;
    VkCommandBuffer commands_ = VK_NULL_HANDLE;
    FramePools ownPools;
    FramePools* pools = nullptr;
    std::uint32_t segment = 0;
    std::uint32_t epoch = 0;
    ct::Atomic<int> users;
};

// One command buffer in the frame's submission order.
struct Segment
{
    Recording* list = nullptr;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    Queue queue = Queue::Graphics;
    std::uint32_t waitCount = 0;
    std::uint32_t waits[kMaxListWaits] = {};
    bool window = false;
    std::uint64_t value = 0;
};

thread_local Recording* tlsRecording = nullptr;
thread_local std::uint32_t tlsEpoch = 0;
// Its address tells the threads apart.
thread_local char tlsThreadMark = 0;

// Lists record on several threads at once and every draw marks the buffers it uses: the
// same value, written without a lock.
inline void markUsed(std::uint64_t& frame, std::uint64_t value)
{
#if defined(_MSC_VER)
    frame = value;
#else
    __atomic_store_n(&frame, value, __ATOMIC_RELAXED);
#endif
}

// VulkanBuffer::gpuWritten is set by lists on several threads while bufferAddress reads it.
inline void markWritten(bool& written)
{
#if defined(_MSC_VER)
    written = true;
#else
    __atomic_store_n(&written, true, __ATOMIC_RELAXED);
#endif
}

inline bool isWritten(const bool& written)
{
#if defined(_MSC_VER)
    return written;
#else
    return __atomic_load_n(&written, __ATOMIC_RELAXED);
#endif
}

// Locks only while other threads may record: the frame has command lists.
class SharedLock
{
public:
    SharedLock(ct::Mutex& mutex, bool shared)
            : mutex_(shared ? &mutex : nullptr)
    {
        if (mutex_) mutex_->lock();
    }
    ~SharedLock()
    {
        if (mutex_) mutex_->unlock();
    }
    SharedLock(const SharedLock&) = delete;
    SharedLock& operator=(const SharedLock&) = delete;

private:
    ct::Mutex* mutex_;
};

class VulkanDriver final : public Driver, private VulkanFunctions
{
public:
    VulkanDriver(const VulkanPlatform& platform, void (*log)(const char*), const BlobCache& blobs)
            : platform_(platform),
              log_(log),
              blobs_(blobs)
    {
    }

    ~VulkanDriver() override
    {
        if (device_)
        {
            waitForPending();
            delete pipelineThreads_;
            vkDeviceWaitIdle(device_);
            if (pipelinesCreated_ > 0) savePipelineCache();
            if (pipelineCache_) vkDestroyPipelineCache(device_, pipelineCache_, nullptr);
            for (VulkanWindow* extra: swapchains_) destroyWindow(extra);
            for (VulkanPipeline& pipeline: pipelines_)
                vkDestroyPipeline(device_, pipeline.pipeline, nullptr);
            for (auto entry = pipelineLayouts_.begin(); entry != pipelineLayouts_.end(); ++entry)
                vkDestroyPipelineLayout(device_, entry->value, nullptr);
            for (auto entry = setLayouts_.begin(); entry != setLayouts_.end(); ++entry)
                vkDestroyDescriptorSetLayout(device_, entry->value, nullptr);
            for (VulkanReadback& readback: readbacks_)
            {
                vkDestroyBuffer(device_, readback.buffer, nullptr);
                memory_.free(readback.allocation);
            }
            for (VulkanReadback& readback: spareReadbacks_)
            {
                vkDestroyBuffer(device_, readback.buffer, nullptr);
                memory_.free(readback.allocation);
            }
            trimPrepared(true);
            for (VulkanTexture& texture: textures_)
            {
                for (size_t i = 0; i < texture.attachmentViews.size(); ++i)
                    vkDestroyImageView(device_, texture.attachmentViews[i].view, nullptr);
                for (std::uint32_t i = 0; i < VulkanTexture::kMaxMipViews; ++i)
                    if (texture.mipViews[i])
                        vkDestroyImageView(device_, texture.mipViews[i], nullptr);
                vkDestroyImageView(device_, texture.view, nullptr);
                if (!lastOwner(texture.image)) continue;
                vkDestroyImage(device_, texture.image, nullptr);
                if (releaseMemory(texture)) memory_.free(texture.allocation);
            }
            for (VulkanSampler& sampler: samplers_)
                vkDestroySampler(device_, sampler.sampler, nullptr);
            for (VulkanAccel& accel: accels_)
            {
                destroyAccel_(device_, accel.handle, nullptr);
                vkDestroyBuffer(device_, accel.storage.buffer, nullptr);
                memory_.free(accel.storage.allocation);
            }
            for (VulkanShader& shader: shaders_)
            {
                vkDestroyShaderModule(device_, shader.module, nullptr);
                vkDestroyShaderModule(device_, shader.textureModule, nullptr);
            }
            for (VulkanBuffer& buffer: buffers_)
            {
                for (std::uint32_t i = 0; i < buffer.versionCount; ++i)
                {
                    vkDestroyBuffer(device_, buffer.versions[i].buffer, nullptr);
                    memory_.free(buffer.versions[i].allocation);
                }
            }
            collectGarbage(true);
            destroySwapchain();
            for (std::uint32_t i = 0; i < kFramesInFlight; ++i)
            {
                if (frames_[i].imageAvailable)
                    vkDestroySemaphore(device_, frames_[i].imageAvailable, nullptr);
                if (frames_[i].inFlight) vkDestroyFence(device_, frames_[i].inFlight, nullptr);
                destroyLists(frames_[i]);
            }
            for (VkSemaphore timeline: timelines_)
                if (timeline) vkDestroySemaphore(device_, timeline, nullptr);
            for (std::uint32_t i = 0; i < kFramesInFlight; ++i)
                for (std::size_t p = 0; p < descriptorPools_[i].pools.size(); ++p)
                    vkDestroyDescriptorPool(device_, descriptorPools_[i].pools[p], nullptr);
            if (textureSetPool_) vkDestroyDescriptorPool(device_, textureSetPool_, nullptr);
            if (bindlessPool_) vkDestroyDescriptorPool(device_, bindlessPool_, nullptr);
            if (bindlessLayout_) vkDestroyDescriptorSetLayout(device_, bindlessLayout_, nullptr);
            if (rayLayout_) vkDestroyDescriptorSetLayout(device_, rayLayout_, nullptr);
            if (emptyLayout_) vkDestroyDescriptorSetLayout(device_, emptyLayout_, nullptr);
            if (occlusionPool_) vkDestroyQueryPool(device_, occlusionPool_, nullptr);
            if (timePool_) vkDestroyQueryPool(device_, timePool_, nullptr);
            if (commandPool_) vkDestroyCommandPool(device_, commandPool_, nullptr);
            memory_.shutdown();
            vkDestroyDevice(device_, nullptr);
        }
        if (window_->surface) vkDestroySurfaceKHR(instance_, window_->surface, nullptr);
        if (messenger_) destroyMessenger(instance_, messenger_);
        if (instance_) vkDestroyInstance(instance_, nullptr);
    }

    DriverError init(bool debug, bool asyncQueues, ColorSpace colorSpace)
    {
        asyncQueues_ = asyncQueues;
        requestedColorSpace_ = colorSpace;
        if (!loadLoader())
        {
            log("Vulkan: this machine has no Vulkan loader");
            return DriverError::LoaderFailed;
        }
        if (!createInstance(debug)) return DriverError::ContextFailed;
        mainWindow_.platform = platform_;

        offscreen_ = !platform_.createSurface;
        if (!offscreen_)
        {
            std::uint64_t surface = 0;
            if (!platform_.createSurface(platform_.user, instance_, &surface))
            {
                log("Vulkan: the platform could not create a surface");
                return DriverError::ContextFailed;
            }
            window_->surface = (VkSurfaceKHR) surface;
        }

        if (!pickPhysicalDevice()) return DriverError::VersionTooLow;
        if (!createDevice()) return DriverError::ContextFailed;
        createPipelineCache();
        caps_.pipelineCache = pipelineCache_ != VK_NULL_HANDLE;
        if (!createFrames() || !createDescriptorPools() || !createQueryPools() ||
                !createBindlessSet())
            return DriverError::ContextFailed;
        rebuildSwapchain();
        return DriverError::None;
    }

    // Whether data is a pipeline cache written by this device and driver. The spec has a driver
    // ignore anything else, but not every driver does.
    bool compatiblePipelineCache(const ct::Vector<unsigned char>& data) const
    {
        if (data.size() < sizeof(VkPipelineCacheHeaderVersionOne)) return false;
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
        VkPipelineCacheHeaderVersionOne header;
        memcpy(&header, data.data(), sizeof(header));
        return header.headerSize == sizeof(VkPipelineCacheHeaderVersionOne) &&
               header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
               header.vendorID == properties.vendorID && header.deviceID == properties.deviceID &&
               memcmp(header.pipelineCacheUUID, properties.pipelineCacheUUID, VK_UUID_SIZE) == 0;
    }

    void createPipelineCache()
    {
        ct::Vector<unsigned char> initial;
        if (blobs_.retrieve)
        {
            unsigned char probe = 0;
            const std::size_t size = blobs_.retrieve(blobs_.user, kPipelineCacheKey,
                    sizeof(kPipelineCacheKey), &probe, 0);
            if (size > 0)
            {
                initial.resize(size);
                if (blobs_.retrieve(blobs_.user, kPipelineCacheKey, sizeof(kPipelineCacheKey),
                            initial.data(), size) != size)
                    initial.clear();
            }
            if (!compatiblePipelineCache(initial)) initial.clear();
        }
        VkPipelineCacheCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
        info.initialDataSize = initial.size();
        info.pInitialData = initial.data();
        VkResult result = vkCreatePipelineCache(device_, &info, nullptr, &pipelineCache_);
        if (result != VK_SUCCESS && !initial.empty())
        {
            info.initialDataSize = 0;
            info.pInitialData = nullptr;
            result = vkCreatePipelineCache(device_, &info, nullptr, &pipelineCache_);
            initial.clear();
        }
        if (result != VK_SUCCESS) pipelineCache_ = VK_NULL_HANDLE;
        savedCacheSize_ = initial.size();
    }

    void savePipelineCache() override
    {
        savedPipelines_ = pipelinesCreated_;
        quietFrames_ = 0;
        if (!blobs_.insert || !pipelineCache_) return;
        std::size_t size = 0;
        if (vkGetPipelineCacheData(device_, pipelineCache_, &size, nullptr) != VK_SUCCESS ||
                size == 0 || size == savedCacheSize_)
            return;
        ct::Vector<unsigned char> data;
        data.resize(size);
        if (vkGetPipelineCacheData(device_, pipelineCache_, &size, data.data()) != VK_SUCCESS)
            return;
        blobs_.insert(blobs_.user, kPipelineCacheKey, sizeof(kPipelineCacheKey), data.data(), size);
        savedCacheSize_ = size;
    }

    DriverType type() const override { return DriverType::Vulkan; }
    const Caps& caps() const override { return caps_; }

    BufferHandle createBuffer(const BufferDesc& desc) override
    {
        if (desc.size == 0) return BufferHandle();

        VulkanBuffer buffer;
        buffer.size = desc.size;
        buffer.usage = desc.usage;
        buffer.indexFormat = desc.indexFormat;
        switch (desc.usage)
        {
            case BufferUsage::Vertex:
                buffer.vkUsage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
                break;
            case BufferUsage::Index:
                buffer.vkUsage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
                break;
            case BufferUsage::Uniform:
                buffer.vkUsage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
                break;
            case BufferUsage::Storage:
                buffer.vkUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                                 VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
                break;
            case BufferUsage::Indirect:
                buffer.vkUsage = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
                break;
        }
        buffer.vkUsage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (caps_.bufferAddress) buffer.vkUsage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        if (caps_.rayQuery &&
                (desc.usage == BufferUsage::Vertex || desc.usage == BufferUsage::Index ||
                        desc.usage == BufferUsage::Storage))
            buffer.vkUsage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
        const bool visible = desc.update != BufferUpdate::Static;
        if (!createVersion(buffer, desc.debugName, visible)) return BufferHandle();
        buffer.gpuWritten = !visible;
        if (visible && desc.data)
        {
            buffer.shadow.resize(desc.size);
            memcpy(buffer.shadow.data(), desc.data, desc.size);
            memcpy(buffer.versions[0].mapped, desc.data, desc.size);
            buffer.written = desc.size;
        }
        else if (visible)
            memset(buffer.versions[0].mapped, 0, desc.size);
        if (desc.data && !visible)
        {
            const VkBuffer staging = stagingBuffer(desc.data, desc.size);
            if (staging)
            {
                VkCommandBuffer commands = transferCommands();
                VkBufferCopy region = {};
                region.size = desc.size;
                vkCmdCopyBuffer(commands, staging, buffer.versions[0].buffer, 1, &region);
                transferBarrier(commands);
                stagingUsed(desc.size);
            }
        }
        return handleCast<BufferHandle>(buffers_.insert(buffer));
    }

    PipelineHandle createComputePipeline(const ComputePipelineDesc& desc) override
    {
        return makeCompute(desc, nullptr);
    }

    PipelineHandle createComputePipelineDeferred(const ComputePipelineDesc& desc) override
    {
        if (!ct::Thread::kAvailable) return createComputePipeline(desc);
        VulkanPendingPipeline* pending = new VulkanPendingPipeline();
        pending->compute = true;
        const PipelineHandle handle = makeCompute(desc, pending);
        if (!handle.valid()) delete pending;
        return handle;
    }

    PipelineHandle makeCompute(const ComputePipelineDesc& desc, VulkanPendingPipeline* pending)
    {
        const VulkanShader* shader = shaders_.get(handleCast<ShaderSlot>(desc.shader));
        bool valid = shader && shader->stage == ShaderStage::Compute &&
                     desc.uniformBlockCount <= ComputePipelineDesc::kMaxUniformBlocks &&
                     desc.textureCount <= ComputePipelineDesc::kMaxTextures &&
                     desc.storageBufferCount <= caps_.maxComputeStorageBuffers &&
                     desc.storageTextureCount <= caps_.maxComputeStorageTextures;
        for (std::uint32_t i = 0; valid && i < desc.uniformBlockCount; ++i)
            if (desc.uniformBlocks[i].slot >= kMaxUniformSlots) valid = false;
        for (std::uint32_t i = 0; valid && i < desc.textureCount; ++i)
            if (desc.textures[i].slot >= kMaxTextureSlots) valid = false;
        for (std::uint32_t i = 0; valid && i < desc.storageBufferCount; ++i)
            if (desc.storageBuffers[i].slot >= ComputePipelineDesc::kMaxStorageBuffers)
                valid = false;
        valid = valid && bindingsFit(desc, caps_) &&
                specializationFits(desc.specializationConstants, desc.specializationConstantCount);
        for (std::uint32_t i = 0; valid && i < desc.storageTextureCount; ++i)
            if (desc.storageTextures[i].slot >= ComputePipelineDesc::kMaxStorageTextures)
                valid = false;
        if (!valid)
        {
            log("createComputePipeline: invalid shader, or too many bindings or specialization "
                "constants");
            return PipelineHandle();
        }

        slotOverflow_ = false;
        VulkanPipeline pipeline;
        pipeline.compute = true;
        pipeline.uniformCount = desc.uniformBlockCount;
        for (std::uint32_t i = 0; i < desc.uniformBlockCount; ++i)
            pipeline.uniformSlots[i] = desc.uniformBlocks[i].slot;
        pipeline.textureCount = desc.textureCount;
        for (std::uint32_t i = 0; i < desc.textureCount; ++i)
            pipeline.textureSlots[i] = desc.textures[i].slot;
        pipeline.storageCount = desc.storageBufferCount;
        for (std::uint32_t i = 0; i < desc.storageBufferCount; ++i)
            pipeline.storageSlots[i] = desc.storageBuffers[i].slot;
        pipeline.imageCount = desc.storageTextureCount;
        for (std::uint32_t i = 0; i < desc.storageTextureCount; ++i)
            pipeline.imageSlots[i] = desc.storageTextures[i].slot;
        mergeSlots(pipeline.uniformSlots, pipeline.uniformCount,
                ComputePipelineDesc::kMaxUniformBlocks, kMaxUniformSlots, *shader,
                BindingKind::UniformBlock);
        mergeSlots(pipeline.textureSlots, pipeline.textureCount, ComputePipelineDesc::kMaxTextures,
                kMaxTextureSlots, *shader, BindingKind::Texture);
        mergeSlots(pipeline.storageSlots, pipeline.storageCount, caps_.maxComputeStorageBuffers,
                ComputePipelineDesc::kMaxStorageBuffers, *shader, BindingKind::StorageBuffer);
        mergeSlots(pipeline.imageSlots, pipeline.imageCount, caps_.maxComputeStorageTextures,
                ComputePipelineDesc::kMaxStorageTextures, *shader, BindingKind::StorageTexture);
        pipeline.storageReadOnly = readOnlySlots(&shader, 1);
        if (slotOverflow_) return PipelineHandle();
        sortSlots(pipeline.uniformSlots, pipeline.uniformCount);
        sortSlots(pipeline.textureSlots, pipeline.textureCount);

        const VkShaderStageFlags stage = VK_SHADER_STAGE_COMPUTE_BIT;
        bool created =
                createSlotLayout(pipeline.uniformSlots, pipeline.uniformCount,
                        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, stage, &pipeline.setLayout) &&
                createSlotLayout(pipeline.textureSlots, pipeline.textureCount,
                        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, stage,
                        &pipeline.textureSetLayout) &&
                createSlotLayout(pipeline.storageSlots, pipeline.storageCount,
                        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, stage, &pipeline.storageSetLayout) &&
                createSlotLayout(pipeline.imageSlots, pipeline.imageCount,
                        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, stage, &pipeline.imageSetLayout);
        if (created)
        {
            pipeline.bindless = shader->bindless;
            pipeline.addresses = shader->addresses;
            pipeline.writesAddresses = shader->writesAddresses;
            pipeline.accelerationSlots = shader->accelerationSlots;
            const VkDescriptorSetLayout setLayouts[6] = { pipeline.setLayout,
                pipeline.textureSetLayout, pipeline.storageSetLayout, pipeline.imageSetLayout,
                pipeline.bindless ? bindlessLayout_ : emptyLayout_, rayLayout_ };
            VkPipelineLayoutCreateInfo layout = {};
            layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            layout.setLayoutCount = pipeline.accelerationSlots ? 6 : pipeline.bindless ? 5 : 4;
            layout.pSetLayouts = setLayouts;
            pipeline.pushSize = shader->pushSize;
            pipeline.pushStages = VK_SHADER_STAGE_COMPUTE_BIT;
            const VkPushConstantRange range = { pipeline.pushStages, 0, pipeline.pushSize };
            layout.pushConstantRangeCount = pipeline.pushSize > 0 ? 1 : 0;
            layout.pPushConstantRanges = &range;
            created = createPipelineLayout(layout, &pipeline.layout);
        }
        if (created)
        {
            VkComputePipelineCreateInfo info = {};
            info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
            info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            info.stage.module = shader->module;
            info.stage.pName = "main";
            VulkanSpecialization local;
            VulkanSpecialization& specialization = pending ? pending->computeConstants : local;
            info.stage.pSpecializationInfo = specialization.fill(desc.specializationConstants,
                    desc.specializationConstantCount, &shader, 1);
            info.layout = pipeline.layout;
            if (pending) pending->computeInfo = info;
            else
                created = vkCreateComputePipelines(device_, pipelineCache_, 1, &info, nullptr,
                                  &pipeline.pipeline) == VK_SUCCESS;
        }
        if (!created)
        {
            log("createComputePipeline: could not create the pipeline or its layouts");
            return PipelineHandle();
        }
        if (pending)
        {
            if (desc.debugName)
            {
                pending->name.resize(strlen(desc.debugName) + 1);
                memcpy(pending->name.data(), desc.debugName, pending->name.size());
            }
            pipeline.pending = pending;
            const PipelineHandle handle = handleCast<PipelineHandle>(pipelines_.insert(pipeline));
            startPipelineThreads();
            pipelineThreads_->submit([this, pending] {
                pending->result = vkCreateComputePipelines(device_, pipelineCache_, 1,
                        &pending->computeInfo, nullptr, &pending->pipeline);
                pending->done.store(true);
            });
            return handle;
        }
        setName(VK_OBJECT_TYPE_PIPELINE, (std::uint64_t) pipeline.pipeline, desc.debugName);
        ++pipelinesCreated_;
        quietFrames_ = 0;
        return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
    }

    void updateBuffer(BufferHandle handle, std::uint32_t offset, const void* data,
            std::uint32_t size) override
    {
        if (r().passActive_)
        {
            log("updateBuffer: not allowed inside a render pass");
            return;
        }
        VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->mapped || !data ||
                static_cast<std::uint64_t>(offset) + size > buffer->size)
        {
            log("updateBuffer: invalid buffer handle or range, or the buffer is mapped");
            return;
        }
        if (buffer->replaced)
        {
            if (offset != 0 || size != buffer->size)
            {
                log("updateBuffer: after replaceBuffer only the whole buffer can be updated");
                return;
            }
            buffer->replaced = false;
        }
        if (buffer->gpuWritten)
        {
            const VkBuffer staging = stagingBuffer(data, size);
            if (staging) recordBufferWrite(*buffer, offset, size, staging);
            return;
        }
        ensureShadow(*buffer);
        memcpy(buffer->shadow.data() + offset, data, size);
        commitShadow(*buffer, offset, size);
    }

    void replaceBuffer(BufferHandle handle, const void* data, std::uint32_t size) override
    {
        if (r().passActive_)
        {
            log("replaceBuffer: not allowed inside a render pass");
            return;
        }
        VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->mapped || !data || size > buffer->size)
        {
            log("replaceBuffer: invalid buffer handle or size, or the buffer is mapped");
            return;
        }
        buffer->replaced = true;
        if (buffer->shadow.size()) buffer->shadow = ct::Vector<unsigned char>();
        if (size == 0) return;
        if (buffer->gpuWritten)
        {
            const VkBuffer staging = stagingBuffer(data, size);
            if (staging) recordBufferWrite(*buffer, 0, size, staging);
            return;
        }
        if (size > buffer->written) buffer->written = size;
        moveToFreeVersion(*buffer);
        memcpy(buffer->versions[buffer->current].mapped, data, size);
    }

    void* mapBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size) override
    {
        VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (r().passActive_ || !buffer || buffer->mapped || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size)
        {
            log("mapBuffer: invalid handle or range, buffer already mapped, or called inside a "
                "render pass");
            return nullptr;
        }
        if (buffer->replaced && (offset != 0 || size != buffer->size))
        {
            log("mapBuffer: after replaceBuffer only the whole buffer can be mapped");
            return nullptr;
        }
        void* pointer = nullptr;
        if (buffer->gpuWritten)
        {
            VulkanBuffer staging;
            staging.size = size;
            staging.vkUsage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            if (!createVersion(staging, nullptr))
            {
                log("Vulkan: could not create a temporary upload buffer");
                return nullptr;
            }
            buffer->mapStaging = staging.versions[0];
            pointer = buffer->mapStaging.mapped;
        }
        else
        {
            ensureShadow(*buffer);
            pointer = buffer->shadow.data() + offset;
        }
        buffer->replaced = false;
        buffer->mapped = true;
        buffer->mapOffset = offset;
        buffer->mapSize = size;
        return pointer;
    }

    void unmapBuffer(BufferHandle handle) override
    {
        VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || !buffer->mapped)
        {
            log("unmapBuffer: the buffer is not mapped");
            return;
        }
        buffer->mapped = false;
        if (buffer->mapStaging.buffer)
        {
            const VkBuffer staging = buffer->mapStaging.buffer;
            releaseMapStaging(*buffer);
            recordBufferWrite(*buffer, buffer->mapOffset, buffer->mapSize, staging);
        }
        else if (buffer->gpuWritten)
        {
            const VkBuffer staging = stagingBuffer(buffer->shadow.data() + buffer->mapOffset,
                    buffer->mapSize);
            if (staging) recordBufferWrite(*buffer, buffer->mapOffset, buffer->mapSize, staging);
        }
        else
            commitShadow(*buffer, buffer->mapOffset, buffer->mapSize);
    }

    void releaseMapStaging(VulkanBuffer& buffer)
    {
        Garbage item;
        item.frame = frameNumber_;
        item.buffer = buffer.mapStaging.buffer;
        item.allocation = buffer.mapStaging.allocation;
        retire(item);
        buffer.mapStaging = BufferVersion();
    }

    void recordBufferWrite(VulkanBuffer& buffer, std::uint32_t offset, std::uint32_t size,
            VkBuffer staging)
    {
        BufferVersion& version = buffer.versions[buffer.current];
        markUsed(version.lastUsedFrame, frameNumber_);
        VkCommandBuffer commands = transferCommands();
        VkBufferCopy region = {};
        region.dstOffset = offset;
        region.size = size;
        writeBarrier(commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
        vkCmdCopyBuffer(commands, staging, version.buffer, 1, &region);
        transferBarrier(commands);
        stagingUsed(size);
    }

    void ensureShadow(VulkanBuffer& buffer)
    {
        if (buffer.shadow.size()) return;
        buffer.shadow.resize(buffer.size);
        memset(buffer.shadow.data(), 0, buffer.size);
    }

    // The shadow already holds the new bytes of the range: they reach a version the GPU is not
    // reading, or a fresh one with the whole shadow.
    void commitShadow(VulkanBuffer& buffer, std::uint32_t offset, std::uint32_t size)
    {
        if (offset + size > buffer.written) buffer.written = offset + size;
        if (moveToFreeVersion(buffer))
            memcpy(buffer.versions[buffer.current].mapped, buffer.shadow.data(), buffer.written);
        else
            memcpy(static_cast<char*>(buffer.versions[buffer.current].mapped) + offset,
                    buffer.shadow.data() + offset, size);
    }

    // Before the CPU writes: when commands may read the current version, makes another one
    // current, whose contents the caller writes. False when the current one stays.
    bool moveToFreeVersion(VulkanBuffer& buffer)
    {
        Recording& rec = r();
        const std::uint32_t previous = buffer.current;
        // Commands may read the address without the driver knowing when.
        if (buffer.addressed) markUsed(buffer.versions[previous].lastUsedFrame, frameNumber_);
        if (buffer.versions[previous].lastUsedFrame != kNeverUsed)
        {
            std::uint32_t next = buffer.versionCount;
            for (std::uint32_t i = 0; i < buffer.versionCount && next == buffer.versionCount; ++i)
            {
                const std::uint64_t used = buffer.versions[i].lastUsedFrame;
                if (i != previous && (used == kNeverUsed || used + kFramesInFlight < frameNumber_))
                    next = i;
            }
            if (next == buffer.versionCount)
            {
                if (createVersion(buffer, nullptr))
                    memset(buffer.versions[next].mapped, 0, buffer.size);
                else
                {
                    flush();
                    vkQueueWaitIdle(queue_);
                    next = previous == 0 ? 1 % buffer.versionCount : 0;
                    for (std::uint32_t i = 0; i < buffer.versionCount; ++i)
                        if (i != previous) buffer.versions[i].lastUsedFrame = kNeverUsed;
                }
            }
            if (next != previous)
            {
                buffer.versions[next].lastUsedFrame = kNeverUsed;
                buffer.current = next;
                if (buffer.addressed)
                {
                    SharedLock guard(addressMutex_, listsOpen_);
                    buffer.addressed = false;
                }
                rec.vertexDirty_ = true;
                rec.indexDirty_ = true;
                rec.uniformDirty_ = true;
                rec.storageDirty_ = true;
                return true;
            }
        }
        return false;
    }

    ShaderHandle createShader(const ShaderDesc& desc) override
    {
        if (!desc.spirv && (desc.hlsl || desc.dxil))
        {
            log("createShader: HLSL and DXIL shaders need the Direct3D 12 backend");
            return ShaderHandle();
        }
        if (!desc.spirv || desc.spirvSize == 0 || desc.spirvSize % 4 != 0)
        {
            log("createShader: the Vulkan backend needs SPIR-V in ShaderDesc::spirv");
            return ShaderHandle();
        }
        if (desc.bindingCount > ShaderDesc::kMaxBindings)
        {
            log("createShader: too many bindings");
            return ShaderHandle();
        }

        if ((desc.stage == ShaderStage::Task || desc.stage == ShaderStage::Mesh) &&
                !caps_.meshShaders)
        {
            log("createShader: task and mesh shaders need Caps::meshShaders");
            return ShaderHandle();
        }
        VulkanShader shader;
        shader.stage = desc.stage;
        for (std::uint32_t i = 0; i < desc.bindingCount; ++i)
        {
            const std::uint32_t kind = static_cast<std::uint32_t>(desc.bindings[i].kind);
            if (desc.bindings[i].kind == BindingKind::Bindless)
            {
                if (!caps_.bindless)
                {
                    log("createShader: the shader reads the bindless set, which needs "
                        "Caps::bindless");
                    return ShaderHandle();
                }
                shader.bindless = true;
                continue;
            }
            if (desc.bindings[i].kind == BindingKind::AccelerationStructure)
            {
                if (!caps_.rayQuery || desc.bindings[i].slot >= kMaxAccelerationStructures)
                {
                    log("createShader: acceleration structures need Caps::rayQuery and a slot "
                        "below kMaxAccelerationStructures");
                    return ShaderHandle();
                }
                shader.accelerationSlots |= 1u << desc.bindings[i].slot;
                continue;
            }
            if (desc.bindings[i].kind == BindingKind::SpecBool)
                shader.boolIds[shader.boolCount++] = desc.bindings[i].slot;
            if (desc.bindings[i].kind >= BindingKind::SpecFloat) continue;
            if (desc.bindings[i].kind >= BindingKind::PushFloat)
            {
                const std::uint32_t end = (desc.bindings[i].slot + 1) * 4;
                if (end > kMaxPushConstantSize)
                {
                    log("createShader: a push constant is past kMaxPushConstantSize");
                    return ShaderHandle();
                }
                if (end > shader.pushSize) shader.pushSize = end;
                continue;
            }
            if (shader.slotCount[kind] >= PipelineDesc::kMaxTextures)
            {
                log("createShader: too many bindings");
                return ShaderHandle();
            }
            shader.slots[kind][shader.slotCount[kind]++] = desc.bindings[i].slot;
            if (desc.bindings[i].kind == BindingKind::StorageBuffer && desc.bindings[i].readOnly &&
                    desc.bindings[i].slot < 32)
                shader.storageReadOnly |= 1u << desc.bindings[i].slot;
        }
        shader.addresses = usesCapability(static_cast<const std::uint32_t*>(desc.spirv),
                desc.spirvSize / 4, kCapabilityPhysicalStorageBufferAddresses);
        if (shader.addresses && !caps_.bufferAddress)
        {
            log("createShader: the shader uses buffer addresses, which need Caps::bufferAddress");
            return ShaderHandle();
        }
        shader.writesAddresses =
                shader.addresses &&
                writesThroughAddresses(static_cast<const std::uint32_t*>(desc.spirv),
                        desc.spirvSize / 4);
        const bool fragmentStage = desc.stage == ShaderStage::Fragment;
        const bool vertexStage =
                desc.stage == ShaderStage::Vertex || desc.stage == ShaderStage::TessControl ||
                desc.stage == ShaderStage::TessEval || desc.stage == ShaderStage::Geometry;
        if (((fragmentStage && !fragmentStores_) || (vertexStage && !vertexStores_)) &&
                (shader.writesAddresses ||
                        declaresWritableStorage(static_cast<const std::uint32_t*>(desc.spirv),
                                desc.spirvSize / 4)))
        {
            if (fragmentStage)
                log("createShader: writable storage in a fragment shader needs "
                    "Caps::storageWritesInGraphics; declare what is only read as readonly");
            else
                log("createShader: writable storage in a vertex, tessellation or geometry shader "
                    "needs Caps::storageWritesInVertexStages; declare what is only read as "
                    "readonly");
            return ShaderHandle();
        }
        VkShaderModuleCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = desc.spirvSize;
        info.pCode = static_cast<const std::uint32_t*>(desc.spirv);
        if (vkCreateShaderModule(device_, &info, nullptr, &shader.module) != VK_SUCCESS)
        {
            log("createShader: could not create the shader module");
            return ShaderHandle();
        }
        setName(VK_OBJECT_TYPE_SHADER_MODULE, (std::uint64_t) shader.module, desc.debugName);
        ct::Vector<std::uint32_t> mirrored;
        if (desc.stage == ShaderStage::Fragment &&
                mirrorPointCoord(info.pCode, desc.spirvSize / 4, &mirrored))
        {
            info.codeSize = mirrored.size() * 4;
            info.pCode = mirrored.data();
            if (vkCreateShaderModule(device_, &info, nullptr, &shader.textureModule) != VK_SUCCESS)
            {
                log("createShader: could not create the shader module");
                vkDestroyShaderModule(device_, shader.module, nullptr);
                return ShaderHandle();
            }
            setName(VK_OBJECT_TYPE_SHADER_MODULE, (std::uint64_t) shader.textureModule,
                    desc.debugName);
        }
        return handleCast<ShaderHandle>(shaders_.insert(shader));
    }

    PipelineHandle createPipeline(const PipelineDesc& desc) override
    {
        VulkanGraphicsState state;
        return createGraphicsPipeline(desc, state, nullptr);
    }

    PipelineHandle createPipelineDeferred(const PipelineDesc& desc) override
    {
        if (!ct::Thread::kAvailable) return createPipeline(desc);
        VulkanPendingPipeline* pending = new VulkanPendingPipeline();
        const PipelineHandle handle = createGraphicsPipeline(desc, pending->state, pending);
        if (!handle.valid()) delete pending;
        return handle;
    }

    PipelineStatus pipelineStatus(PipelineHandle handle) override
    {
        VulkanPipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(handle));
        if (!pipeline) return PipelineStatus::Failed;
        if (pipeline->pending)
        {
            if (!pipeline->pending->done.load()) return PipelineStatus::Pending;
            takePending(*pipeline);
        }
        return pipeline->pipeline ? PipelineStatus::Ready : PipelineStatus::Failed;
    }

    static std::uint64_t shaderKey(const PipelineDesc& desc)
    {
        std::uint64_t key = 1469598103934665603ull;
        const auto add = [&key](const void* data, std::size_t size) {
            const unsigned char* bytes = static_cast<const unsigned char*>(data);
            for (std::size_t i = 0; i < size; ++i) key = (key ^ bytes[i]) * 1099511628211ull;
        };
        const ShaderHandle stages[] = { desc.vertexShader, desc.fragmentShader,
            desc.geometryShader, desc.tessControlShader, desc.tessEvalShader, desc.meshShader,
            desc.taskShader };
        for (const ShaderHandle& stage: stages) add(&stage, sizeof stage);
        for (std::uint32_t i = 0; i < desc.specializationConstantCount; ++i)
        {
            add(&desc.specializationConstants[i].id, sizeof desc.specializationConstants[i].id);
            add(&desc.specializationConstants[i].u, sizeof desc.specializationConstants[i].u);
        }
        return key;
    }

    // True if a job with the same shaders is running and will build this one too.
    bool joinGroup(std::uint64_t key, VulkanPendingPipeline* pending)
    {
        ct::LockGuard guard(pendingMutex_);
        for (VulkanPendingGroup& group: pendingGroups_)
        {
            if (group.key != key) continue;
            group.waiting.push_back(pending);
            return true;
        }
        VulkanPendingGroup group;
        group.key = key;
        pendingGroups_.push_back(group);
        return false;
    }

    VulkanPendingPipeline* nextInGroup(std::uint64_t key)
    {
        ct::LockGuard guard(pendingMutex_);
        for (std::size_t i = 0; i < pendingGroups_.size(); ++i)
        {
            VulkanPendingGroup& group = pendingGroups_[i];
            if (group.key != key) continue;
            if (group.waiting.empty())
            {
                pendingGroups_.erase(pendingGroups_.begin() + i);
                return nullptr;
            }
            VulkanPendingPipeline* next = group.waiting.back();
            group.waiting.pop_back();
            return next;
        }
        return nullptr;
    }

    void buildGroup(std::uint64_t key, VulkanPendingPipeline* pending)
    {
        while (pending)
        {
            pending->result = vkCreateGraphicsPipelines(device_, pipelineCache_, 1,
                    &pending->state.info, nullptr, &pending->pipeline);
            VulkanPendingPipeline* next = nextInGroup(key);
            pending->done.store(true); // the other thread may free it from here on
            pending = next;
        }
    }

    void takePending(VulkanPipeline& pipeline)
    {
        VulkanPendingPipeline* pending = pipeline.pending;
        pipeline.pending = nullptr;
        pipeline.pipeline = pending->result == VK_SUCCESS ? pending->pipeline : VK_NULL_HANDLE;
        if (pipeline.pipeline)
        {
            setName(VK_OBJECT_TYPE_PIPELINE, (std::uint64_t) pipeline.pipeline,
                    pending->name.empty() ? nullptr : pending->name.data());
            ++pipelinesCreated_;
            quietFrames_ = 0;
        }
        else
            log("createPipeline: could not create the pipeline");
        delete pending;
    }

    void startPipelineThreads()
    {
        if (pipelineThreads_) return;
        const unsigned cores = ct::Thread::hardware_concurrency();
        pipelineThreads_ =
                new ct::ThreadPool(cores > 2 * kPipelineThreads ? kPipelineThreads : 2);
    }

    void waitForPending()
    {
        if (!pipelineThreads_) return;
        pipelineThreads_->wait_all();
        for (VulkanPipeline& pipeline: pipelines_)
            if (pipeline.pending) takePending(pipeline);
    }

    PipelineHandle createGraphicsPipeline(const PipelineDesc& desc, VulkanGraphicsState& state,
            VulkanPendingPipeline* pending)
    {
        const VulkanShader* vertex = shaders_.get(handleCast<ShaderSlot>(desc.vertexShader));
        const VulkanShader* fragment = shaders_.get(handleCast<ShaderSlot>(desc.fragmentShader));
        const VulkanShader* geometry =
                desc.geometryShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.geometryShader))
                        : nullptr;
        const VulkanShader* control =
                desc.tessControlShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.tessControlShader))
                        : nullptr;
        const VulkanShader* evaluation =
                desc.tessEvalShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.tessEvalShader))
                        : nullptr;
        const VulkanShader* mesh = desc.meshShader.valid()
                                           ? shaders_.get(handleCast<ShaderSlot>(desc.meshShader))
                                           : nullptr;
        const VulkanShader* task = desc.taskShader.valid()
                                           ? shaders_.get(handleCast<ShaderSlot>(desc.taskShader))
                                           : nullptr;
        const bool patches = desc.topology == Topology::Patches;
        const VulkanShader* first = mesh ? mesh : vertex;
        bool valid = first && (fragment || !desc.fragmentShader.valid()) &&
                     desc.attributeCount <= PipelineDesc::kMaxAttributes &&
                     desc.vertexBufferCount <= PipelineDesc::kMaxVertexBuffers &&
                     desc.targets.colorCount <= TargetFormats::kMaxColors &&
                     desc.uniformBlockCount <= PipelineDesc::kMaxUniformBlocks &&
                     desc.textureCount <= PipelineDesc::kMaxTextures &&
                     desc.storageBufferCount <= PipelineDesc::kMaxStorageBuffers;
        for (std::uint32_t i = 0; valid && i < desc.storageBufferCount; ++i)
            if (desc.storageBuffers[i].slot >= PipelineDesc::kMaxStorageBuffers) valid = false;
        for (std::uint32_t i = 0; valid && i < desc.textureCount; ++i)
            if (desc.textures[i].slot >= kMaxTextureSlots) valid = false;
        for (std::uint32_t i = 0; valid && i < desc.uniformBlockCount; ++i)
            if (desc.uniformBlocks[i].slot >= kMaxUniformSlots) valid = false;
        valid = valid && vertexLayoutFits(desc, caps_) && bindingsFit(desc, caps_) &&
                rasterFits(desc, caps_) &&
                specializationFits(desc.specializationConstants, desc.specializationConstantCount);
        if (desc.geometryShader.valid() &&
                (!geometry || geometry->stage != ShaderStage::Geometry || !caps_.geometryShaders))
            valid = false;
        if (isAdjacency(desc.topology) && !geometry) valid = false;
        if ((desc.tessControlShader.valid() &&
                    (!control || control->stage != ShaderStage::TessControl)) ||
                (desc.tessEvalShader.valid() &&
                        (!evaluation || evaluation->stage != ShaderStage::TessEval)) ||
                patches != (control && evaluation) ||
                (control != nullptr) != (evaluation != nullptr) ||
                (patches && (desc.patchControlPoints == 0 ||
                                    desc.patchControlPoints > caps_.maxPatchControlPoints)) ||
                ((control || evaluation) && !caps_.tessellation))
            valid = false;
        if (desc.independentBlend && !caps_.independentBlend) valid = false;
        if ((mesh && mesh->stage != ShaderStage::Mesh) ||
                (desc.taskShader.valid() && (!task || task->stage != ShaderStage::Task)) ||
                (vertex && vertex->stage != ShaderStage::Vertex))
            valid = false;
        if (!valid)
        {
            log("createPipeline: invalid shader handle or vertex input");
            return PipelineHandle();
        }

        VkPipelineShaderStageCreateInfo(&stages)[5] = state.stages;
        std::uint32_t stageCount = 1;
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = mesh ? VK_SHADER_STAGE_MESH_BIT_EXT : VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = first->module;
        stages[0].pName = "main";
        if (fragment)
        {
            stages[stageCount].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[stageCount].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            stages[stageCount].module = !desc.targets.window && fragment->textureModule
                                                  ? fragment->textureModule
                                                  : fragment->module;
            stages[stageCount].pName = "main";
            ++stageCount;
        }
        if (task)
        {
            stages[stageCount].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[stageCount].stage = VK_SHADER_STAGE_TASK_BIT_EXT;
            stages[stageCount].module = task->module;
            stages[stageCount].pName = "main";
            ++stageCount;
        }
        if (geometry)
        {
            stages[stageCount].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[stageCount].stage = VK_SHADER_STAGE_GEOMETRY_BIT;
            stages[stageCount].module = geometry->module;
            stages[stageCount].pName = "main";
            ++stageCount;
        }
        if (control)
        {
            stages[stageCount].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[stageCount].stage = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;
            stages[stageCount].module = control->module;
            stages[stageCount].pName = "main";
            ++stageCount;
            stages[stageCount].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[stageCount].stage = VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
            stages[stageCount].module = evaluation->module;
            stages[stageCount].pName = "main";
            ++stageCount;
        }
        const VulkanShader* const shaders[kGraphicsStages] = { first, fragment, geometry, control,
            evaluation, task };
        VulkanSpecialization& specialization = state.specialization;
        const VkSpecializationInfo* specializationInfo =
                specialization.fill(desc.specializationConstants, desc.specializationConstantCount,
                        shaders, kGraphicsStages);
        for (std::uint32_t i = 0; i < stageCount; ++i)
            stages[i].pSpecializationInfo = specializationInfo;
        // The viewport is flipped to OpenGL's y-up, so the tessellator's domain is too: with a
        // lower-left origin the vertex order of the evaluation shader means what it means in
        // OpenGL.
        VkPipelineTessellationDomainOriginStateCreateInfo& domainOrigin = state.domainOrigin;
        domainOrigin.sType =
                VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_DOMAIN_ORIGIN_STATE_CREATE_INFO;
        domainOrigin.domainOrigin = VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT;
        VkPipelineTessellationStateCreateInfo& tessellation = state.tessellation;
        tessellation.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
        tessellation.pNext = &domainOrigin;
        tessellation.patchControlPoints = desc.patchControlPoints;

        VkVertexInputBindingDescription* const bindings = state.bindings;
        for (std::uint32_t i = 0; i < desc.vertexBufferCount; ++i)
        {
            bindings[i].binding = i;
            bindings[i].stride = desc.vertexBuffers[i].stride;
            bindings[i].inputRate = desc.vertexBuffers[i].step == VertexStep::Instance
                                            ? VK_VERTEX_INPUT_RATE_INSTANCE
                                            : VK_VERTEX_INPUT_RATE_VERTEX;
        }
        VkVertexInputAttributeDescription* const attributes = state.attributes;
        for (std::uint32_t i = 0; i < desc.attributeCount; ++i)
        {
            attributes[i].location = desc.attributes[i].location;
            attributes[i].binding = desc.attributes[i].buffer;
            attributes[i].format = toVkFormat(desc.attributes[i].format);
            attributes[i].offset = desc.attributes[i].offset;
        }
        VkPipelineVertexInputStateCreateInfo& vertexInput = state.vertexInput;
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInput.vertexBindingDescriptionCount = desc.vertexBufferCount;
        vertexInput.pVertexBindingDescriptions = bindings;
        vertexInput.vertexAttributeDescriptionCount = desc.attributeCount;
        vertexInput.pVertexAttributeDescriptions = attributes;

        VkPipelineInputAssemblyStateCreateInfo& assembly = state.assembly;
        assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        assembly.topology = toVkTopology(desc.topology);
        assembly.primitiveRestartEnable = desc.topology == Topology::TriangleStrip ||
                                          desc.topology == Topology::LineStrip ||
                                          desc.topology == Topology::LineStripAdjacency ||
                                          desc.topology == Topology::TriangleStripAdjacency;

        VkPipelineViewportStateCreateInfo& viewport = state.viewport;
        viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo& raster = state.raster;
        raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.lineWidth = 1.0f;
        if (desc.wireframe && caps_.wireframe) raster.polygonMode = VK_POLYGON_MODE_LINE;
        raster.depthBiasEnable = desc.depthBiasConstant != 0.0f || desc.depthBiasSlope != 0.0f;
        raster.depthBiasConstantFactor = desc.depthBiasConstant;
        raster.depthBiasSlopeFactor = desc.depthBiasSlope;
        raster.depthBiasClamp = desc.depthBiasClamp;
        raster.depthClampEnable = desc.depthClamp;
        raster.cullMode = VK_CULL_MODE_NONE;
        if (desc.cullMode == CullMode::Front) raster.cullMode = VK_CULL_MODE_FRONT_BIT;
        if (desc.cullMode == CullMode::Back) raster.cullMode = VK_CULL_MODE_BACK_BIT;
        raster.frontFace = desc.frontFace == FrontFace::Clockwise ? VK_FRONT_FACE_CLOCKWISE
                                                                  : VK_FRONT_FACE_COUNTER_CLOCKWISE;

        VkPipelineMultisampleStateCreateInfo& multisample = state.multisample;
        multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisample.alphaToCoverageEnable = desc.alphaToCoverage;
        multisample.sampleShadingEnable = desc.minSampleShading > 0.0f;
        multisample.minSampleShading = desc.minSampleShading;
        multisample.rasterizationSamples =
                desc.targets.window ? VK_SAMPLE_COUNT_1_BIT : toSampleCount(desc.targets.samples);

        VkPipelineDepthStencilStateCreateInfo& depthStencil = state.depthStencil;
        depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depthStencil.depthTestEnable = desc.depthTest;
        depthStencil.depthWriteEnable = desc.depthWrite;
        depthStencil.depthCompareOp = toVkCompare(desc.depthCompare);
        depthStencil.maxDepthBounds = 1.0f;
        depthStencil.stencilTestEnable = desc.stencilTest;
        const StencilFace* faces[2] = { &desc.stencilFront, &desc.stencilBack };
        VkStencilOpState* states[2] = { &depthStencil.front, &depthStencil.back };
        for (int face = 0; face < 2; ++face)
        {
            states[face]->failOp = toVkStencilOp(faces[face]->failOp);
            states[face]->passOp = toVkStencilOp(faces[face]->passOp);
            states[face]->depthFailOp = toVkStencilOp(faces[face]->depthFailOp);
            states[face]->compareOp = toVkCompare(faces[face]->compare);
            states[face]->compareMask = desc.stencilReadMask;
            states[face]->writeMask = desc.stencilWriteMask;
        }

        const std::uint32_t colorCount = desc.targets.window ? 1 : desc.targets.colorCount;
        VkFormat* const colorFormats = state.colorFormats;
        VkPipelineColorBlendAttachmentState* const blends = state.blends;
        BlendState shared;
        shared.blend = desc.blend;
        shared.srcColor = desc.srcColor;
        shared.dstColor = desc.dstColor;
        shared.srcAlpha = desc.srcAlpha;
        shared.dstAlpha = desc.dstAlpha;
        shared.colorBlendOp = desc.colorBlendOp;
        shared.alphaBlendOp = desc.alphaBlendOp;
        shared.colorMask = desc.colorMask;
        for (std::uint32_t i = 0; i < colorCount; ++i)
        {
            colorFormats[i] = desc.targets.window ? format_ : toVkFormat(desc.targets.colors[i]);
            const BlendState& state = desc.independentBlend ? desc.targetBlend[i] : shared;
            blends[i].blendEnable = state.blend;
            blends[i].srcColorBlendFactor = toVkBlendFactor(state.srcColor);
            blends[i].dstColorBlendFactor = toVkBlendFactor(state.dstColor);
            blends[i].colorBlendOp = toVkBlendOp(state.colorBlendOp);
            blends[i].srcAlphaBlendFactor = toVkBlendFactor(state.srcAlpha);
            blends[i].dstAlphaBlendFactor = toVkBlendFactor(state.dstAlpha);
            blends[i].alphaBlendOp = toVkBlendOp(state.alphaBlendOp);
            blends[i].colorWriteMask = 0;
            if (state.colorMask & kColorRed) blends[i].colorWriteMask |= VK_COLOR_COMPONENT_R_BIT;
            if (state.colorMask & kColorGreen) blends[i].colorWriteMask |= VK_COLOR_COMPONENT_G_BIT;
            if (state.colorMask & kColorBlue) blends[i].colorWriteMask |= VK_COLOR_COMPONENT_B_BIT;
            if (state.colorMask & kColorAlpha) blends[i].colorWriteMask |= VK_COLOR_COMPONENT_A_BIT;
        }
        VkPipelineColorBlendStateCreateInfo& blend = state.blend;
        blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount = colorCount;
        blend.pAttachments = blends;

        const VkDynamicState dynamicStates[5] = { VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_FRONT_FACE,
            VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_BLEND_CONSTANTS };
        memcpy(state.dynamicStates, dynamicStates, sizeof(dynamicStates));
        VkPipelineDynamicStateCreateInfo& dynamic = state.dynamic;
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = 5;
        dynamic.pDynamicStates = state.dynamicStates;

        VkPipelineRenderingCreateInfo& rendering = state.rendering;
        rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        rendering.colorAttachmentCount = colorCount;
        rendering.pColorAttachmentFormats = colorFormats;
        rendering.depthAttachmentFormat =
                desc.targets.window ? depthFormat_ : textureFormat(desc.targets.depth);
        if (desc.targets.window || desc.targets.depth == TextureFormat::Depth24Stencil8)
            rendering.stencilAttachmentFormat = depthStencilFormat_;

        VulkanPipeline pipeline;
        pipeline.targets = desc.targets;
        pipeline.frontFace = raster.frontFace;
        pipeline.mesh = mesh != nullptr;
        pipeline.vertexBufferCount = desc.vertexBufferCount;
        for (std::uint32_t i = 0; i < desc.vertexBufferCount; ++i)
            pipeline.vertexBuffers[i] = desc.vertexBuffers[i];

        slotOverflow_ = false;
        pipeline.uniformCount = desc.uniformBlockCount;
        for (std::uint32_t i = 0; i < desc.uniformBlockCount; ++i)
            pipeline.uniformSlots[i] = desc.uniformBlocks[i].slot;
        for (std::uint32_t i = 0; i < kGraphicsStages; ++i)
            if (shaders[i])
                mergeSlots(pipeline.uniformSlots, pipeline.uniformCount,
                        PipelineDesc::kMaxUniformBlocks, kMaxUniformSlots, *shaders[i],
                        BindingKind::UniformBlock);
        if (slotOverflow_) return PipelineHandle();
        for (std::uint32_t i = 1; i < pipeline.uniformCount; ++i)
            for (std::uint32_t j = i;
                    j > 0 && pipeline.uniformSlots[j - 1] > pipeline.uniformSlots[j]; --j)
            {
                const std::uint32_t swapped = pipeline.uniformSlots[j];
                pipeline.uniformSlots[j] = pipeline.uniformSlots[j - 1];
                pipeline.uniformSlots[j - 1] = swapped;
            }

        if (!createSlotLayout(pipeline.uniformSlots, pipeline.uniformCount,
                    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, graphicsStages(),
                    &pipeline.setLayout))
        {
            log("createPipeline: could not create the descriptor set layout");
            return PipelineHandle();
        }

        pipeline.textureCount = desc.textureCount;
        for (std::uint32_t i = 0; i < desc.textureCount; ++i)
            pipeline.textureSlots[i] = desc.textures[i].slot;
        for (std::uint32_t i = 0; i < kGraphicsStages; ++i)
            if (shaders[i])
                mergeSlots(pipeline.textureSlots, pipeline.textureCount, PipelineDesc::kMaxTextures,
                        kMaxTextureSlots, *shaders[i], BindingKind::Texture);
        if (slotOverflow_)
        {
            return PipelineHandle();
        }
        for (std::uint32_t i = 1; i < pipeline.textureCount; ++i)
            for (std::uint32_t j = i;
                    j > 0 && pipeline.textureSlots[j - 1] > pipeline.textureSlots[j]; --j)
            {
                const std::uint32_t swapped = pipeline.textureSlots[j];
                pipeline.textureSlots[j] = pipeline.textureSlots[j - 1];
                pipeline.textureSlots[j - 1] = swapped;
            }

        if (!createSlotLayout(pipeline.textureSlots, pipeline.textureCount,
                    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, graphicsStages(),
                    &pipeline.textureSetLayout))
        {
            log("createPipeline: could not create the texture set layout");
            return PipelineHandle();
        }

        pipeline.storageCount = desc.storageBufferCount;
        for (std::uint32_t i = 0; i < desc.storageBufferCount; ++i)
            pipeline.storageSlots[i] = desc.storageBuffers[i].slot;
        for (std::uint32_t i = 0; i < kGraphicsStages; ++i)
            if (shaders[i])
                mergeSlots(pipeline.storageSlots, pipeline.storageCount,
                        PipelineDesc::kMaxStorageBuffers, PipelineDesc::kMaxStorageBuffers,
                        *shaders[i], BindingKind::StorageBuffer);
        pipeline.storageReadOnly = readOnlySlots(shaders, kGraphicsStages);
        if (slotOverflow_)
        {
            return PipelineHandle();
        }
        if (!createSlotLayout(pipeline.storageSlots, pipeline.storageCount,
                    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, graphicsStages(),
                    &pipeline.storageSetLayout))
        {
            log("createPipeline: could not create the storage set layout");
            return PipelineHandle();
        }

        for (std::uint32_t i = 0; i < kGraphicsStages; ++i)
        {
            if (shaders[i] && shaders[i]->bindless) pipeline.bindless = true;
            if (shaders[i] && shaders[i]->addresses) pipeline.addresses = true;
            if (shaders[i] && shaders[i]->writesAddresses) pipeline.writesAddresses = true;
            if (shaders[i]) pipeline.accelerationSlots |= shaders[i]->accelerationSlots;
        }
        VkDescriptorSetLayout emptyLayout = VK_NULL_HANDLE;
        if ((pipeline.bindless || pipeline.accelerationSlots) &&
                !createSlotLayout(nullptr, 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, graphicsStages(),
                        &emptyLayout))
        {
            log("createPipeline: could not create the empty set layout");
            return PipelineHandle();
        }
        const VkDescriptorSetLayout setLayouts[6] = { pipeline.setLayout, pipeline.textureSetLayout,
            pipeline.storageSetLayout, emptyLayout,
            pipeline.bindless ? bindlessLayout_ : emptyLayout, rayLayout_ };
        VkPipelineLayoutCreateInfo layout = {};
        layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout.setLayoutCount = pipeline.accelerationSlots ? 6 : pipeline.bindless ? 5 : 3;
        layout.pSetLayouts = setLayouts;
        for (std::uint32_t i = 0; i < kGraphicsStages; ++i)
            if (shaders[i] && shaders[i]->pushSize > pipeline.pushSize)
                pipeline.pushSize = shaders[i]->pushSize;
        pipeline.pushStages = graphicsStages();
        const VkPushConstantRange range = { pipeline.pushStages, 0, pipeline.pushSize };
        layout.pushConstantRangeCount = pipeline.pushSize > 0 ? 1 : 0;
        layout.pPushConstantRanges = &range;
        if (!createPipelineLayout(layout, &pipeline.layout))
        {
            log("createPipeline: could not create the pipeline layout");
            return PipelineHandle();
        }

        VkGraphicsPipelineCreateInfo& info = state.info;
        info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.pNext = &rendering;
        info.stageCount = stageCount;
        info.pStages = stages;
        info.pVertexInputState = mesh ? nullptr : &vertexInput;
        info.pInputAssemblyState = mesh ? nullptr : &assembly;
        if (patches) info.pTessellationState = &tessellation;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &multisample;
        info.pDepthStencilState = &depthStencil;
        info.pColorBlendState = &blend;
        info.pDynamicState = &dynamic;
        info.layout = pipeline.layout;
        if (pending)
        {
            if (desc.debugName)
            {
                pending->name.resize(strlen(desc.debugName) + 1);
                memcpy(pending->name.data(), desc.debugName, pending->name.size());
            }
            pipeline.pending = pending;
            startPipelineThreads();
            const std::uint64_t key = shaderKey(desc);
            if (!joinGroup(key, pending))
                pipelineThreads_->submit([this, key, pending] { buildGroup(key, pending); });
            return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
        }
        if (vkCreateGraphicsPipelines(device_, pipelineCache_, 1, &info, nullptr,
                    &pipeline.pipeline) != VK_SUCCESS)
        {
            log("createPipeline: could not create the pipeline");
            return PipelineHandle();
        }
        setName(VK_OBJECT_TYPE_PIPELINE, (std::uint64_t) pipeline.pipeline, desc.debugName);
        ++pipelinesCreated_;
        quietFrames_ = 0;
        return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
    }

    void prepareTexture(const TextureDesc& desc) override
    {
        if (desc.data || desc.alias.valid()) return;
        VulkanTexture texture;
        if (!buildTexture(desc, texture)) return;
        PreparedTexture entry;
        entry.desc = desc;
        entry.desc.debugName = nullptr;
        entry.texture = texture;
        entry.created = ct::Thread::monotonic_ms();
        ct::LockGuard guard(preparedMutex_);
        prepared_.push_back(entry);
    }

    TextureHandle createTexture(const TextureDesc& desc) override
    {
        VulkanTexture texture;
        if (desc.alias.valid())
        {
            if (!buildAlias(desc, texture)) return TextureHandle();
        }
        else if (!takePrepared(desc, texture) && !buildTexture(desc, texture))
            return TextureHandle();
        const bool depth = isDepthFormat(desc.format);
        const bool volume = desc.type == TextureType::Texture3D;
        const std::uint32_t layers = imageLayers(texture);
        setName(VK_OBJECT_TYPE_IMAGE, (std::uint64_t) texture.image, desc.debugName);

        imageBarrier(transferCommands(), texture.image, aspectOf(texture.format), 0,
                texture.mipLevels, 0, barrierLayers(texture), VK_IMAGE_LAYOUT_UNDEFINED,
                restLayout(texture));
        if (desc.data && !depth)
        {
            const std::uint32_t images = volume ? 1 : layers;
            const std::size_t imageBytes = levelBytes(desc.format, desc.width, desc.height);
            for (std::uint32_t i = 0; i < images; ++i)
                recordUpload(texture, 0, i, static_cast<const char*>(desc.data) + i * imageBytes);
            if (desc.generateMipmaps && canGenerateMipmaps(desc.format, caps_.floatLinearFiltering))
                recordMipmaps(texture);
        }
        if (!(texture.usage & kTextureTransient)) texture.bindlessIndex = addBindless(texture.view);
        return handleCast<TextureHandle>(textures_.insert(texture));
    }

    // A texture over the memory of desc.alias; both join the alias's group, and the new one
    // holds the memory, as its first barrier from UNDEFINED discards what was there.
    bool buildAlias(const TextureDesc& desc, VulkanTexture& texture)
    {
        VulkanTexture* source = textures_.get(handleCast<TextureSlotHandle>(desc.alias));
        if (!source || !validAlias(desc, source->usage) ||
                imageOwners_.find((std::uint64_t) source->image))
        {
            log("createTexture: alias must be a render target or storage texture without views, "
                "and the texture a render target or storage texture without data, mipmap "
                "generation or view formats");
            return false;
        }
        if (source->allocation.own) return buildTexture(desc, texture);
        std::uint32_t group = source->aliasGroup;
        if (!group)
        {
            group = nextAliasGroup_++;
            AliasGroup created;
            created.allocation = source->allocation;
            created.members = 1;
            created.active = source->image;
            aliasGroups_.put(group, created);
            source->aliasGroup = group;
        }
        AliasGroup* shared = aliasGroups_.find(group);
        if (!buildTexture(desc, texture, &shared->allocation)) return false;
        texture.aliasGroup = group;
        ++shared->members;
        shared->active = texture.image;
        return true;
    }

    // Whether the memory of a destroyed texture is freed: shared memory goes with the last.
    bool releaseMemory(const VulkanTexture& texture)
    {
        if (!texture.aliasGroup) return true;
        AliasGroup* group = aliasGroups_.find(texture.aliasGroup);
        if (!group || --group->members > 0) return false;
        aliasGroups_.erase(texture.aliasGroup);
        return true;
    }

    // Before a texture is written: if another texture of its memory wrote last, everything
    // before is made visible and the image starts from UNDEFINED.
    void takeMemory(const VulkanTexture& texture, VkCommandBuffer commands)
    {
        if (!texture.aliasGroup) return;
        AliasGroup* group = aliasGroups_.find(texture.aliasGroup);
        if (!group || group->active == texture.image) return;
        if (!r().implicit)
        {
            log("a texture sharing memory takes it over on the frame's own list only");
            return;
        }
        group->active = texture.image;
        fullBarrier(commands);
        imageBarrier(commands, texture.image, aspectOf(texture.format), 0, texture.mipLevels, 0,
                barrierLayers(texture), VK_IMAGE_LAYOUT_UNDEFINED, restLayout(texture));
    }

    void copyTexture(const TextureCopy& copy) override
    {
        const VulkanTexture* source = textures_.get(handleCast<TextureSlotHandle>(copy.source));
        const VulkanTexture* destination =
                textures_.get(handleCast<TextureSlotHandle>(copy.destination));
        if (r().passActive_ ||
                !validCopy(source, destination, copy,
                        source ? layerCount(*source, copy.sourceMip) : 0,
                        destination ? layerCount(*destination, copy.destinationMip) : 0) ||
                !destination->copyDestination || (source->usage & kTextureTransient) ||
                (source->image == destination->image && copy.sourceMip == copy.destinationMip &&
                        copy.sourceLayer == copy.destinationLayer))
        {
            log("copyTexture: invalid textures, formats or rectangles, or called inside a render "
                "pass");
            return;
        }
        const bool sourceVolume = source->type == TextureType::Texture3D;
        const bool destinationVolume = destination->type == TextureType::Texture3D;
        const std::uint32_t sourceLayer = sourceVolume ? 0 : copy.sourceLayer;
        const std::uint32_t destinationLayer = destinationVolume ? 0 : copy.destinationLayer;
        const std::uint32_t sourceLayers = sourceVolume ? VK_REMAINING_ARRAY_LAYERS : 1;
        const std::uint32_t destinationLayers = destinationVolume ? VK_REMAINING_ARRAY_LAYERS : 1;
        const VkImageAspectFlags aspect = aspectOf(source->format);

        VkImageCopy region = {};
        region.srcSubresource.aspectMask = aspect;
        region.srcSubresource.mipLevel = copy.sourceMip;
        region.srcSubresource.baseArrayLayer = sourceLayer;
        region.srcSubresource.layerCount = 1;
        region.srcOffset.x = static_cast<std::int32_t>(copy.sourceX);
        region.srcOffset.y = static_cast<std::int32_t>(copy.sourceY);
        region.srcOffset.z = sourceVolume ? static_cast<std::int32_t>(copy.sourceLayer) : 0;
        region.dstSubresource.aspectMask = aspect;
        region.dstSubresource.mipLevel = copy.destinationMip;
        region.dstSubresource.baseArrayLayer = destinationLayer;
        region.dstSubresource.layerCount = 1;
        region.dstOffset.x = static_cast<std::int32_t>(copy.destinationX);
        region.dstOffset.y = static_cast<std::int32_t>(copy.destinationY);
        region.dstOffset.z =
                destinationVolume ? static_cast<std::int32_t>(copy.destinationLayer) : 0;
        region.extent.width = copy.width;
        region.extent.height = copy.height;
        region.extent.depth = 1;

        VkCommandBuffer commands = transferCommands();
        takeMemory(*destination, commands);
        imageBarrier(commands, source->image, aspect, copy.sourceMip, 1, sourceLayer, sourceLayers,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        imageBarrier(commands, destination->image, aspect, copy.destinationMip, 1, destinationLayer,
                destinationLayers, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdCopyImage(commands, source->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                destination->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        imageBarrier(commands, source->image, aspect, copy.sourceMip, 1, sourceLayer, sourceLayers,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        imageBarrier(commands, destination->image, aspect, copy.destinationMip, 1, destinationLayer,
                destinationLayers, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    void copyBuffer(BufferHandle sourceHandle, std::uint32_t sourceOffset,
            BufferHandle destinationHandle, std::uint32_t destinationOffset,
            std::uint32_t size) override
    {
        VulkanBuffer* source = buffers_.get(handleCast<BufferSlot>(sourceHandle));
        VulkanBuffer* destination = buffers_.get(handleCast<BufferSlot>(destinationHandle));
        if (r().passActive_ || !source || !destination ||
                !validBufferCopy(true, source == destination, source->usage == BufferUsage::Index,
                        destination->usage == BufferUsage::Index, source->size, sourceOffset,
                        destination->size, destinationOffset, size))
        {
            log("copyBuffer: invalid buffers or ranges, index and other buffers mixed, or called "
                "inside a render pass");
            return;
        }
        BufferVersion& from = source->versions[source->current];
        BufferVersion& to = destination->versions[destination->current];
        markUsed(from.lastUsedFrame, frameNumber_);
        markUsed(to.lastUsedFrame, frameNumber_);
        markWritten(destination->gpuWritten);

        VkCommandBuffer commands = transferCommands();
        VkBufferCopy region = {};
        region.srcOffset = sourceOffset;
        region.dstOffset = destinationOffset;
        region.size = size;
        writeBarrier(commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
        vkCmdCopyBuffer(commands, from.buffer, to.buffer, 1, &region);
        transferBarrier(commands);
    }

    void fillBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size,
            std::uint32_t value) override
    {
        VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (r().passActive_ || !buffer || size == 0 || offset % 4 != 0 || size % 4 != 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size)
        {
            log("fillBuffer: invalid buffer, offset or size not a multiple of four or out of "
                "range, or called inside a render pass");
            return;
        }
        BufferVersion& version = buffer->versions[buffer->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        markWritten(buffer->gpuWritten);

        VkCommandBuffer commands = transferCommands();
        writeBarrier(commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
        vkCmdFillBuffer(commands, version.buffer, offset, size, value);
        transferBarrier(commands);
    }

    void clearDepth(TextureHandle handle, float depth) override
    {
        Recording& rec = r();
        const VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(handle));
        if (rec.passActive_ || !texture || (texture->usage & kTextureTransient) ||
                !isDepthFormat(texture->format) || !(texture->usage & kTextureRenderTarget))
        {
            log("clearDepth: not a depth render target, or called inside a render pass");
            return;
        }
        const std::uint32_t layers = layerCount(*texture, 0);
        for (std::uint32_t layer = 0; layer < layers; ++layer)
        {
            RenderPassDesc pass;
            pass.depth.texture = handle;
            pass.depth.layer = layer;
            pass.clearDepth = depth;
            beginRenderPass(pass);
            if (!rec.passActive_) return;
            endRenderPass();
        }
    }

    SamplerHandle createSampler(const SamplerDesc& desc) override
    {
        VkSamplerCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        info.magFilter = desc.magFilter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.minFilter = desc.minFilter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.mipmapMode = desc.mipFilter == MipFilter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                                              : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = toVkAddress(desc.addressU);
        info.addressModeV = toVkAddress(desc.addressV);
        info.addressModeW = toVkAddress(desc.addressW);
        info.compareEnable = desc.compare;
        info.compareOp = toVkCompare(desc.compareOp);
        info.maxAnisotropy = 1.0f;
        if (desc.maxAnisotropy > 1.0f && caps_.maxAnisotropy > 1.0f)
        {
            info.anisotropyEnable = VK_TRUE;
            info.maxAnisotropy = desc.maxAnisotropy < caps_.maxAnisotropy ? desc.maxAnisotropy
                                                                          : caps_.maxAnisotropy;
        }
        info.maxLod = desc.mipFilter == MipFilter::None ? 0.25f : VK_LOD_CLAMP_NONE;

        VulkanSampler sampler;
        if (vkCreateSampler(device_, &info, nullptr, &sampler.sampler) != VK_SUCCESS)
        {
            log("createSampler: could not create the sampler");
            return SamplerHandle();
        }
        setName(VK_OBJECT_TYPE_SAMPLER, (std::uint64_t) sampler.sampler, desc.debugName);
        sampler.bindlessIndex = addBindless(sampler.sampler);
        return handleCast<SamplerHandle>(samplers_.insert(sampler));
    }

    void updateTexture(TextureHandle handle, std::uint32_t mip, std::uint32_t layer,
            const void* data) override
    {
        const VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(handle));
        if (r().passActive_ || !texture || (texture->usage & kTextureTransient) || !data ||
                isDepthFormat(texture->format) || texture->samples > 1 ||
                mip >= texture->mipLevels ||
                (texture->type != TextureType::Texture3D && layer >= layerCount(*texture, mip)))
        {
            log("updateTexture: invalid handle, mip or layer, or called inside a render pass");
            return;
        }
        recordUpload(*texture, mip, layer, data);
    }

    void updateTextureRegion(TextureHandle handle, const TextureRegion& region,
            const void* data) override
    {
        const VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(handle));
        if (r().passActive_ || !texture || (texture->usage & kTextureTransient) || !data ||
                isDepthFormat(texture->format) || texture->samples > 1 ||
                region.mip >= texture->mipLevels ||
                static_cast<std::uint64_t>(region.layer) + region.depth >
                        layerCount(*texture, region.mip) ||
                !validRegion(texture->format, mipSize(texture->width, region.mip),
                        mipSize(texture->height, region.mip), region))
        {
            log("updateTextureRegion: invalid handle, mip, layer or rectangle, or called inside a "
                "render pass");
            return;
        }
        recordCopy(*texture, region, data);
    }

    void generateMipmaps(TextureHandle handle) override
    {
        const VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(handle));
        if (r().passActive_ || !texture || (texture->usage & kTextureTransient) ||
                texture->samples > 1 ||
                !canGenerateMipmaps(texture->format, caps_.floatLinearFiltering))
        {
            log("generateMipmaps: invalid handle, a format that cannot be filtered, or called "
                "inside a render pass");
            return;
        }
        recordMipmaps(*texture);
    }

    void destroy(BufferHandle handle) override
    {
        const BufferSlot slot = handleCast<BufferSlot>(handle);
        VulkanBuffer* buffer = buffers_.get(slot);
        if (!buffer) return;
        if (buffer->mapStaging.buffer) releaseMapStaging(*buffer);
        if (buffer->listed) unlistAddressed(handle);
        for (std::uint32_t i = 0; i < buffer->versionCount; ++i)
        {
            Garbage item;
            item.frame = frameNumber_;
            item.buffer = buffer->versions[i].buffer;
            item.allocation = buffer->versions[i].allocation;
            retire(item);
        }
        buffers_.erase(slot);
    }

    void destroy(ShaderHandle handle) override
    {
        const ShaderSlot slot = handleCast<ShaderSlot>(handle);
        const VulkanShader* shader = shaders_.get(slot);
        if (!shader) return;
        waitForPending(); // they read the module
        vkDestroyShaderModule(device_, shader->module, nullptr);
        vkDestroyShaderModule(device_, shader->textureModule, nullptr);
        shaders_.erase(slot);
    }

    void destroy(PipelineHandle handle) override
    {
        const PipelineSlot slot = handleCast<PipelineSlot>(handle);
        const VulkanPipeline* pipeline = pipelines_.get(slot);
        if (!pipeline) return;
        if (pipeline->pending) waitForPending();
        Garbage item;
        item.frame = frameNumber_;
        item.pipeline = pipeline->pipeline;
        retire(item);
        pipelines_.erase(slot);
    }

    void destroy(TextureHandle handle) override
    {
        const TextureSlotHandle slot = handleCast<TextureSlotHandle>(handle);
        const VulkanTexture* texture = textures_.get(slot);
        if (!texture) return;
        for (size_t i = 0; i < texture->attachmentViews.size(); ++i)
        {
            Garbage view;
            view.frame = frameNumber_;
            view.view = texture->attachmentViews[i].view;
            retire(view);
        }
        for (std::uint32_t i = 0; i < VulkanTexture::kMaxMipViews; ++i)
        {
            if (!texture->mipViews[i]) continue;
            Garbage view;
            view.frame = frameNumber_;
            view.view = texture->mipViews[i];
            retire(view);
        }
        Garbage item;
        item.frame = frameNumber_;
        if (lastOwner(texture->image))
        {
            item.image = texture->image;
            if (releaseMemory(*texture)) item.allocation = texture->allocation;
        }
        item.view = texture->view;
        item.bindlessTexture = texture->bindlessIndex;
        retire(item);
        textures_.erase(slot);
    }

    void destroy(SamplerHandle handle) override
    {
        const SamplerSlotHandle slot = handleCast<SamplerSlotHandle>(handle);
        const VulkanSampler* sampler = samplers_.get(slot);
        if (!sampler) return;
        Garbage item;
        item.frame = frameNumber_;
        item.sampler = sampler->sampler;
        item.bindlessSampler = sampler->bindlessIndex;
        retire(item);
        samplers_.erase(slot);
    }

    QueryHandle createQuery(QueryType type) override
    {
        const bool time = type == QueryType::Time;
        if ((time && !caps_.timerQueries) || (!time && !caps_.occlusionQueries) ||
                (type == QueryType::Samples && !caps_.sampleQueries))
            return QueryHandle();

        VulkanQuery query;
        query.type = type;
        ct::Vector<std::uint32_t>& freeSlots = time ? freeTime_ : freeOcclusion_;
        std::uint32_t& top = time ? timeTop_ : occlusionTop_;
        const std::uint32_t step = time ? 2 : 1;
        for (std::uint32_t i = 0; i < kQuerySlots; ++i)
        {
            if (!freeSlots.empty())
            {
                query.slots[i] = freeSlots[freeSlots.size() - 1];
                freeSlots.pop_back();
            }
            else if (top + step <= kPoolQueries)
            {
                query.slots[i] = top;
                top += step;
            }
            else
            {
                log("createQuery: no query slots left");
                for (std::uint32_t used = 0; used < i; ++used)
                    freeSlots.push_back(query.slots[used]);
                return QueryHandle();
            }
        }
        return handleCast<QueryHandle>(queries_.insert(query));
    }

    void destroy(QueryHandle handle) override
    {
        const QuerySlotHandle slot = handleCast<QuerySlotHandle>(handle);
        const VulkanQuery* query = queries_.get(slot);
        if (!query) return;
        if (query->active >= 0 && query->type != QueryType::Time) endQuery(handle);
        for (std::uint32_t i = 0; i < kQuerySlots; ++i)
        {
            Garbage item;
            item.frame = frameNumber_;
            item.querySlot = query->slots[i];
            item.queryKind = query->type == QueryType::Time ? 2 : 1;
            retire(item);
        }
        queries_.erase(slot);
    }

    void beginQuery(QueryHandle handle) override
    {
        Recording& rec = r();
        if (onList("beginQuery: not on a command list, only on the frame list")) return;
        VulkanQuery* query = queries_.get(handleCast<QuerySlotHandle>(handle));
        if (!query || !frameReady_ || query->active >= 0 ||
                (query->type != QueryType::Time && (!rec.passActive_ || rec.occlusionActive_)))
        {
            log("beginQuery: invalid or already open query, or an occlusion query outside a "
                "render pass");
            return;
        }
        std::uint32_t slot = kQuerySlots;
        for (std::uint32_t i = 0; i < kQuerySlots && slot == kQuerySlots; ++i)
        {
            const std::uint32_t candidate = (query->next + i) % kQuerySlots;
            if (!query->used[candidate] ||
                    query->usedFrame[candidate] + kFramesInFlight <= waitedFrame_)
                slot = candidate;
        }
        if (slot == kQuerySlots)
        {
            log("beginQuery: every copy of this query is still in use by the GPU");
            return;
        }
        query->next = (slot + 1) % kQuerySlots;
        query->active = static_cast<std::int32_t>(slot);
        query->sequence[slot] = 0;
        query->used[slot] = true;
        query->usedFrame[slot] = frameNumber_;

        VkCommandBuffer commands = cmd(rec);
        const std::uint32_t index = query->slots[slot];
        if (query->type != QueryType::Time)
        {
            vkResetQueryPool(device_, occlusionPool_, index, 1);
            vkCmdBeginQuery(commands, occlusionPool_, index,
                    query->type == QueryType::Samples ? VK_QUERY_CONTROL_PRECISE_BIT : 0);
            rec.occlusionActive_ = true;
            rec.openOcclusion_ = handle;
        }
        else
        {
            vkResetQueryPool(device_, timePool_, index, 2);
            vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timePool_, index);
        }
    }

    void endQuery(QueryHandle handle) override
    {
        Recording& rec = r();
        if (onList("endQuery: not on a command list, only on the frame list")) return;
        VulkanQuery* query = queries_.get(handleCast<QuerySlotHandle>(handle));
        if (!query || query->active < 0 || !frameReady_)
        {
            log("endQuery: the query is not open");
            return;
        }
        const std::uint32_t slot = static_cast<std::uint32_t>(query->active);
        query->active = -1;
        query->sequence[slot] = ++querySequence_;

        VkCommandBuffer commands = cmd(rec);
        const std::uint32_t index = query->slots[slot];
        if (query->type != QueryType::Time)
        {
            vkCmdEndQuery(commands, occlusionPool_, index);
            rec.occlusionActive_ = false;
            rec.openOcclusion_ = QueryHandle();
        }
        else
            vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timePool_,
                    index + 1);
    }

    bool queryResult(QueryHandle handle, std::uint64_t* result, bool wait) override
    {
        Recording& rec = r();
        VulkanQuery* query = queries_.get(handleCast<QuerySlotHandle>(handle));
        if (!query || !result) return false;

        const bool time = query->type == QueryType::Time;
        const std::uint32_t count = time ? 2 : 1;
        std::uint64_t bestSequence = 0;
        std::uint32_t bestSlot = 0;
        bool found = false;
        std::uint32_t newest = kQuerySlots;
        if (wait)
            for (std::uint32_t slot = 0; slot < kQuerySlots; ++slot)
                if (query->sequence[slot] != 0 &&
                        (newest == kQuerySlots || query->sequence[slot] > query->sequence[newest]))
                    newest = slot;
        if (wait && newest != kQuerySlots && frameReady_ &&
                query->usedFrame[newest] == frameNumber_)
        {
            if (rec.passActive_ || rec.computeActive_)
            {
                log("queryResult: waiting for a query of this frame needs its pass to be ended");
                return false;
            }
            flush();
        }
        for (std::uint32_t slot = 0; slot < kQuerySlots; ++slot)
        {
            if (query->sequence[slot] == 0 || query->sequence[slot] < bestSequence) continue;
            if (wait && slot != newest) continue;
            std::uint64_t data[4] = { 0, 0, 0, 0 };
            const VkResult status = vkGetQueryPoolResults(device_,
                    time ? timePool_ : occlusionPool_, query->slots[slot], count, sizeof(data),
                    data, sizeof(std::uint64_t) * 2,
                    VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT |
                            (wait ? static_cast<VkQueryResultFlags>(VK_QUERY_RESULT_WAIT_BIT)
                                  : 0u));
            if (status != VK_SUCCESS && status != VK_NOT_READY) continue;
            if (data[1] == 0 || (time && data[3] == 0)) continue;

            found = true;
            bestSequence = query->sequence[slot];
            bestSlot = slot;
            if (time)
                *result = static_cast<std::uint64_t>(
                        static_cast<double>((data[2] - data[0]) & timestampMask_) *
                        timestampPeriod_);
            else
                *result = query->type == QueryType::Samples ? data[0] : (data[0] ? 1 : 0);
        }
        if (found) query->sequence[bestSlot] = 0;
        return found;
    }

    void setVSync(bool enabled, bool mailbox) override
    {
        if (vsync_ == enabled && mailbox_ == mailbox) return;
        vsync_ = enabled;
        mailbox_ = mailbox;
        presentModeDirty_ = true;
    }

    VkPresentModeKHR choosePresentMode(VkSurfaceKHR surface) const
    {
        if (vsync_) return VK_PRESENT_MODE_FIFO_KHR;
        std::uint32_t count = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface, &count, nullptr);
        ct::Vector<VkPresentModeKHR> modes;
        modes.resize(count);
        vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface, &count, modes.data());
        bool mailbox = false;
        bool immediate = false;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) immediate = true;
            if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) mailbox = true;
        }
        // Mailbox asked for: never tear, so FIFO when the surface has no mailbox.
        if (mailbox_) return mailbox ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
        if (immediate) return VK_PRESENT_MODE_IMMEDIATE_KHR;
        return mailbox ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
    }

    void beginFrame() override
    {
        if (frameReady_ || framePending_) present();
        if (deviceLost_) return;
        trimPrepared(false);
        frameSubmitted_ = false;
        mainWindow_.acquired = false;
        for (VulkanWindow* extra: swapchains_) extra->acquired = false;

        bool windowReady = offscreen_ || mainWindow_.surface || createMainSurface();
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        if (windowReady)
            window_->platform.framebufferSize(window_->platform.user, &width, &height);
        windowReady = windowReady && width > 0 && height > 0;
        if (windowReady && (window_->images.empty() || width != window_->requestedWidth ||
                                   height != window_->requestedHeight || presentModeDirty_))
        {
            presentModeDirty_ = false;
            window_->requestedWidth = width;
            window_->requestedHeight = height;
            windowReady = rebuildSwapchain();
        }

        Frame& frame = frames_[frameIndex_];
        if (!checkDevice(vkWaitForFences(device_, 1, &frame.inFlight, VK_TRUE, UINT64_MAX)) ||
                !waitQueues(frame))
            return;
        waitedFrame_ = frameNumber_;
        collectGarbage(false);
        FramePools& pools = descriptorPools_[frameIndex_];
        for (std::size_t p = 0; p < pools.pools.size() && p <= pools.current; ++p)
            vkResetDescriptorPool(device_, pools.pools[p], 0);
        pools.current = 0;
        frame.usedMain = 0;
        resetLists(frame);
        main_.pools = &pools;
        main_.commands_ = VK_NULL_HANDLE;
        resetBound(main_);
        segmentCount_ = 0;
        mainWaitCount_ = 0;
        lastMainSegment_ = kMaxSegments;
        ++listEpoch_;
        tlsRecording = nullptr;
        frameThread_ = &tlsThreadMark;

        if (windowReady && offscreen_)
        {
            window_->imageIndex =
                    (window_->imageIndex + 1) % static_cast<std::uint32_t>(window_->images.size());
            mainWindow_.acquired = true;
        }
        else if (windowReady)
        {
            const VkResult acquired = vkAcquireNextImageKHR(device_, window_->swapchain, UINT64_MAX,
                    frame.imageAvailable, VK_NULL_HANDLE, &window_->imageIndex);
            if (!checkDevice(acquired)) return;
            if (acquired == VK_SUCCESS || acquired == VK_SUBOPTIMAL_KHR)
                mainWindow_.acquired = true;
            else if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
                rebuildSwapchain();
            else if (acquired == VK_ERROR_SURFACE_LOST_KHR)
                releaseSurface();
            else
                log("Vulkan: could not acquire a swapchain image");
        }

        vkResetFences(device_, 1, &frame.inFlight);
        frameReady_ = true;
    }

    void beginRenderPass(const RenderPassDesc& desc) override
    {
        Recording& rec = r();
        rec.passActive_ = false;
        rec.passOffscreen_ = desc.colorCount > 0 || desc.depth.texture.valid();
        rec.passTargetCount_ = 0;
        if (rec.computeActive_)
        {
            log("beginRenderPass: a compute pass is still open");
            return;
        }
        rec.passSkipped_ = false;
        if (!rec.implicit && (rec.queue != Queue::Graphics || !rec.passOffscreen_))
        {
            log("beginRenderPass: a command list draws only on the graphics queue, and only to "
                "textures");
            rec.passSkipped_ = true;
            return;
        }
        if (!frameReady_ && !rec.passOffscreen_) return;
        if (!frameReady_)
        {
            log("beginRenderPass: no frame in progress");
            return;
        }

        VkCommandBuffer commands = cmd(rec);
        VkRenderingAttachmentInfo colors[RenderPassDesc::kMaxColorTargets] = {};
        VkRenderingAttachmentInfo depth = {};
        VkRenderingInfo rendering = {};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.layerCount = 1;
        TargetFormats formats;
        bool hasStencil = !rec.passOffscreen_;

        if (rec.passOffscreen_)
        {
            if (desc.colorCount > RenderPassDesc::kMaxColorTargets)
            {
                log("beginRenderPass: invalid or unsupported render targets");
                return;
            }
            VkImageView views[RenderPassDesc::kMaxColorTargets + 1] = {};
            VkImageView resolveViews[RenderPassDesc::kMaxColorTargets + 1] = {};
            formats.window = false;
            formats.colorCount = desc.colorCount;
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            for (std::uint32_t i = 0; i <= desc.colorCount; ++i)
            {
                const bool isDepth = i == desc.colorCount;
                const RenderTarget& target = isDepth ? desc.depth : desc.colors[i];
                if (isDepth && !target.texture.valid()) continue;

                VulkanTexture* texture =
                        textures_.get(handleCast<TextureSlotHandle>(target.texture));
                if (!texture || !(texture->usage & kTextureRenderTarget) ||
                        isDepthFormat(texture->format) != isDepth ||
                        target.mip >= texture->mipLevels ||
                        target.layer >= layerCount(*texture, target.mip) ||
                        (rec.passTargetCount_ > 0 && texture->samples != formats.samples))
                {
                    log("beginRenderPass: invalid or unsupported render targets");
                    rec.passTargetCount_ = 0;
                    return;
                }
                formats.samples = texture->samples;
                takeMemory(*texture, commands);
                views[i] = attachmentView(*texture, target.mip, target.layer);
                if (!views[i])
                {
                    log("beginRenderPass: could not create a view of the render target");
                    rec.passTargetCount_ = 0;
                    return;
                }
                const std::uint32_t targetWidth = mipSize(texture->width, target.mip);
                const std::uint32_t targetHeight = mipSize(texture->height, target.mip);
                if (rec.passTargetCount_ > 0 && (targetWidth != width || targetHeight != height))
                {
                    log("beginRenderPass: the render targets have different sizes");
                    rec.passTargetCount_ = 0;
                    return;
                }
                width = targetWidth;
                height = targetHeight;
                if (isDepth) formats.depth = texture->format;
                else
                    formats.colors[i] = texture->format;

                if (transientLoad(desc, texture->usage, isDepth))
                {
                    log("beginRenderPass: a transient render target cannot be loaded");
                    rec.passTargetCount_ = 0;
                    return;
                }
                PassTarget& pass = rec.passTargets_[rec.passTargetCount_++];
                pass.image = texture->image;
                pass.aspect = aspectOf(texture->format);
                pass.mip = target.mip;
                pass.layer = texture->type == TextureType::Texture3D ? 0 : target.layer;
                pass.layers =
                        texture->type == TextureType::Texture3D ? VK_REMAINING_ARRAY_LAYERS : 1;
                pass.layout = isDepth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                      : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                pass.transient = (texture->usage & kTextureTransient) != 0;
            }
            for (std::uint32_t i = 0; i <= desc.colorCount; ++i)
            {
                const bool isDepth = i == desc.colorCount;
                const RenderTarget& target = isDepth ? desc.depthResolve : desc.resolves[i];
                if (!target.texture.valid()) continue;

                VulkanTexture* texture =
                        textures_.get(handleCast<TextureSlotHandle>(target.texture));
                const TextureFormat format = isDepth ? formats.depth : formats.colors[i];
                if (!texture || !(texture->usage & kTextureRenderTarget) || formats.samples < 2 ||
                        (texture->usage & kTextureTransient) ||
                        texture->samples != 1 || texture->format != format ||
                        target.mip >= texture->mipLevels ||
                        target.layer >= layerCount(*texture, target.mip) ||
                        mipSize(texture->width, target.mip) != width ||
                        mipSize(texture->height, target.mip) != height)
                {
                    log("beginRenderPass: invalid resolve targets");
                    rec.passTargetCount_ = 0;
                    return;
                }
                takeMemory(*texture, commands);
                resolveViews[i] = attachmentView(*texture, target.mip, target.layer);
                if (!resolveViews[i])
                {
                    log("beginRenderPass: could not create a view of the render target");
                    rec.passTargetCount_ = 0;
                    return;
                }
                PassTarget& pass = rec.passTargets_[rec.passTargetCount_++];
                pass.image = texture->image;
                pass.aspect = aspectOf(texture->format);
                pass.mip = target.mip;
                pass.layer = texture->type == TextureType::Texture3D ? 0 : target.layer;
                pass.layers =
                        texture->type == TextureType::Texture3D ? VK_REMAINING_ARRAY_LAYERS : 1;
                pass.layout = isDepth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                      : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            }
            for (std::uint32_t i = 0; i < rec.passTargetCount_; ++i)
                imageBarrier(commands, rec.passTargets_[i].image, rec.passTargets_[i].aspect,
                        rec.passTargets_[i].mip, 1, rec.passTargets_[i].layer,
                        rec.passTargets_[i].layers,
                        rec.passTargets_[i].transient ? rec.passTargets_[i].layout
                                                      : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        rec.passTargets_[i].layout);

            for (std::uint32_t i = 0; i < desc.colorCount; ++i)
            {
                colors[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                colors[i].imageView = views[i];
                colors[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                colors[i].loadOp = toLoadOp(desc.colorLoad);
                colors[i].storeOp = desc.colorStore == StoreOp::Store
                                            ? VK_ATTACHMENT_STORE_OP_STORE
                                            : VK_ATTACHMENT_STORE_OP_DONT_CARE;
                if (resolveViews[i])
                {
                    colors[i].resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
                    colors[i].resolveImageView = resolveViews[i];
                    colors[i].resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                }
                for (int c = 0; c < 4; ++c)
                {
                    if (isUIntFormat(formats.colors[i]))
                        colors[i].clearValue.color.uint32[c] =
                                static_cast<std::uint32_t>(desc.clearColor[c]);
                    else
                        colors[i].clearValue.color.float32[c] = desc.clearColor[c];
                }
            }
            rendering.colorAttachmentCount = desc.colorCount;
            rendering.pColorAttachments = colors;
            if (desc.depth.texture.valid())
            {
                depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                depth.imageView = views[desc.colorCount];
                depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depth.loadOp = toLoadOp(desc.depthLoad);
                depth.storeOp = desc.depthStore == StoreOp::Store
                                        ? VK_ATTACHMENT_STORE_OP_STORE
                                        : VK_ATTACHMENT_STORE_OP_DONT_CARE;
                depth.clearValue.depthStencil.depth = desc.clearDepth;
                if (resolveViews[desc.colorCount])
                {
                    depth.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
                    depth.resolveImageView = resolveViews[desc.colorCount];
                    depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                }
                rendering.pDepthAttachment = &depth;
                hasStencil = formats.depth == TextureFormat::Depth24Stencil8;
            }
            rec.passWidth_ = width;
            rec.passHeight_ = height;
        }
        else
        {
            if (desc.swapchain.valid() ? !useSwapchain(desc.swapchain) : !mainWindow_.acquired)
            {
                rec.passSkipped_ = true;
                return;
            }
            SwapchainImage& target = window_->images[window_->imageIndex];
            transition(commands, target,
                    desc.colorLoad == LoadOp::Load ? target.layout : VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            transitionDepth(commands,
                    desc.depthLoad == LoadOp::Load || desc.stencilLoad == LoadOp::Load);

            colors[0].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            colors[0].imageView = target.view;
            colors[0].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colors[0].loadOp = toLoadOp(desc.colorLoad);
            colors[0].storeOp = desc.colorStore == StoreOp::Store
                                        ? VK_ATTACHMENT_STORE_OP_STORE
                                        : VK_ATTACHMENT_STORE_OP_DONT_CARE;
            for (int c = 0; c < 4; ++c) colors[0].clearValue.color.float32[c] = desc.clearColor[c];

            depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            depth.imageView = window_->depthView;
            depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depth.loadOp = toLoadOp(desc.depthLoad);
            depth.storeOp = desc.depthStore == StoreOp::Store ? VK_ATTACHMENT_STORE_OP_STORE
                                                              : VK_ATTACHMENT_STORE_OP_DONT_CARE;
            depth.clearValue.depthStencil.depth = desc.clearDepth;

            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = colors;
            rendering.pDepthAttachment = &depth;
            rec.passWidth_ = window_->extent.width;
            rec.passHeight_ = window_->extent.height;
            window_ = &mainWindow_;
        }

        VkRenderingAttachmentInfo stencil = depth;
        stencil.loadOp = toLoadOp(desc.stencilLoad);
        stencil.clearValue.depthStencil.stencil = desc.clearStencil;
        if (hasStencil) rendering.pStencilAttachment = &stencil;

        rendering.renderArea.extent.width = rec.passWidth_;
        rendering.renderArea.extent.height = rec.passHeight_;
        vkCmdBeginRendering(commands, &rendering);

        vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
        const float noColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        vkCmdSetBlendConstants(commands, noColor);

        rec.passActive_ = true;
        rec.passFormats_ = formats;
        rec.pipeline_ = PipelineHandle();
        rec.boundPipeline_ = VK_NULL_HANDLE;
        rec.boundLayout_ = VK_NULL_HANDLE;
        rec.pushLayout_ = VK_NULL_HANDLE;
        rec.indexBuffer_ = BufferHandle();
        for (std::uint32_t i = 0; i < PipelineDesc::kMaxVertexBuffers; ++i)
        {
            rec.vertexBuffers_[i] = BufferHandle();
            rec.vertexOffsets_[i] = 0;
        }
        rec.storageDirty_ = true;
        rec.vertexDirty_ = true;
        rec.indexDirty_ = true;
        rec.uniformDirty_ = true;
        rec.textureDirty_ = true;

        Viewport viewport;
        viewport.width = static_cast<float>(rec.passWidth_);
        viewport.height = static_cast<float>(rec.passHeight_);
        setViewport(viewport);
        Rect scissor;
        scissor.width = rec.passWidth_;
        scissor.height = rec.passHeight_;
        setScissor(scissor);
    }

    void setViewport(const Viewport& viewport) override
    {
        Recording& rec = r();
        if (!rec.passActive_) return;
        VkViewport converted;
        converted.x = viewport.x;
        converted.width = viewport.width;
        converted.minDepth = viewport.minDepth;
        converted.maxDepth = viewport.maxDepth;
        if (rec.passOffscreen_)
        {
            converted.y = static_cast<float>(rec.passHeight_) - (viewport.y + viewport.height);
            converted.height = viewport.height;
        }
        else
        {
            converted.y = viewport.y + viewport.height;
            converted.height = -viewport.height;
        }
        vkCmdSetViewport(cmd(rec), 0, 1, &converted);
    }

    void setScissor(const Rect& rect) override
    {
        Recording& rec = r();
        if (!rec.passActive_) return;
        std::int64_t left = rect.x < 0 ? 0 : rect.x;
        std::int64_t top = rect.y < 0 ? 0 : rect.y;
        std::int64_t right = static_cast<std::int64_t>(rect.x) + rect.width;
        std::int64_t bottom = static_cast<std::int64_t>(rect.y) + rect.height;
        if (right > rec.passWidth_) right = rec.passWidth_;
        if (bottom > rec.passHeight_) bottom = rec.passHeight_;
        if (right < left) right = left;
        if (bottom < top) bottom = top;

        VkRect2D scissor;
        scissor.offset.x = static_cast<std::int32_t>(left);
        scissor.offset.y =
                static_cast<std::int32_t>(rec.passOffscreen_ ? rec.passHeight_ - bottom : top);
        scissor.extent.width = static_cast<std::uint32_t>(right - left);
        scissor.extent.height = static_cast<std::uint32_t>(bottom - top);
        vkCmdSetScissor(cmd(rec), 0, 1, &scissor);
    }

    void setStencilReference(std::uint32_t reference) override
    {
        if (!r().passActive_) return;
        vkCmdSetStencilReference(cmd(), VK_STENCIL_FACE_FRONT_AND_BACK, reference);
    }

    void setBlendConstants(const float color[4]) override
    {
        if (!r().passActive_ || !color) return;
        vkCmdSetBlendConstants(cmd(), color);
    }

    void bindPipeline(PipelineHandle handle) override
    {
        Recording& rec = r();
        rec.pipeline_ = handle;
        rec.vertexDirty_ = true;
    }

    void bindVertexBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset) override
    {
        Recording& rec = r();
        if (slot >= PipelineDesc::kMaxVertexBuffers)
        {
            log("bindVertexBuffer: slot out of range");
            return;
        }
        rec.vertexBuffers_[slot] = handle;
        rec.vertexOffsets_[slot] = offset;
        rec.vertexDirty_ = true;
    }

    void bindIndexBuffer(BufferHandle handle) override
    {
        Recording& rec = r();
        rec.indexBuffer_ = handle;
        rec.indexDirty_ = true;
    }

    void bindUniformBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) override
    {
        Recording& rec = r();
        const VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->usage != BufferUsage::Uniform || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size ||
                slot >= kMaxUniformSlots || offset % caps_.uniformBufferOffsetAlignment != 0 ||
                size > caps_.maxUniformBlockSize)
        {
            log("bindUniformBuffer: invalid buffer handle, range, alignment or slot");
            return;
        }
        rec.uniformBindings_[slot].handle = handle;
        rec.uniformBindings_[slot].offset = offset;
        rec.uniformBindings_[slot].size = size;
        rec.uniformDirty_ = true;
    }

    void bindTexture(std::uint32_t slot, TextureHandle texture, SamplerHandle sampler) override
    {
        Recording& rec = r();
        const VulkanTexture* bound = textures_.get(handleCast<TextureSlotHandle>(texture));
        if (slot >= kMaxTextureSlots || !bound || (bound->usage & kTextureTransient) ||
                (bound->samples > 1 && !(bound->usage & kTextureSampled)) ||
                !samplers_.contains(handleCast<SamplerSlotHandle>(sampler)))
        {
            log("bindTexture: invalid texture handle, sampler handle or slot");
            return;
        }
        rec.textureBindings_[slot].texture = texture;
        rec.textureBindings_[slot].sampler = sampler;
        rec.textureBindings_[slot].mip = kAllMips;
        rec.textureDirty_ = true;
    }

    void setPushConstants(std::uint32_t offset, const void* data, std::uint32_t size) override
    {
        Recording& rec = r();
        if (!data || offset % 4 != 0 || size % 4 != 0 || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > kMaxPushConstantSize)
        {
            log("setPushConstants: offset and size must be multiples of 4 inside "
                "kMaxPushConstantSize");
            return;
        }
        memcpy(reinterpret_cast<std::uint8_t*>(rec.pushData_) + offset, data, size);
        rec.pushLayout_ = VK_NULL_HANDLE;
    }

    void pushConstants(const VulkanPipeline& pipeline, VkCommandBuffer commands)
    {
        Recording& rec = r();
        if (pipeline.pushSize == 0 || rec.pushLayout_ == pipeline.layout) return;
        vkCmdPushConstants(commands, pipeline.layout, pipeline.pushStages, 0, pipeline.pushSize,
                rec.pushData_);
        rec.pushLayout_ = pipeline.layout;
    }

    void bindTextureMip(std::uint32_t slot, TextureHandle texture, std::uint32_t mip,
            SamplerHandle sampler) override
    {
        Recording& rec = r();
        const VulkanTexture* bound = textures_.get(handleCast<TextureSlotHandle>(texture));
        if (slot >= kMaxTextureSlots || !bound || (bound->usage & kTextureTransient) || bound->samples > 1 ||
                isDepthFormat(bound->format) || mip >= bound->mipLevels ||
                mip >= VulkanTexture::kMaxMipViews ||
                !samplers_.contains(handleCast<SamplerSlotHandle>(sampler)))
        {
            log("bindTextureMip: invalid texture handle, mip, sampler handle or slot");
            return;
        }
        rec.textureBindings_[slot].texture = texture;
        rec.textureBindings_[slot].sampler = sampler;
        rec.textureBindings_[slot].mip = mip;
        rec.textureDirty_ = true;
    }

    void draw(std::uint32_t vertexCount, std::uint32_t firstVertex, std::uint32_t instanceCount,
            std::uint32_t firstInstance) override
    {
        if (!prepareDraw(static_cast<std::uint64_t>(firstVertex) + vertexCount, instanceCount,
                    firstInstance))
            return;
        vkCmdDraw(cmd(), vertexCount, instanceCount, firstVertex, firstInstance);
    }

    void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex,
            std::uint32_t instanceCount, std::int32_t baseVertex,
            std::uint32_t firstInstance) override
    {
        Recording& rec = r();
        VulkanBuffer* indices = buffers_.get(handleCast<BufferSlot>(rec.indexBuffer_));
        if (!indices || indices->usage != BufferUsage::Index)
        {
            log("drawIndexed: no valid index buffer bound");
            return;
        }
        const bool wide = indices->indexFormat == IndexFormat::UInt32;
        const std::uint64_t indexSize = wide ? 4 : 2;
        if ((static_cast<std::uint64_t>(firstIndex) + indexCount) * indexSize > indices->size)
        {
            log("drawIndexed: index range is outside the index buffer");
            return;
        }
        if (!prepareDraw(0, instanceCount, firstInstance)) return;

        VkCommandBuffer commands = cmd(rec);
        BufferVersion& version = indices->versions[indices->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        if (rec.indexDirty_)
        {
            vkCmdBindIndexBuffer(commands, version.buffer, 0,
                    wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
            rec.indexDirty_ = false;
        }
        vkCmdDrawIndexed(commands, indexCount, instanceCount, firstIndex, baseVertex,
                firstInstance);
    }

    void drawIndirect(BufferHandle handle, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride) override
    {
        VulkanBuffer* arguments =
                indirectBuffer(handle, offset, drawCount, stride, sizeof(DrawIndirectCommand));
        if (!arguments || !prepareDraw(0, 1)) return;

        const std::uint32_t step = stride ? stride : sizeof(DrawIndirectCommand);
        BufferVersion& version = arguments->versions[arguments->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        VkCommandBuffer commands = cmd();
        if (multiDrawIndirect_ || drawCount == 1)
            vkCmdDrawIndirect(commands, version.buffer, offset, drawCount, step);
        else
            for (std::uint32_t i = 0; i < drawCount; ++i)
                vkCmdDrawIndirect(commands, version.buffer, offset + i * step, 1, step);
    }

    void drawIndexedIndirect(BufferHandle handle, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride) override
    {
        Recording& rec = r();
        VulkanBuffer* arguments = indirectBuffer(handle, offset, drawCount, stride,
                sizeof(DrawIndexedIndirectCommand));
        if (!arguments) return;
        VulkanBuffer* indices = buffers_.get(handleCast<BufferSlot>(rec.indexBuffer_));
        if (!indices || indices->usage != BufferUsage::Index)
        {
            log("drawIndexedIndirect: no valid index buffer bound");
            return;
        }
        if (!prepareDraw(0, 1)) return;

        VkCommandBuffer commands = cmd(rec);
        BufferVersion& indexVersion = indices->versions[indices->current];
        markUsed(indexVersion.lastUsedFrame, frameNumber_);
        if (rec.indexDirty_)
        {
            vkCmdBindIndexBuffer(commands, indexVersion.buffer, 0,
                    indices->indexFormat == IndexFormat::UInt32 ? VK_INDEX_TYPE_UINT32
                                                                : VK_INDEX_TYPE_UINT16);
            rec.indexDirty_ = false;
        }
        const std::uint32_t step = stride ? stride : sizeof(DrawIndexedIndirectCommand);
        BufferVersion& version = arguments->versions[arguments->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        if (multiDrawIndirect_ || drawCount == 1)
            vkCmdDrawIndexedIndirect(commands, version.buffer, offset, drawCount, step);
        else
            for (std::uint32_t i = 0; i < drawCount; ++i)
                vkCmdDrawIndexedIndirect(commands, version.buffer, offset + i * step, 1, step);
    }

    void drawIndirectCount(BufferHandle handle, std::uint32_t offset, BufferHandle count,
            std::uint32_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride) override
    {
        VulkanBuffer* counts = countBuffer(count, countOffset);
        VulkanBuffer* arguments = counts ? indirectBuffer(handle, offset, maxDrawCount, stride,
                                                   sizeof(DrawIndirectCommand))
                                         : nullptr;
        if (!arguments || !prepareDraw(0, 1)) return;
        BufferVersion& version = arguments->versions[arguments->current];
        BufferVersion& countVersion = counts->versions[counts->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        markUsed(countVersion.lastUsedFrame, frameNumber_);
        vkCmdDrawIndirectCount(cmd(), version.buffer, offset, countVersion.buffer, countOffset,
                maxDrawCount, stride ? stride : sizeof(DrawIndirectCommand));
    }

    void drawIndexedIndirectCount(BufferHandle handle, std::uint32_t offset, BufferHandle count,
            std::uint32_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride) override
    {
        VulkanBuffer* counts = countBuffer(count, countOffset);
        VulkanBuffer* arguments = counts ? indirectBuffer(handle, offset, maxDrawCount, stride,
                                                   sizeof(DrawIndexedIndirectCommand))
                                         : nullptr;
        if (!arguments || !bindIndices() || !prepareDraw(0, 1)) return;
        BufferVersion& version = arguments->versions[arguments->current];
        BufferVersion& countVersion = counts->versions[counts->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        markUsed(countVersion.lastUsedFrame, frameNumber_);
        vkCmdDrawIndexedIndirectCount(cmd(), version.buffer, offset, countVersion.buffer,
                countOffset, maxDrawCount, stride ? stride : sizeof(DrawIndexedIndirectCommand));
    }

    bool bindIndices()
    {
        Recording& rec = r();
        VulkanBuffer* indices = buffers_.get(handleCast<BufferSlot>(rec.indexBuffer_));
        if (!indices || indices->usage != BufferUsage::Index)
        {
            log("drawIndexedIndirectCount: no valid index buffer bound");
            return false;
        }
        BufferVersion& indexVersion = indices->versions[indices->current];
        markUsed(indexVersion.lastUsedFrame, frameNumber_);
        if (rec.indexDirty_)
        {
            vkCmdBindIndexBuffer(cmd(rec), indexVersion.buffer, 0,
                    indices->indexFormat == IndexFormat::UInt32 ? VK_INDEX_TYPE_UINT32
                                                                : VK_INDEX_TYPE_UINT16);
            rec.indexDirty_ = false;
        }
        return true;
    }

    VulkanBuffer* countBuffer(BufferHandle handle, std::uint32_t offset)
    {
        VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!caps_.indirectCount || !buffer ||
                (buffer->usage != BufferUsage::Indirect && buffer->usage != BufferUsage::Storage) ||
                offset % 4 != 0 || static_cast<std::uint64_t>(offset) + 4 > buffer->size)
        {
            log("drawIndirectCount: not supported, or invalid count buffer or offset");
            return nullptr;
        }
        return buffer;
    }

    void drawMesh(std::uint32_t x, std::uint32_t y, std::uint32_t z) override
    {
        if (!caps_.meshShaders || x > caps_.maxMeshGroups || y > caps_.maxMeshGroups ||
                z > caps_.maxMeshGroups || static_cast<std::uint64_t>(x) * y * z > meshGroupTotal_)
        {
            log("drawMesh: no mesh shaders, or more groups than the device allows");
            return;
        }
        if (x == 0 || y == 0 || z == 0 || !prepareDraw(0, 1, 0, true)) return;
        drawMeshTasks_(cmd(), x, y, z);
    }

    void drawMeshIndirect(BufferHandle handle, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride) override
    {
        if (!caps_.meshShaders)
        {
            log("drawMeshIndirect: mesh shaders need Caps::meshShaders");
            return;
        }
        VulkanBuffer* arguments =
                indirectBuffer(handle, offset, drawCount, stride, sizeof(DispatchIndirectCommand));
        if (!arguments || !prepareDraw(0, 1, 0, true)) return;

        const std::uint32_t step = stride ? stride : sizeof(DispatchIndirectCommand);
        BufferVersion& version = arguments->versions[arguments->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        VkCommandBuffer commands = cmd();
        if (multiDrawIndirect_ || drawCount == 1)
            drawMeshTasksIndirect_(commands, version.buffer, offset, drawCount, step);
        else
            for (std::uint32_t i = 0; i < drawCount; ++i)
                drawMeshTasksIndirect_(commands, version.buffer, offset + i * step, 1, step);
    }

    void drawFeedback(BufferHandle, std::uint32_t, std::uint32_t, std::uint32_t) override
    {
        log("drawFeedback: transform feedback is not available on Vulkan");
    }

    void beginComputePass() override
    {
        Recording& rec = r();
        if (rec.passActive_ || rec.computeActive_ || !frameReady_)
        {
            log("beginComputePass: needs a frame in progress and no other pass open");
            return;
        }
        if (rec.queue == Queue::Transfer)
        {
            log("beginComputePass: a transfer list records copies only");
            return;
        }
        rec.computeActive_ = true;
        writeBarrier(cmd(rec), VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        rec.pipeline_ = PipelineHandle();
        rec.boundPipeline_ = VK_NULL_HANDLE;
        rec.boundLayout_ = VK_NULL_HANDLE;
        rec.pushLayout_ = VK_NULL_HANDLE;
        rec.uniformDirty_ = true;
        rec.textureDirty_ = true;
        rec.storageDirty_ = true;
        rec.imageDirty_ = true;
    }

    void bindStorageBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) override
    {
        Recording& rec = r();
        const VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->usage != BufferUsage::Storage || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size ||
                slot >= PipelineDesc::kMaxStorageBuffers ||
                offset % caps_.storageBufferOffsetAlignment != 0)
        {
            log("bindStorageBuffer: invalid buffer handle, range, alignment or slot");
            return;
        }
        rec.storageBindings_[slot].handle = handle;
        rec.storageBindings_[slot].offset = offset;
        rec.storageBindings_[slot].size = size;
        rec.storageDirty_ = true;
    }

    AccelerationStructureHandle createAccelerationStructure(
            const AccelerationStructureDesc& desc) override
    {
        if (onList("createAccelerationStructure: not on a command list"))
            return AccelerationStructureHandle();
        if (!caps_.rayQuery || r().passActive_)
        {
            log("createAccelerationStructure: needs Caps::rayQuery and no open render pass");
            return AccelerationStructureHandle();
        }
        ct::Vector<VkAccelerationStructureGeometryKHR> geometries;
        ct::Vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
        ct::Vector<std::uint32_t> counts;
        if (desc.top ? desc.maxInstances == 0 : !bottomGeometry(desc, geometries, ranges))
        {
            log("createAccelerationStructure: a top level needs maxInstances, a bottom level "
                "triangles inside valid vertex and index buffers");
            return AccelerationStructureHandle();
        }
        if (desc.top)
        {
            geometries.push_back(instanceGeometry(0));
            VkAccelerationStructureBuildRangeInfoKHR range = {};
            ranges.push_back(range);
            counts.push_back(desc.maxInstances);
        }
        else
            for (std::size_t i = 0; i < ranges.size(); ++i)
                counts.push_back(ranges[i].primitiveCount);

        VkAccelerationStructureBuildGeometryInfoKHR build = {};
        build.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
        build.type = desc.top ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
                              : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        build.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        if (desc.allowUpdate && !desc.top)
            build.flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
        build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        build.geometryCount = static_cast<std::uint32_t>(geometries.size());
        build.pGeometries = geometries.data();
        VkAccelerationStructureBuildSizesInfoKHR sizes = {};
        sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        accelSizes_(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, counts.data(),
                &sizes);

        VulkanAccel accel;
        accel.top = desc.top;
        accel.maxInstances = desc.maxInstances;
        accel.scratchSize = sizes.buildScratchSize;
        accel.updateScratchSize = sizes.updateScratchSize;
        accel.flags = build.flags;
        if (build.flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR)
            for (std::uint32_t i = 0; i < desc.geometryCount; ++i)
                accel.geometries.push_back(desc.geometries[i]);
        if (!rawBuffer(sizes.accelerationStructureSize,
                    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false, desc.debugName,
                    accel.storage))
            return AccelerationStructureHandle();
        VkAccelerationStructureCreateInfoKHR info = {};
        info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        info.buffer = accel.storage.buffer;
        info.size = sizes.accelerationStructureSize;
        info.type = build.type;
        if (createAccel_(device_, &info, nullptr, &accel.handle) != VK_SUCCESS)
        {
            log("createAccelerationStructure: could not create the structure");
            vkDestroyBuffer(device_, accel.storage.buffer, nullptr);
            memory_.free(accel.storage.allocation);
            return AccelerationStructureHandle();
        }
        setName(VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR, (std::uint64_t) accel.handle,
                desc.debugName);
        VkAccelerationStructureDeviceAddressInfoKHR address = {};
        address.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
        address.accelerationStructure = accel.handle;
        accel.address = accelAddress_(device_, &address);
        if (!desc.top)
        {
            build.dstAccelerationStructure = accel.handle;
            accel.built = recordBuild(build, ranges.data(), sizes.buildScratchSize);
        }
        return handleCast<AccelerationStructureHandle>(accels_.insert(accel));
    }

    void destroy(AccelerationStructureHandle handle) override
    {
        const AccelSlot slot = handleCast<AccelSlot>(handle);
        const VulkanAccel* accel = accels_.get(slot);
        if (!accel) return;
        Garbage item;
        item.frame = frameNumber_;
        item.accel = accel->handle;
        item.buffer = accel->storage.buffer;
        item.allocation = accel->storage.allocation;
        retire(item);
        accels_.erase(slot);
    }

    void buildTopLevel(AccelerationStructureHandle handle, const RayInstance* instances,
            std::uint32_t count) override
    {
        VulkanAccel* top = accels_.get(handleCast<AccelSlot>(handle));
        if (onList("buildTopLevel: not on a command list")) return;
        if (!top || !top->top || count > top->maxInstances || (count && !instances) ||
                r().passActive_)
        {
            log("buildTopLevel: not a top level, more instances than maxInstances, or inside a "
                "render pass");
            return;
        }
        BufferVersion staging;
        const VkDeviceSize bytes = sizeof(VkAccelerationStructureInstanceKHR) * (count ? count : 1);
        if (!rawBuffer(bytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
                    true, nullptr, staging))
            return;
        VkAccelerationStructureInstanceKHR* written =
                static_cast<VkAccelerationStructureInstanceKHR*>(staging.mapped);
        bool valid = true;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const VulkanAccel* bottom = accels_.get(handleCast<AccelSlot>(instances[i].bottom));
            if (!bottom || bottom->top || !bottom->built) valid = false;
            VkAccelerationStructureInstanceKHR instance = {};
            memcpy(&instance.transform, instances[i].transform, sizeof(instance.transform));
            instance.instanceCustomIndex = instances[i].id & 0xFFFFFF;
            instance.mask = instances[i].mask;
            instance.flags = instances[i].cullDisable
                                     ? VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR
                                     : 0;
            instance.accelerationStructureReference = bottom ? bottom->address : 0;
            written[i] = instance;
        }
        Garbage item;
        item.frame = frameNumber_;
        item.buffer = staging.buffer;
        item.allocation = staging.allocation;
        retire(item);
        if (!valid)
        {
            log("buildTopLevel: an instance has no built bottom level");
            return;
        }
        VkAccelerationStructureGeometryKHR geometry = instanceGeometry(staging.address);
        VkAccelerationStructureBuildRangeInfoKHR range = {};
        range.primitiveCount = count;
        VkAccelerationStructureBuildGeometryInfoKHR build = {};
        build.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
        build.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
        build.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        build.geometryCount = 1;
        build.pGeometries = &geometry;
        build.dstAccelerationStructure = top->handle;
        top->built = recordBuild(build, &range, top->scratchSize);
    }

    void refitBottomLevel(AccelerationStructureHandle handle) override
    {
        if (onList("refitBottomLevel: not on a command list")) return;
        VulkanAccel* bottom = accels_.get(handleCast<AccelSlot>(handle));
        ct::Vector<VkAccelerationStructureGeometryKHR> geometries;
        ct::Vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
        AccelerationStructureDesc desc;
        if (bottom)
        {
            desc.geometries = bottom->geometries.data();
            desc.geometryCount = static_cast<std::uint32_t>(bottom->geometries.size());
        }
        if (!bottom || bottom->top || !bottom->built ||
                !(bottom->flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR) ||
                r().passActive_ || !bottomGeometry(desc, geometries, ranges))
        {
            log("refitBottomLevel: not a built bottom level made with allowUpdate, its buffers "
                "are gone, or inside a render pass");
            return;
        }
        VkAccelerationStructureBuildGeometryInfoKHR build = {};
        build.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
        build.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        build.flags = bottom->flags;
        build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
        build.geometryCount = static_cast<std::uint32_t>(geometries.size());
        build.pGeometries = geometries.data();
        build.srcAccelerationStructure = bottom->handle;
        build.dstAccelerationStructure = bottom->handle;
        recordBuild(build, ranges.data(), bottom->updateScratchSize);
    }

    void bindAccelerationStructure(std::uint32_t slot, AccelerationStructureHandle handle) override
    {
        Recording& rec = r();
        const VulkanAccel* accel = accels_.get(handleCast<AccelSlot>(handle));
        if (!accel || !accel->top || slot >= kMaxAccelerationStructures)
        {
            log("bindAccelerationStructure: not a top level, or slot past "
                "kMaxAccelerationStructures");
            return;
        }
        rec.accelerations_[slot] = handle;
        rec.accelerationDirty_ = true;
    }

    void bindStorageTexture(std::uint32_t slot, TextureHandle handle, std::uint32_t mip,
            StorageAccess access) override
    {
        Recording& rec = r();
        const VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(handle));
        if (!texture || !(texture->usage & kTextureStorage) || mip >= texture->mipLevels ||
                slot >= ComputePipelineDesc::kMaxStorageTextures)
        {
            log("bindStorageTexture: invalid slot or mip, or the texture was not created with "
                "kTextureStorage");
            return;
        }
        rec.imageBindings_[slot].texture = handle;
        rec.imageBindings_[slot].mip = mip;
        rec.imageBindings_[slot].access = access;
        rec.imageDirty_ = true;
    }

    void dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) override
    {
        if (!r().computeActive_)
        {
            log("dispatch: no active compute pass or no compute pipeline bound in this pass");
            return;
        }
        VkCommandBuffer commands = cmd();
        const VulkanPipeline* pipeline = prepareDispatch(commands);
        if (!pipeline) return;
        trackDispatch(*pipeline, commands, VK_NULL_HANDLE);
        vkCmdDispatch(commands, x, y, z);
    }

    void dispatchIndirect(BufferHandle handle, std::uint32_t offset) override
    {
        VulkanBuffer* arguments = buffers_.get(handleCast<BufferSlot>(handle));
        if (!r().computeActive_ || !arguments ||
                (arguments->usage != BufferUsage::Indirect &&
                        arguments->usage != BufferUsage::Storage) ||
                offset % 4 != 0 ||
                static_cast<std::uint64_t>(offset) + sizeof(DispatchIndirectCommand) >
                        arguments->size)
        {
            log("dispatchIndirect: invalid buffer or offset, or no active compute pass");
            return;
        }
        VkCommandBuffer commands = cmd();
        const VulkanPipeline* pipeline = prepareDispatch(commands);
        if (!pipeline) return;
        BufferVersion& version = arguments->versions[arguments->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        trackDispatch(*pipeline, commands, version.buffer);
        vkCmdDispatchIndirect(commands, version.buffer, offset);
    }

    void endComputePass() override
    {
        Recording& rec = r();
        if (!rec.computeActive_) return;
        settleImages(cmd(rec));
        rec.computeActive_ = false;
    }

    void endRenderPass() override
    {
        Recording& rec = r();
        if (!rec.passActive_) return;
        if (rec.occlusionActive_)
        {
            log("endRenderPass: an occlusion query is still open");
            endQuery(rec.openOcclusion_);
        }
        rec.passActive_ = false;
        VkCommandBuffer commands = cmd(rec);
        vkCmdEndRendering(commands);
        if (rec.storageUsedInPass_)
        {
            VkMemoryBarrier2 barrier = {};
            barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT |
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
            barrier.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
            barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            VkDependencyInfo dependency = {};
            dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dependency.memoryBarrierCount = 1;
            dependency.pMemoryBarriers = &barrier;
            cmdBarrier(commands, &dependency);
            rec.storageUsedInPass_ = false;
        }
        for (std::uint32_t i = 0; i < rec.passTargetCount_; ++i)
            if (!rec.passTargets_[i].transient)
                imageBarrier(commands, rec.passTargets_[i].image, rec.passTargets_[i].aspect,
                        rec.passTargets_[i].mip, 1, rec.passTargets_[i].layer,
                        rec.passTargets_[i].layers, rec.passTargets_[i].layout,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        rec.passTargetCount_ = 0;
    }

    void pushDebugGroup(const char* name) override
    {
        if (!beginLabel_ || !frameReady_ || !name) return;
        VkDebugUtilsLabelEXT label = {};
        label.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
        label.pLabelName = name;
        beginLabel_(cmd(), &label);
        ++r().openLabels_;
    }

    void popDebugGroup() override
    {
        Recording& rec = r();
        if (!rec.openLabels_ || !frameReady_) return;
        endLabel_(cmd(rec));
        --rec.openLabels_;
    }

    void endFrame() override
    {
        if (!frameReady_) return;
        releaseList();
        VkCommandBuffer commands = cmd();
        settleImages(commands);
        for (; main_.openLabels_ > 0; --main_.openLabels_) endLabel_(commands);

        VkSemaphore waits[kMaxWindows];
        VkPipelineStageFlags stages[kMaxWindows];
        VkSemaphore signals[kMaxWindows];
        std::uint32_t signalCount = 0;
        const std::uint32_t waitCount = pendingWaits(waits, stages, true);
        if (mainWindow_.acquired)
        {
            SwapchainImage& target = mainWindow_.images[mainWindow_.imageIndex];
            if (target.layout != VK_IMAGE_LAYOUT_UNDEFINED) markWindow();
            transition(commands, target, target.layout,
                    offscreen_ ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
                               : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            if (!offscreen_) signals[signalCount++] = target.renderFinished;
        }
        for (VulkanWindow* extra: swapchains_)
        {
            if (!extra->acquired) continue;
            SwapchainImage& image = extra->images[extra->imageIndex];
            transition(commands, image, image.layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            signals[signalCount++] = image.renderFinished;
        }
        frameReady_ = false;
        framePending_ = true;
        submitPendingTransfer();
        if (!submitSegments(waits, waitCount, signals, signalCount, frames_[frameIndex_].inFlight))
            log("Vulkan: could not submit the frame");
        stagingBytes_ = 0;
    }

    // Uploads recorded outside a frame, or while a pass was open, go before the frame.
    void submitPendingTransfer()
    {
        if (!pendingTransfer_) return;
        vkEndCommandBuffer(pendingTransfer_);
        VkCommandBufferSubmitInfo buffer = {};
        buffer.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        buffer.commandBuffer = pendingTransfer_;
        VkSemaphoreSubmitInfo signal = {};
        signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        signal.semaphore = timelines_[0];
        signal.value = ++timelineValues_[0];
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        transferValue_ = signal.value;
        VkSubmitInfo2 submit = {};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &buffer;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        const VkResult result = vkQueueSubmit2(queues_[0], 1, &submit, VK_NULL_HANDLE);
        if (checkDevice(result) && result != VK_SUCCESS)
            log("Vulkan: could not submit the pending uploads");
        Garbage item;
        item.frame = frameNumber_;
        item.commands = pendingTransfer_;
        retire(item);
        pendingTransfer_ = VK_NULL_HANDLE;
    }

    // Waits for the lists this frame slot ran on the compute and transfer queues.
    bool waitQueues(const Frame& frame)
    {
        VkSemaphore semaphores[2];
        std::uint64_t values[2];
        std::uint32_t count = 0;
        for (std::uint32_t q = 1; q < 3; ++q)
            if (frame.queueValues[q] && timelines_[q] != timelines_[0])
            {
                semaphores[count] = timelines_[q];
                values[count++] = frame.queueValues[q];
            }
        if (count == 0) return true;
        VkSemaphoreWaitInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
        info.semaphoreCount = count;
        info.pSemaphores = semaphores;
        info.pValues = values;
        return checkDevice(vkWaitSemaphores(device_, &info, UINT64_MAX));
    }

    void present() override
    {
        if (frameReady_) endFrame();
        if (!framePending_) return;
        framePending_ = false;
        if (pipelinesCreated_ != savedPipelines_ && ++quietFrames_ >= kPipelineCacheQuietFrames)
            savePipelineCache();

        VulkanWindow* windows[kMaxWindows];
        VkSwapchainKHR chains[kMaxWindows];
        std::uint32_t indices[kMaxWindows];
        VkSemaphore finished[kMaxWindows];
        VkResult results[kMaxWindows];
        std::uint32_t count = 0;
        if (!offscreen_ && mainWindow_.acquired) windows[count++] = &mainWindow_;
        mainWindow_.acquired = false;
        for (VulkanWindow* extra: swapchains_)
            if (extra->acquired && count < kMaxWindows) windows[count++] = extra;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            chains[i] = windows[i]->swapchain;
            indices[i] = windows[i]->imageIndex;
            finished[i] = windows[i]->images[windows[i]->imageIndex].renderFinished;
            results[i] = VK_SUCCESS;
            windows[i]->acquired = false;
        }

        VkPresentInfoKHR info = {};
        info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        info.waitSemaphoreCount = count;
        info.pWaitSemaphores = finished;
        info.swapchainCount = count;
        info.pSwapchains = chains;
        info.pImageIndices = indices;
        info.pResults = results;
        if (count > 0) checkDevice(vkQueuePresentKHR(queue_, &info));
        frameIndex_ = (frameIndex_ + 1) % kFramesInFlight;
        ++frameNumber_;
        for (std::uint32_t i = 0; i < count && !deviceLost_; ++i)
        {
            checkDevice(results[i]);
            if (results[i] == VK_ERROR_SURFACE_LOST_KHR && windows[i] == &mainWindow_)
            {
                releaseSurface();
                continue;
            }
            if (results[i] != VK_ERROR_OUT_OF_DATE_KHR && results[i] != VK_ERROR_SURFACE_LOST_KHR)
                continue;
            window_ = windows[i];
            rebuildSwapchain();
        }
        window_ = &mainWindow_;
    }

    bool deviceLost() const override { return deviceLost_; }

    void releaseSurface() override
    {
        if (offscreen_ || deviceLost_) return;
        if (frameReady_ || framePending_) present();
        VulkanWindow* previous = window_;
        window_ = &mainWindow_;
        vkDeviceWaitIdle(device_);
        destroySwapchain();
        if (mainWindow_.surface) vkDestroySurfaceKHR(instance_, mainWindow_.surface, nullptr);
        mainWindow_.surface = VK_NULL_HANDLE;
        window_ = previous;
    }

    bool createMainSurface()
    {
        std::uint64_t surface = 0;
        if (!platform_.createSurface(platform_.user, instance_, &surface)) return false;
        VkBool32 supported = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice_, queueFamily_,
                (VkSurfaceKHR) surface, &supported);
        if (!supported)
        {
            vkDestroySurfaceKHR(instance_, (VkSurfaceKHR) surface, nullptr);
            log("Vulkan: the new surface cannot present from this queue");
            return false;
        }
        mainWindow_.surface = (VkSurfaceKHR) surface;
        mainWindow_.images.clear();
        return true;
    }

    bool checkDevice(VkResult result)
    {
        if (result != VK_ERROR_DEVICE_LOST) return true;
        if (!deviceLost_) log("Vulkan: the device was lost");
        deviceLost_ = true;
        return false;
    }

    SwapchainHandle createSwapchain(const SwapchainDesc& desc) override
    {
        const VulkanPlatform& platform = desc.vulkan;
        if (offscreen_ || !caps_.multipleWindows || !platform.createSurface ||
                !platform.framebufferSize || swapchains_.size() + 2 > kMaxWindows)
        {
            log("createSwapchain: several windows are not supported, too many windows, or "
                "platform functions are missing");
            return SwapchainHandle();
        }
        std::uint64_t surface = 0;
        if (!platform.createSurface(platform.user, instance_, &surface))
        {
            log("createSwapchain: the platform could not create a surface");
            return SwapchainHandle();
        }
        VkBool32 presents = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice_, queueFamily_, (VkSurfaceKHR) surface,
                &presents);
        if (!presents)
        {
            vkDestroySurfaceKHR(instance_, (VkSurfaceKHR) surface, nullptr);
            log("createSwapchain: the device cannot present to this window");
            return SwapchainHandle();
        }

        VulkanWindow* window = new VulkanWindow;
        window->platform = platform;
        window->surface = (VkSurfaceKHR) surface;
        VkSemaphoreCreateInfo semaphore = {};
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        for (std::uint32_t i = 0; i < kFramesInFlight; ++i)
            vkCreateSemaphore(device_, &semaphore, nullptr, &window->imageAvailable[i]);
        return handleCast<SwapchainHandle>(swapchains_.insert(window));
    }

    void destroy(SwapchainHandle handle) override
    {
        const SwapchainSlot slot = handleCast<SwapchainSlot>(handle);
        VulkanWindow** window = swapchains_.get(slot);
        if (!window) return;
        if ((*window)->acquired)
        {
            log("destroy: the swapchain was drawn to in this frame; destroy it after present");
            return;
        }
        vkDeviceWaitIdle(device_);
        destroyWindow(*window);
        swapchains_.erase(slot);
    }

    void destroyWindow(VulkanWindow* window)
    {
        window_ = window;
        destroySwapchain();
        window_ = &mainWindow_;
        for (std::uint32_t i = 0; i < kFramesInFlight; ++i)
            if (window->imageAvailable[i])
                vkDestroySemaphore(device_, window->imageAvailable[i], nullptr);
        vkDestroySurfaceKHR(instance_, window->surface, nullptr);
        delete window;
    }

    std::uint32_t pendingWaits(VkSemaphore* waits, VkPipelineStageFlags* stages, bool final)
    {
        std::uint32_t count = 0;
        const bool mainUsed =
                mainWindow_.acquired &&
                (final || mainWindow_.images[mainWindow_.imageIndex].layout ==
                                  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if (!frameSubmitted_ && !offscreen_ && mainUsed)
        {
            frameSubmitted_ = true;
            waits[count] = frames_[frameIndex_].imageAvailable;
            stages[count++] = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        }
        for (VulkanWindow* extra: swapchains_)
        {
            if (!extra->acquired || extra->waited || count >= kMaxWindows) continue;
            extra->waited = true;
            waits[count] = extra->imageAvailable[frameIndex_];
            stages[count++] = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        }
        return count;
    }

    bool useSwapchain(SwapchainHandle handle)
    {
        VulkanWindow** slot = swapchains_.get(handleCast<SwapchainSlot>(handle));
        if (!slot)
        {
            log("beginRenderPass: invalid swapchain");
            return false;
        }
        window_ = *slot;
        if (window_->acquired) return true;

        std::uint32_t width = 0;
        std::uint32_t height = 0;
        window_->platform.framebufferSize(window_->platform.user, &width, &height);
        bool ready = width > 0 && height > 0;
        if (ready && (!window_->swapchain || width != window_->requestedWidth ||
                             height != window_->requestedHeight))
        {
            window_->requestedWidth = width;
            window_->requestedHeight = height;
            ready = rebuildSwapchain();
        }
        for (int attempt = 0; ready && attempt < 2; ++attempt)
        {
            const VkResult acquired = vkAcquireNextImageKHR(device_, window_->swapchain, UINT64_MAX,
                    window_->imageAvailable[frameIndex_], VK_NULL_HANDLE, &window_->imageIndex);
            if (acquired == VK_SUCCESS || acquired == VK_SUBOPTIMAL_KHR)
            {
                window_->acquired = true;
                window_->waited = false;
                return true;
            }
            ready = acquired == VK_ERROR_OUT_OF_DATE_KHR && rebuildSwapchain();
        }
        window_ = &mainWindow_;
        if (width > 0 && height > 0) log("beginRenderPass: the swapchain is not ready");
        return false;
    }

    bool readPixels(const RenderTarget& source, const Rect& rect, void* rgba) override
    {
        if (onList("readPixels: not on a command list, only on the frame list")) return false;
        ReadSource read;
        if (!rgba || !readSource(source, rect, read)) return false;

        flush();

        VulkanBuffer staging;
        staging.size = rect.width * rect.height * 4;
        staging.vkUsage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (!createVersion(staging, nullptr)) return false;

        bool done = beginImmediate();
        if (done)
        {
            recordRead(immediateCommands_, read, rect, staging.versions[0].buffer);
            done = endImmediate();
        }
        if (done)
            copyRows(static_cast<const unsigned char*>(staging.versions[0].mapped), rect.width,
                    rect.height, false, read.swapRedBlue, rgba);
        vkDestroyBuffer(device_, staging.versions[0].buffer, nullptr);
        memory_.free(staging.versions[0].allocation);
        return done;
    }

    ReadbackHandle requestReadback(const RenderTarget& source, const Rect& rect) override
    {
        if (onList("requestReadback: not on a command list, only on the frame list"))
            return ReadbackHandle();
        ReadSource read;
        if (!readSource(source, rect, read)) return ReadbackHandle();

        VulkanReadback readback;
        if (!readbackBuffer(rect.width * rect.height * 4, readback))
        {
            log("requestReadback: could not create the buffer");
            return ReadbackHandle();
        }
        recordRead(transferCommands(), read, rect, readback.buffer);

        readback.frame = frameNumber_;
        readback.width = rect.width;
        readback.height = rect.height;
        readback.flip = false;
        readback.swapRedBlue = read.swapRedBlue;
        return handleCast<ReadbackHandle>(readbacks_.insert(readback));
    }

    bool readbackResult(ReadbackHandle handle, void* rgba) override
    {
        VulkanReadback* readback = readbacks_.get(handleCast<ReadbackSlotHandle>(handle));
        if (!readback || !rgba) return false;

        bool ready = readback->done || readback->frame + kFramesInFlight <= waitedFrame_;
        if (!ready && frameNumber_ > readback->frame &&
                frameNumber_ < readback->frame + kFramesInFlight)
            ready = vkGetFenceStatus(device_,
                            frames_[readback->frame % kFramesInFlight].inFlight) == VK_SUCCESS;
        if (!ready) return false;
        readback->done = true;
        if (readback->bytes) memcpy(rgba, readback->mapped, readback->bytes);
        else
            copyRows(static_cast<const unsigned char*>(readback->mapped), readback->width,
                    readback->height, readback->flip, readback->swapRedBlue, rgba);
        return true;
    }

    ReadbackHandle requestBufferReadback(BufferHandle sourceHandle, std::uint32_t offset,
            std::uint32_t size) override
    {
        if (onList("requestBufferReadback: not on a command list, only on the frame list"))
            return ReadbackHandle();
        VulkanBuffer* source = buffers_.get(handleCast<BufferSlot>(sourceHandle));
        if (r().passActive_ || !source || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > source->size)
        {
            log("requestBufferReadback: invalid buffer or range, or called inside a render pass");
            return ReadbackHandle();
        }
        VulkanReadback readback;
        if (!readbackBuffer(size, readback))
        {
            log("requestBufferReadback: could not create the buffer");
            return ReadbackHandle();
        }
        BufferVersion& version = source->versions[source->current];
        markUsed(version.lastUsedFrame, frameNumber_);
        VkBufferCopy region = {};
        region.srcOffset = offset;
        region.size = size;
        vkCmdCopyBuffer(transferCommands(), version.buffer, readback.buffer, 1, &region);

        readback.frame = frameNumber_;
        readback.bytes = size;
        return handleCast<ReadbackHandle>(readbacks_.insert(readback));
    }

    bool readBuffer(BufferHandle sourceHandle, std::uint32_t offset, std::uint32_t size,
            void* data) override
    {
        VulkanBuffer* source = buffers_.get(handleCast<BufferSlot>(sourceHandle));
        if (r().passActive_ || !source || !data || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > source->size)
        {
            log("readBuffer: invalid buffer or range, or called inside a render pass");
            return false;
        }
        flush();

        VulkanBuffer staging;
        staging.size = size;
        staging.vkUsage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (!createVersion(staging, nullptr)) return false;
        bool done = beginImmediate();
        if (done)
        {
            VkBufferCopy region = {};
            region.srcOffset = offset;
            region.size = size;
            vkCmdCopyBuffer(immediateCommands_, source->versions[source->current].buffer,
                    staging.versions[0].buffer, 1, &region);
            done = endImmediate();
        }
        if (done) memcpy(data, staging.versions[0].mapped, size);
        vkDestroyBuffer(device_, staging.versions[0].buffer, nullptr);
        memory_.free(staging.versions[0].allocation);
        return done;
    }

    void destroy(ReadbackHandle handle) override
    {
        const ReadbackSlotHandle slot = handleCast<ReadbackSlotHandle>(handle);
        const VulkanReadback* readback = readbacks_.get(slot);
        if (!readback) return;
        spareReadbacks_.push_back(*readback);
        readbacks_.erase(slot);
        std::uint64_t bytes = 0;
        for (const VulkanReadback& spare: spareReadbacks_) bytes += spare.size;
        while (spareReadbacks_.size() > kSpareReadbacks || bytes > kSpareReadbackBytes)
        {
            const VulkanReadback& oldest = spareReadbacks_[0];
            bytes -= oldest.size;
            Garbage item;
            item.frame = frameNumber_;
            item.buffer = oldest.buffer;
            item.allocation = oldest.allocation;
            retire(item);
            spareReadbacks_.erase(spareReadbacks_.begin());
        }
    }

    // A spare buffer of this size that the GPU no longer writes, or a new one.
    bool readbackBuffer(std::uint32_t size, VulkanReadback& readback)
    {
        for (std::size_t i = 0; i < spareReadbacks_.size(); ++i)
        {
            const VulkanReadback& spare = spareReadbacks_[i];
            if (spare.size != size ||
                    !(spare.done || spare.frame + kFramesInFlight <= waitedFrame_))
                continue;
            readback.buffer = spare.buffer;
            readback.allocation = spare.allocation;
            readback.mapped = spare.mapped;
            readback.size = size;
            spareReadbacks_.erase(spareReadbacks_.begin() + i);
            return true;
        }
        VulkanBuffer staging;
        staging.size = size;
        staging.vkUsage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (!createVersion(staging, nullptr)) return false;
        readback.buffer = staging.versions[0].buffer;
        readback.allocation = staging.versions[0].allocation;
        readback.mapped = staging.versions[0].mapped;
        readback.size = size;
        return true;
    }

    bool readSource(const RenderTarget& source, const Rect& rect, ReadSource& read)
    {
        if (r().passActive_ || rect.width == 0 || rect.height == 0 || rect.x < 0 || rect.y < 0)
        {
            log("readPixels: invalid rectangle, or called inside a render pass");
            return false;
        }
        if (!source.texture.valid())
        {
            const VulkanWindow* window = &mainWindow_;
            if (source.swapchain.valid())
            {
                VulkanWindow** slot = swapchains_.get(handleCast<SwapchainSlot>(source.swapchain));
                window = slot && (*slot)->acquired ? *slot : nullptr;
            }
            if (!frameReady_ || !window || !window->acquired || !window->canRead ||
                    window->images[window->imageIndex].layout == VK_IMAGE_LAYOUT_UNDEFINED)
            {
                log("readPixels: the window can only be read during a frame, after drawing to it, "
                    "and not when it is HDR");
                return false;
            }
            read.image = window->images[window->imageIndex].image;
            read.layout = window->images[window->imageIndex].layout;
            read.width = window->extent.width;
            read.height = window->extent.height;
            read.swapRedBlue = window->format == VK_FORMAT_B8G8R8A8_UNORM ||
                               window->format == VK_FORMAT_B8G8R8A8_SRGB;
        }
        else
        {
            const VulkanTexture* texture =
                    textures_.get(handleCast<TextureSlotHandle>(source.texture));
            if (!texture || texture->samples > 1 || (texture->usage & kTextureTransient) ||
                    (texture->format != TextureFormat::RGBA8 &&
                            texture->format != TextureFormat::RGBA8Srgb) ||
                    source.mip >= texture->mipLevels ||
                    source.layer >= layerCount(*texture, source.mip))
            {
                log("readPixels: the texture must be RGBA8 and the mip and layer must exist");
                return false;
            }
            read.fromTexture = true;
            read.image = texture->image;
            read.mip = source.mip;
            read.width = mipSize(texture->width, read.mip);
            read.height = mipSize(texture->height, read.mip);
            if (texture->type == TextureType::Texture3D)
            {
                read.slice = static_cast<std::int32_t>(source.layer);
                read.layers = VK_REMAINING_ARRAY_LAYERS;
            }
            else
                read.layer = source.layer;
        }
        if (static_cast<std::uint64_t>(rect.x) + rect.width > read.width ||
                static_cast<std::uint64_t>(rect.y) + rect.height > read.height)
        {
            log("readPixels: the rectangle is outside the source");
            return false;
        }
        return true;
    }

    void recordRead(VkCommandBuffer commands, const ReadSource& read, const Rect& rect,
            VkBuffer buffer)
    {
        imageBarrier(commands, read.image, VK_IMAGE_ASPECT_COLOR_BIT, read.mip, 1, read.layer,
                read.layers, read.layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy = {};
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.mipLevel = read.mip;
        copy.imageSubresource.baseArrayLayer = read.layer;
        copy.imageSubresource.layerCount = 1;
        copy.imageOffset.x = rect.x;
        copy.imageOffset.y = rect.y;
        copy.imageOffset.z = read.slice;
        copy.imageExtent.width = rect.width;
        copy.imageExtent.height = rect.height;
        copy.imageExtent.depth = 1;
        vkCmdCopyImageToBuffer(commands, read.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer,
                1, &copy);
        imageBarrier(commands, read.image, VK_IMAGE_ASPECT_COLOR_BIT, read.mip, 1, read.layer,
                read.layers, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, read.layout);
    }

    static void copyRows(const unsigned char* pixels, std::uint32_t width, std::uint32_t height,
            bool flip, bool swapRedBlue, void* rgba)
    {
        unsigned char* out = static_cast<unsigned char*>(rgba);
        const std::size_t rowBytes = static_cast<std::size_t>(width) * 4;
        for (std::uint32_t row = 0; row < height; ++row)
        {
            const unsigned char* from = pixels + (flip ? height - 1 - row : row) * rowBytes;
            unsigned char* to = out + row * rowBytes;
            for (std::uint32_t x = 0; x < width; ++x)
            {
                to[x * 4 + 0] = from[x * 4 + (swapRedBlue ? 2 : 0)];
                to[x * 4 + 1] = from[x * 4 + 1];
                to[x * 4 + 2] = from[x * 4 + (swapRedBlue ? 0 : 2)];
                to[x * 4 + 3] = from[x * 4 + 3];
            }
        }
    }

private:
    void log(const char* message) const
    {
        if (log_) log_(message);
    }

    bool buildTexture(const TextureDesc& desc, VulkanTexture& texture,
            const VulkanAllocation* borrowed = nullptr)
    {
        const std::uint32_t largest = desc.width > desc.height ? desc.width : desc.height;
        if (desc.format == TextureFormat::None || desc.width == 0 || desc.height == 0 ||
                desc.depth == 0 || !textureFits(desc, caps_) ||
                (isCube(desc.type) && desc.width != desc.height) ||
                (desc.type == TextureType::TextureCubeArray && !caps_.cubeArrays))
        {
            log("createTexture: invalid format or size, or cube map arrays are not supported");
            return false;
        }
        if (!supportedFormat(desc))
        {
            log("createTexture: compressed format not supported, or used as a render target or "
                "as a 3D texture");
            return false;
        }
        if (!validSamples(desc, caps_.maxSamples))
        {
            log("createTexture: a multisampled texture must be a 2D render target, with one mip, "
                "no storage use, no data and a supported sample count");
            return false;
        }
        if (!validTransient(desc))
        {
            log("createTexture: a transient texture is a render target only, with one mip and no "
                "data");
            return false;
        }
        if (!viewFormatMask(desc, &texture.viewFormats) ||
                (desc.viewFormatCount && (desc.usage & kTextureTransient)))
        {
            log("createTexture: too many view formats, or one that cannot view this format");
            return false;
        }

        const bool depth = isDepthFormat(desc.format);
        const bool transient = (desc.usage & kTextureTransient) != 0;
        const bool volume = desc.type == TextureType::Texture3D;
        const bool target = (desc.usage & kTextureRenderTarget) != 0;
        texture.type = desc.type;
        texture.width = desc.width;
        texture.height = desc.height;
        texture.depth = desc.type == TextureType::Texture2D || desc.type == TextureType::TextureCube
                                ? 1
                                : desc.depth;
        texture.format = desc.format;
        texture.usage = desc.usage;
        texture.samples = desc.samples;
        const std::uint32_t deepest = volume ? texture.depth : 1;
        const std::uint32_t fullChain = fullMipCount(largest > deepest ? largest : deepest, 1);
        texture.mipLevels = desc.mipLevels == 0 ? fullChain : desc.mipLevels;
        if (texture.mipLevels > fullChain) texture.mipLevels = fullChain;
        const std::uint32_t layers = imageLayers(texture);

        VkImageCreateInfo image = {};
        image.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        if (isCube(desc.type)) image.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        if (volume && target) image.flags = VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
        image.imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        image.format = textureFormat(desc.format);
        image.extent.width = desc.width;
        image.extent.height = desc.height;
        image.extent.depth = volume ? texture.depth : 1;
        image.mipLevels = texture.mipLevels;
        image.arrayLayers = layers;
        image.samples = toSampleCount(desc.samples);
        image.tiling = VK_IMAGE_TILING_OPTIMAL;
        image.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        if (desc.samples == 1) image.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (desc.samples == 1)
        {
            VkFormatProperties properties = {};
            vkGetPhysicalDeviceFormatProperties(physicalDevice_, image.format, &properties);
            texture.copyDestination = !depth || (properties.optimalTilingFeatures &
                                                        VK_FORMAT_FEATURE_TRANSFER_DST_BIT);
            if (texture.copyDestination) image.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        }
        if (target)
            image.usage |= depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                 : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (transient)
            image.usage = VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT |
                          (depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                 : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        texture.copyDestination = texture.copyDestination && !transient;
        if (desc.usage & kTextureStorage)
        {
            VkFormatProperties properties = {};
            vkGetPhysicalDeviceFormatProperties(physicalDevice_, image.format, &properties);
            if (desc.samples != 1 || !anyStorageFormat(texture.viewFormats))
            {
                log("createTexture: this format cannot be used as a storage texture");
                return false;
            }
            image.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        }
        share(image.sharingMode, image.queueFamilyIndexCount, image.pQueueFamilyIndices);
        image.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkFormat listed[kMaxViewFormats + 1];
        VkImageFormatListCreateInfo formatList = {};
        if (desc.viewFormatCount > 0)
        {
            image.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
            listed[0] = image.format;
            for (std::uint32_t i = 0; i < desc.viewFormatCount; ++i)
                listed[i + 1] = textureFormat(desc.viewFormats[i]);
            formatList.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO;
            formatList.viewFormatCount = desc.viewFormatCount + 1;
            formatList.pViewFormats = listed;
            image.pNext = &formatList;
            if ((image.usage & VK_IMAGE_USAGE_STORAGE_BIT) &&
                    !(formatFeatures(desc.format) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT))
                image.flags |= VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        }
        texture.imageUsage = image.usage;
        texture.imageFlags = image.flags;
        texture.requestedUsage = desc.usage;
        texture.usage = usageFor(texture, desc.format);
        if (desc.samples > 1)
        {
            VkImageFormatProperties supported = {};
            if (vkGetPhysicalDeviceImageFormatProperties(physicalDevice_, image.format,
                        image.imageType, image.tiling, image.usage, image.flags,
                        &supported) != VK_SUCCESS ||
                    !(supported.sampleCounts & image.samples))
            {
                log("createTexture: sample count not supported for this format");
                return false;
            }
        }
        if (vkCreateImage(device_, &image, nullptr, &texture.image) != VK_SUCCESS)
        {
            log("createTexture: could not create the image");
            return false;
        }

        if (borrowed)
        {
            VkMemoryRequirements requirements;
            vkGetImageMemoryRequirements(device_, texture.image, &requirements);
            const bool fits = requirements.size <= borrowed->size &&
                              borrowed->offset % requirements.alignment == 0 &&
                              (requirements.memoryTypeBits & (1u << borrowed->type));
            if (!fits || vkBindImageMemory(device_, texture.image, borrowed->memory,
                                 borrowed->offset) != VK_SUCCESS)
            {
                log("createTexture: the texture does not fit in the memory of its alias");
                vkDestroyImage(device_, texture.image, nullptr);
                return false;
            }
            texture.allocation = *borrowed;
            if (createFullView(texture)) return true;
            log("createTexture: could not create the view");
            vkDestroyImage(device_, texture.image, nullptr);
            return false;
        }
        const bool lazy = transient &&
                          memory_.allocateImage(texture.image,
                                  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                          VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT,
                                  true, &texture.allocation);
        const bool shared = !(target || (desc.usage & kTextureStorage)) ||
                            (desc.usage & kTextureAliasable);
        if ((!lazy && !memory_.allocateImage(texture.image, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                              shared, &texture.allocation)) ||
                vkBindImageMemory(device_, texture.image, texture.allocation.memory,
                        texture.allocation.offset) != VK_SUCCESS ||
                !createFullView(texture))
        {
            log("createTexture: could not allocate memory or create the view");
            vkDestroyImage(device_, texture.image, nullptr);
            memory_.free(texture.allocation);
            return false;
        }
        return true;
    }

    static bool sameImage(const TextureDesc& a, const TextureDesc& b)
    {
        return a.type == b.type && a.format == b.format && a.width == b.width &&
               a.height == b.height && a.depth == b.depth && a.mipLevels == b.mipLevels &&
               a.samples == b.samples && a.usage == b.usage;
    }

    VkFormatFeatureFlags formatFeatures(TextureFormat format) const
    {
        VkFormatProperties properties = {};
        vkGetPhysicalDeviceFormatProperties(physicalDevice_, textureFormat(format), &properties);
        return properties.optimalTilingFeatures;
    }

    bool anyStorageFormat(std::uint64_t formats) const
    {
        for (std::uint32_t f = 0; f < 64; ++f)
            if ((formats & (1ull << f)) && isStorageFormat(static_cast<TextureFormat>(f), false) &&
                    (formatFeatures(static_cast<TextureFormat>(f)) &
                            VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT))
                return true;
        return false;
    }

    // What a texture read as format may do: storage and render target only where the format can.
    std::uint32_t usageFor(const VulkanTexture& texture, TextureFormat format) const
    {
        std::uint32_t usage = texture.requestedUsage;
        const VkFormatFeatureFlags features = formatFeatures(format);
        if (!isStorageFormat(format, false) || !(features & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT))
            usage &= ~kTextureStorage;
        if (!isDepthFormat(format) && !(features & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT))
            usage &= ~kTextureRenderTarget;
        return usage;
    }

    // Views of an image made for several formats carry the usage their own format allows.
    const void* viewUsage(const VulkanTexture& texture, VkImageViewUsageCreateInfo& info) const
    {
        if (!(texture.imageFlags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT)) return nullptr;
        info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO;
        info.usage = texture.imageUsage;
        if (!(texture.usage & kTextureStorage)) info.usage &= ~VK_IMAGE_USAGE_STORAGE_BIT;
        if (!(texture.usage & kTextureRenderTarget))
            info.usage &= ~(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        return &info;
    }

    bool createFullView(VulkanTexture& texture)
    {
        VkImageViewCreateInfo view = {};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = texture.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        if (texture.type == TextureType::Texture2DArray)
            view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        if (texture.type == TextureType::TextureCube) view.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        if (texture.type == TextureType::TextureCubeArray)
            view.viewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
        if (texture.type == TextureType::Texture3D) view.viewType = VK_IMAGE_VIEW_TYPE_3D;
        view.format = textureFormat(texture.format);
        view.subresourceRange.aspectMask =
                isDepthFormat(texture.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        view.subresourceRange.levelCount = texture.mipLevels;
        view.subresourceRange.layerCount = imageLayers(texture);
        VkImageViewUsageCreateInfo usage = {};
        view.pNext = viewUsage(texture, usage);
        return vkCreateImageView(device_, &view, nullptr, &texture.view) == VK_SUCCESS;
    }

    TextureHandle createTextureView(TextureHandle handle, TextureFormat format,
            const char* debugName) override
    {
        const VulkanTexture* source = textures_.get(handleCast<TextureSlotHandle>(handle));
        if (!source || !(source->viewFormats & formatBit(format)) || source->aliasGroup)
        {
            log("createTextureView: invalid texture, a format not in its viewFormats, or a "
                "texture sharing memory");
            return TextureHandle();
        }
        VulkanTexture view;
        view.image = source->image;
        view.allocation = source->allocation;
        view.type = source->type;
        view.width = source->width;
        view.height = source->height;
        view.depth = source->depth;
        view.mipLevels = source->mipLevels;
        view.samples = source->samples;
        view.copyDestination = source->copyDestination;
        view.format = format;
        view.viewFormats = source->viewFormats;
        view.requestedUsage = source->requestedUsage;
        view.imageUsage = source->imageUsage;
        view.imageFlags = source->imageFlags;
        view.usage = usageFor(view, format);
        if (!createFullView(view))
        {
            log("createTextureView: could not create the view");
            return TextureHandle();
        }
        setName(VK_OBJECT_TYPE_IMAGE_VIEW, (std::uint64_t) view.view, debugName);
        std::uint32_t& owners = imageOwners_[(std::uint64_t) view.image];
        owners = owners == 0 ? 2 : owners + 1;
        view.bindlessIndex = addBindless(view.view);
        return handleCast<TextureHandle>(textures_.insert(view));
    }

    // Whether the texture being destroyed is the last one over its image.
    bool lastOwner(VkImage image)
    {
        std::uint32_t* owners = imageOwners_.find((std::uint64_t) image);
        if (!owners) return true;
        if (--*owners > 0) return false;
        imageOwners_.erase((std::uint64_t) image);
        return true;
    }

    static VkImageLayout restLayout(const VulkanTexture& texture)
    {
        if (!(texture.usage & kTextureTransient)) return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        return isDepthFormat(texture.format) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                             : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }

    bool takePrepared(const TextureDesc& desc, VulkanTexture& texture)
    {
        ct::LockGuard guard(preparedMutex_);
        for (std::size_t i = 0; i < prepared_.size(); ++i)
        {
            if (!sameImage(prepared_[i].desc, desc)) continue;
            texture = prepared_[i].texture;
            prepared_[i] = prepared_[prepared_.size() - 1];
            prepared_.pop_back();
            return true;
        }
        return false;
    }

    void destroyPrepared(const VulkanTexture& texture)
    {
        vkDestroyImageView(device_, texture.view, nullptr);
        vkDestroyImage(device_, texture.image, nullptr);
        memory_.free(texture.allocation);
    }

    void trimPrepared(bool all)
    {
        ct::Vector<VulkanTexture> dead;
        {
            ct::LockGuard guard(preparedMutex_);
            if (prepared_.empty()) return;
            const std::uint64_t now = ct::Thread::monotonic_ms();
            for (std::size_t i = 0; i < prepared_.size();)
            {
                if (!all && now - prepared_[i].created < kPreparedLifetimeMillis)
                {
                    ++i;
                    continue;
                }
                dead.push_back(prepared_[i].texture);
                prepared_[i] = prepared_[prepared_.size() - 1];
                prepared_.pop_back();
            }
        }
        for (std::size_t i = 0; i < dead.size(); ++i) destroyPrepared(dead[i]);
    }

    using BufferSlot = ct::Handle32<VulkanBuffer>;
    using ShaderSlot = ct::Handle32<VulkanShader>;
    using PipelineSlot = ct::Handle32<VulkanPipeline>;
    using TextureSlotHandle = ct::Handle32<VulkanTexture>;
    using SamplerSlotHandle = ct::Handle32<VulkanSampler>;

    void setName(VkObjectType type, std::uint64_t handle, const char* name) const
    {
        if (!setObjectName_ || !name) return;
        VkDebugUtilsObjectNameInfoEXT info = {};
        info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
        info.objectType = type;
        info.objectHandle = handle;
        info.pObjectName = name;
        setObjectName_(device_, &info);
    }

    bool createVersion(VulkanBuffer& buffer, const char* name, bool visible = true)
    {
        if (buffer.versionCount >= VulkanBuffer::kMaxVersions) return false;
        BufferVersion version;

        VkBufferCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = buffer.size;
        info.usage = buffer.vkUsage;
        share(info.sharingMode, info.queueFamilyIndexCount, info.pQueueFamilyIndices);
        if (vkCreateBuffer(device_, &info, nullptr, &version.buffer) != VK_SUCCESS)
        {
            log("Vulkan: could not create a buffer");
            return false;
        }

        VkMemoryRequirements requirements;
        vkGetBufferMemoryRequirements(device_, version.buffer, &requirements);
        const VkMemoryPropertyFlags wanted =
                visible ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                        : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        // Only read by the processor: without its cache every read goes over the bus.
        const bool cached = visible && buffer.vkUsage == VK_BUFFER_USAGE_TRANSFER_DST_BIT &&
                            memory_.allocate(requirements, wanted | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
                                    VulkanMemoryKind::Buffer, &version.allocation);
        if ((!cached && !memory_.allocate(requirements, wanted, VulkanMemoryKind::Buffer,
                                &version.allocation)) ||
                vkBindBufferMemory(device_, version.buffer, version.allocation.memory,
                        version.allocation.offset) != VK_SUCCESS)
        {
            log("Vulkan: could not allocate buffer memory");
            vkDestroyBuffer(device_, version.buffer, nullptr);
            memory_.free(version.allocation);
            return false;
        }
        version.mapped = visible ? version.allocation.mapped : nullptr;
        if (buffer.vkUsage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT)
        {
            VkBufferDeviceAddressInfo address = {};
            address.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
            address.buffer = version.buffer;
            version.address = vkGetBufferDeviceAddress(device_, &address);
        }
        setName(VK_OBJECT_TYPE_BUFFER, (std::uint64_t) version.buffer, name);
        buffer.versions.push_back(version);
        ++buffer.versionCount;
        return true;
    }

    void collectGarbage(bool all)
    {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < garbage_.size(); ++i)
        {
            const Garbage& item = garbage_[i];
            if (!all && item.frame + kFramesInFlight > frameNumber_)
            {
                garbage_[kept++] = item;
                continue;
            }
            if (item.pipeline) vkDestroyPipeline(device_, item.pipeline, nullptr);
            if (item.accel) destroyAccel_(device_, item.accel, nullptr);
            if (item.buffer) vkDestroyBuffer(device_, item.buffer, nullptr);
            if (item.view) deadViews_.push_back(item.view);
            if (item.sampler) deadSamplers_.push_back(item.sampler);
            if (item.descriptorPool) vkDestroyDescriptorPool(device_, item.descriptorPool, nullptr);
            if (item.view) vkDestroyImageView(device_, item.view, nullptr);
            if (item.image) vkDestroyImage(device_, item.image, nullptr);
            if (item.sampler) vkDestroySampler(device_, item.sampler, nullptr);
            memory_.free(item.allocation);
            if (item.commands) vkFreeCommandBuffers(device_, commandPool_, 1, &item.commands);
            if (item.queryKind == 1) freeOcclusion_.push_back(item.querySlot);
            if (item.queryKind == 2) freeTime_.push_back(item.querySlot);
            if (item.bindlessTexture) freeBindlessTextures_.push_back(item.bindlessTexture);
            if (item.bindlessSampler) freeBindlessSamplers_.push_back(item.bindlessSampler);
        }
        garbage_.resize(kept);
        forgetTextureSets();
    }

    void forgetTextureSets()
    {
        Recording& rec = r();
        if (deadViews_.empty() && deadSamplers_.empty()) return;
        ct::Vector<TextureSetKey> dead;
        ct::Vector<VkDescriptorSet> sets;
        for (auto entry = textureSets_.begin(); entry != textureSets_.end(); ++entry)
        {
            const TextureSetKey& key = entry->key;
            bool uses = false;
            for (std::uint32_t i = 0; !uses && i < key.count; ++i)
            {
                for (std::size_t v = 0; !uses && v < deadViews_.size(); ++v)
                    uses = key.views[i] == deadViews_[v];
                for (std::size_t v = 0; !uses && v < deadSamplers_.size(); ++v)
                    uses = key.samplers[i] == deadSamplers_[v];
            }
            if (!uses) continue;
            dead.push_back(key);
            sets.push_back(entry->value);
            if (entry->value == rec.lastTextureSet_) rec.lastTextureSet_ = VK_NULL_HANDLE;
        }
        for (std::size_t i = 0; i < dead.size(); ++i) textureSets_.erase(dead[i]);
        if (!sets.empty() && textureSetPool_)
            vkFreeDescriptorSets(device_, textureSetPool_, static_cast<std::uint32_t>(sets.size()),
                    sets.data());
        deadViews_.clear();
        deadSamplers_.clear();
    }

    VkFormat textureFormat(TextureFormat format) const
    {
        return format == TextureFormat::Depth24Stencil8 ? depthStencilFormat_ : toVkFormat(format);
    }

    void imageBarrier(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect,
            std::uint32_t firstMip, std::uint32_t mipCount, std::uint32_t firstLayer,
            std::uint32_t layers, VkImageLayout from, VkImageLayout to)
    {
        VkImageMemoryBarrier2 barrier = {};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = layoutStage(from);
        barrier.srcAccessMask = layoutAccess(from);
        barrier.dstStageMask = layoutStage(to);
        barrier.dstAccessMask = layoutAccess(to);
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange.aspectMask = aspect;
        barrier.subresourceRange.baseMipLevel = firstMip;
        barrier.subresourceRange.levelCount = mipCount;
        barrier.subresourceRange.baseArrayLayer = firstLayer;
        barrier.subresourceRange.layerCount = layers;

        VkDependencyInfo dependency = {};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        cmdBarrier(commands, &dependency);
    }

    VkCommandBuffer allocateCommands()
    {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkCommandBufferAllocateInfo allocate = {};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = commandPool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        vkAllocateCommandBuffers(device_, &allocate, &commands);
        return commands;
    }

    void beginCommands(VkCommandBuffer commands)
    {
        VkCommandBufferBeginInfo begin = {};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(commands, &begin);
    }

    VkBuffer stagingBuffer(const void* data, std::uint32_t size)
    {
        VulkanBuffer staging;
        staging.size = size;
        staging.vkUsage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (!createVersion(staging, nullptr))
        {
            log("Vulkan: could not create a temporary upload buffer");
            return VK_NULL_HANDLE;
        }
        memcpy(staging.versions[0].mapped, data, size);
        Garbage item;
        item.frame = frameNumber_;
        item.buffer = staging.versions[0].buffer;
        item.allocation = staging.versions[0].allocation;
        retire(item);
        return staging.versions[0].buffer;
    }

    void writeBarrier(VkCommandBuffer commands, VkPipelineStageFlags2 stage)
    {
        VkMemoryBarrier2 barrier = {};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstStageMask = stage;
        VkDependencyInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        info.memoryBarrierCount = 1;
        info.pMemoryBarriers = &barrier;
        cmdBarrier(commands, &info);
    }

    void transferBarrier(VkCommandBuffer commands)
    {
        VkMemoryBarrier2 barrier = {};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        VkDependencyInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        info.memoryBarrierCount = 1;
        info.pMemoryBarriers = &barrier;
        cmdBarrier(commands, &info);
    }

    // Resources are shared by every queue family the lists run on: no ownership transfers.
    void share(VkSharingMode& mode, std::uint32_t& count, const std::uint32_t*& families)
    {
        if (!sharedCount_)
        {
            sharedFamilies_[sharedCount_++] = families_[0];
            for (std::uint32_t q = 1; q < 3; ++q)
            {
                bool known = false;
                for (std::uint32_t i = 0; i < sharedCount_; ++i)
                    known = known || sharedFamilies_[i] == families_[q];
                if (!known) sharedFamilies_[sharedCount_++] = families_[q];
            }
        }
        mode = sharedCount_ > 1 ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE;
        count = sharedCount_ > 1 ? sharedCount_ : 0;
        families = sharedCount_ > 1 ? sharedFamilies_ : nullptr;
    }

    // Queries and readbacks are recorded on the frame list only.
    bool onList(const char* message)
    {
        if (r().implicit) return false;
        log(message);
        return true;
    }

    void retire(const Garbage& item)
    {
        SharedLock guard(garbageMutex_, listsOpen_);
        garbage_.push_back(item);
    }

    Recording& r()
    {
        Recording* current = tlsRecording;
        return current && current->owner == this ? *current : main_;
    }

    static std::uint32_t queueIndex(Queue queue) { return static_cast<std::uint32_t>(queue); }

    // The queue a list of this kind runs on: its own, or the graphics queue.
    Queue runQueue(Queue queue) const
    {
        return families_[queueIndex(queue)] == families_[0] ? Queue::Graphics : queue;
    }

    VkCommandBuffer cmd() { return cmd(r()); }

    VkCommandBuffer cmd(Recording& rec)
    {
        if (rec.commands_ || !rec.implicit) return rec.commands_;
        return openMainSegment();
    }

    static void resetBound(RecordingState& state)
    {
        state.boundPipeline_ = VK_NULL_HANDLE;
        state.boundLayout_ = VK_NULL_HANDLE;
        state.pushLayout_ = VK_NULL_HANDLE;
        state.vertexDirty_ = true;
        state.indexDirty_ = true;
        state.uniformDirty_ = true;
        state.textureDirty_ = true;
        state.storageDirty_ = true;
        state.imageDirty_ = true;
        state.bindlessDirty_ = true;
        state.accelerationDirty_ = true;
        state.lastSet_ = VK_NULL_HANDLE;
        state.lastStorageSet_ = VK_NULL_HANDLE;
        state.lastTextureSet_ = VK_NULL_HANDLE;
    }

    Segment* pushSegment()
    {
        if (segmentCount_ >= kMaxSegments)
        {
            log("Vulkan: too many command lists in this frame");
            return nullptr;
        }
        Segment& segment = segments_[segmentCount_++];
        segment = Segment();
        return &segment;
    }

    // The frame's own list goes on in a new command buffer, placed after every list so far.
#if defined(_MSC_VER)
    __declspec(noinline)
#else
    __attribute__((noinline))
#endif
    VkCommandBuffer
            openMainSegment()
    {
        if (!frameReady_) return VK_NULL_HANDLE;
        Frame& frame = frames_[frameIndex_];
        if (frame.usedMain == frame.mainBuffers.size())
        {
            const VkCommandBuffer fresh = allocateCommands();
            if (!fresh) return VK_NULL_HANDLE;
            frame.mainBuffers.push_back(fresh);
        }
        Segment* segment = pushSegment();
        if (!segment) return VK_NULL_HANDLE;
        const VkCommandBuffer commands = frame.mainBuffers[frame.usedMain++];
        vkResetCommandBuffer(commands, 0);
        beginCommands(commands);
        segment->commands = commands;
        segment->waitCount = mainWaitCount_;
        for (std::uint32_t i = 0; i < mainWaitCount_; ++i) segment->waits[i] = mainWaits_[i];
        mainWaitCount_ = 0;
        main_.commands_ = commands;
        main_.segment = segmentCount_ - 1;
        lastMainSegment_ = main_.segment;
        resetBound(main_);
        if (segment->waitCount) fullBarrier(commands);
        return commands;
    }

    // Makes everything before it visible to everything after it on the same queue.
    void fullBarrier(VkCommandBuffer commands)
    {
        VkMemoryBarrier2 barrier = {};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        VkDependencyInfo dependency = {};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    // Ends the frame list's current command buffer: what it did is settled and made visible
    // to the lists that come after it.
    void closeMainSegment()
    {
        if (!main_.commands_) return;
        Recording* const current = tlsRecording;
        tlsRecording = nullptr;
        settleImages(main_.commands_);
        fullBarrier(main_.commands_);
        tlsRecording = current;
        main_.commands_ = VK_NULL_HANDLE;
    }

    void markWindow()
    {
        if (main_.commands_ && main_.segment < segmentCount_)
            segments_[main_.segment].window = true;
    }

    Recording* takeList(Queue queue)
    {
        Frame& frame = frames_[frameIndex_];
        for (std::size_t i = frame.usedLists; i < frame.lists.size(); ++i)
        {
            if (frame.lists[i]->queue != queue) continue;
            Recording* found = frame.lists[i];
            frame.lists[i] = frame.lists[frame.usedLists];
            frame.lists[frame.usedLists++] = found;
            return found;
        }
        Recording* list = new Recording();
        list->owner = this;
        list->queue = queue;
        list->pools = &list->ownPools;
        VkCommandPoolCreateInfo pool = {};
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.queueFamilyIndex = families_[queueIndex(runQueue(queue))];
        VkCommandBufferAllocateInfo allocate = {};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        if (vkCreateCommandPool(device_, &pool, nullptr, &list->commandPool) != VK_SUCCESS)
        {
            delete list;
            return nullptr;
        }
        allocate.commandPool = list->commandPool;
        if (vkAllocateCommandBuffers(device_, &allocate, &list->buffer) != VK_SUCCESS)
        {
            vkDestroyCommandPool(device_, list->commandPool, nullptr);
            delete list;
            return nullptr;
        }
        frame.lists.push_back(list);
        const std::size_t last = frame.lists.size() - 1;
        frame.lists[last] = frame.lists[frame.usedLists];
        frame.lists[frame.usedLists++] = list;
        return list;
    }

    void resetLists(Frame& frame)
    {
        for (std::size_t i = 0; i < frame.usedLists; ++i)
        {
            Recording& list = *frame.lists[i];
            vkResetCommandPool(device_, list.commandPool, 0);
            for (std::size_t p = 0; p < list.ownPools.pools.size() && p <= list.ownPools.current;
                    ++p)
                vkResetDescriptorPool(device_, list.ownPools.pools[p], 0);
            list.ownPools.current = 0;
            static_cast<RecordingState&>(list) = RecordingState();
            list.commands_ = VK_NULL_HANDLE;
            list.users.store(0);
            list.epoch = 0;
        }
        frame.usedLists = 0;
    }

    void destroyLists(Frame& frame)
    {
        for (Recording* list: frame.lists)
        {
            for (VkDescriptorPool pool: list->ownPools.pools)
                vkDestroyDescriptorPool(device_, pool, nullptr);
            vkDestroyCommandPool(device_, list->commandPool, nullptr);
            delete list;
        }
        frame.lists.clear();
        frame.usedLists = 0;
    }

    // Over the device-local heaps. With VK_EXT_memory_budget the system's numbers; without it
    // 80 % of the heap and the memory this driver holds, as VMA's vmaGetHeapBudgets does.
    ColorSpace windowColorSpace() const override { return colorSpace_; }

    // The swapchain format that goes with an HDR colour space.
    static VkSurfaceFormatKHR hdrFormat(ColorSpace space)
    {
        if (space == ColorSpace::HDR10)
            return { VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT };
        if (space == ColorSpace::HDRLinear)
            return { VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT };
        return { VK_FORMAT_UNDEFINED, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
    }

    MemoryUsage memoryUsage() const override
    {
        const VkPhysicalDeviceMemoryProperties& memory = memory_.properties();
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {};
        budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
        if (caps_.memoryBudget)
        {
            VkPhysicalDeviceMemoryProperties2 properties = {};
            properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
            properties.pNext = &budget;
            vkGetPhysicalDeviceMemoryProperties2(physicalDevice_, &properties);
        }
        MemoryUsage usage;
        for (std::uint32_t heap = 0; heap < memory.memoryHeapCount; ++heap)
        {
            if (!(memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
            const VkDeviceSize size = memory.memoryHeaps[heap].size;
            const VkDeviceSize own = memory_.heapBytes(heap);
            VkDeviceSize granted = caps_.memoryBudget ? budget.heapBudget[heap] : 0;
            VkDeviceSize used = caps_.memoryBudget ? budget.heapUsage[heap] : 0;
            if (granted == 0) granted = size * 8 / 10;
            if (granted > size) granted = size;
            if (used < own) used = own;
            usage.budget += granted;
            usage.usage += used;
        }
        return usage;
    }

    CommandListHandle createCommandList(Queue queue) override
    {
        if (!caps_.commandLists || !frameReady_ || main_.passActive_ || main_.computeActive_ ||
                !onFrameThread())
        {
            log("createCommandList: not supported, no frame in progress, not the thread of "
                "beginFrame, or a pass of the frame's list is open");
            return CommandListHandle();
        }
        if (segmentCount_ + 2 > kMaxSegments)
        {
            log("createCommandList: too many command lists in this frame");
            return CommandListHandle();
        }
        Recording* list = takeList(queue);
        if (!list) return CommandListHandle();
        // Set once a frame, before any worker has a list: they read it without a lock.
        if (!listsOpen_) listsOpen_ = true;
        closeMainSegment();
        Segment* segment = pushSegment();
        segment->list = list;
        segment->queue = runQueue(queue);
        // A list sees what the frame list recorded before it.
        if (segment->queue != Queue::Graphics && lastMainSegment_ < segmentCount_ - 1)
            segment->waits[segment->waitCount++] = lastMainSegment_;
        list->segment = segmentCount_ - 1;
        list->epoch = listEpoch_;
        list->commands_ = list->buffer;
        beginCommands(list->buffer);
        CommandListHandle handle;
        handle.id = ((listEpoch_ & 0xFFFFFFu) << 8) | segmentCount_;
        return handle;
    }

    Recording* listOf(CommandListHandle handle)
    {
        const std::uint32_t index = (handle.id & 0xFFu) - 1;
        if (!handle.valid() || (handle.id >> 8) != (listEpoch_ & 0xFFFFFFu) ||
                index >= segmentCount_ || !segments_[index].list)
            return nullptr;
        return segments_[index].list;
    }

    void setCommandList(CommandListHandle handle) override
    {
        Recording* list = handle.valid() ? listOf(handle) : nullptr;
        if (handle.valid() && !list)
        {
            log("setCommandList: not a list of this frame");
            return;
        }
        if (list == tlsRecording && list) return;
        releaseList();
        if (!list) return;
        if (list->users.fetch_add(1) != 0)
        {
            list->users.fetch_sub(1);
            log("setCommandList: another thread is recording into this list");
            return;
        }
        tlsRecording = list;
        tlsEpoch = list->epoch;
    }

    // The calling thread lets go of its list.
    void releaseList()
    {
        Recording* const list = tlsRecording;
        tlsRecording = nullptr;
        if (list && list->owner == this && list->epoch == tlsEpoch) list->users.fetch_sub(1);
    }

    bool onFrameThread() const { return frameThread_ == &tlsThreadMark; }

    void waitCommandList(CommandListHandle other) override
    {
        Recording* target = listOf(other);
        Recording& rec = r();
        const std::uint32_t before = rec.implicit ? segmentCount_ : rec.segment;
        std::uint32_t* count = rec.implicit ? &mainWaitCount_ : &segments_[rec.segment].waitCount;
        if (!target || target->segment >= before || *count >= kMaxListWaits ||
                (rec.implicit && (rec.passActive_ || rec.computeActive_)))
        {
            log("waitCommandList: not a list created before this one, too many waits, or a pass "
                "is open");
            return;
        }
        if (rec.implicit && !onFrameThread())
        {
            log("waitCommandList: a thread without a list must be the thread of beginFrame");
            return;
        }
        if (rec.implicit)
        {
            closeMainSegment();
            mainWaits_[mainWaitCount_++] = target->segment;
        }
        else
        {
            segments_[rec.segment].waits[(*count)++] = target->segment;
            fullBarrier(rec.commands_);
        }
    }

    Queue queueOf(VkCommandBuffer commands)
    {
        Recording* current = tlsRecording;
        if (current && current->owner == this && current->commands_ == commands)
            return runQueue(current->queue);
        return Queue::Graphics;
    }

    // Barriers recorded on a compute or transfer queue keep only the stages and accesses that
    // queue has; the graphics ones become all commands.
    static void fitBarrier(Queue queue, VkPipelineStageFlags2& stages, VkAccessFlags2& access)
    {
        VkPipelineStageFlags2 allowed =
                VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT | VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT |
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_2_HOST_BIT |
                VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT |
                VK_PIPELINE_STAGE_2_CLEAR_BIT;
        VkAccessFlags2 kept = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT |
                              VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT |
                              VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_HOST_WRITE_BIT;
        if (queue == Queue::Compute)
        {
            allowed |=
                    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT;
            kept |= VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT |
                    VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT |
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        }
        if (stages & ~allowed) stages = (stages & allowed) | VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        access &= kept;
    }

    void cmdBarrier(VkCommandBuffer commands, const VkDependencyInfo* info)
    {
        const Queue queue = queueOf(commands);
        if (queue == Queue::Graphics)
        {
            vkCmdPipelineBarrier2(commands, info);
            return;
        }
        VkDependencyInfo fitted = *info;
        ct::Vector<VkMemoryBarrier2> memory;
        ct::Vector<VkBufferMemoryBarrier2> buffers;
        ct::Vector<VkImageMemoryBarrier2> images;
        for (std::uint32_t i = 0; i < info->memoryBarrierCount; ++i)
        {
            VkMemoryBarrier2 barrier = info->pMemoryBarriers[i];
            fitBarrier(queue, barrier.srcStageMask, barrier.srcAccessMask);
            fitBarrier(queue, barrier.dstStageMask, barrier.dstAccessMask);
            memory.push_back(barrier);
        }
        for (std::uint32_t i = 0; i < info->bufferMemoryBarrierCount; ++i)
        {
            VkBufferMemoryBarrier2 barrier = info->pBufferMemoryBarriers[i];
            fitBarrier(queue, barrier.srcStageMask, barrier.srcAccessMask);
            fitBarrier(queue, barrier.dstStageMask, barrier.dstAccessMask);
            buffers.push_back(barrier);
        }
        for (std::uint32_t i = 0; i < info->imageMemoryBarrierCount; ++i)
        {
            VkImageMemoryBarrier2 barrier = info->pImageMemoryBarriers[i];
            fitBarrier(queue, barrier.srcStageMask, barrier.srcAccessMask);
            fitBarrier(queue, barrier.dstStageMask, barrier.dstAccessMask);
            images.push_back(barrier);
        }
        fitted.pMemoryBarriers = memory.data();
        fitted.pBufferMemoryBarriers = buffers.data();
        fitted.pImageMemoryBarriers = images.data();
        vkCmdPipelineBarrier2(commands, &fitted);
    }

    // Ends the frame's command buffers and submits them in order, one batch per run of them on
    // one queue. Lists on other queues are ordered by the timeline semaphores of their queues.
    // The acquire waits go to the first batch that draws to a window, the signals and the fence
    // to the last graphics batch.
    bool submitSegments(const VkSemaphore* waits, std::uint32_t waitCount,
            const VkSemaphore* signals, std::uint32_t signalCount, VkFence fence)
    {
        Recording* const previous = tlsRecording;
        for (std::uint32_t i = 0; i < segmentCount_; ++i)
        {
            Segment& segment = segments_[i];
            if (segment.list)
            {
                if (segment.list->users.load() != 0)
                    log("endFrame: a thread still records into a command list; call "
                        "setCommandList(CommandListHandle()) when it is done");
                tlsRecording = segment.list;
                if (segment.list->passActive_ || segment.list->computeActive_)
                {
                    log("endFrame: a pass of a command list is still open");
                    endRenderPass();
                    endComputePass();
                }
                settleImages(segment.list->buffer);
                for (; segment.list->openLabels_ > 0; --segment.list->openLabels_)
                    endLabel_(segment.list->buffer);
                segment.commands = segment.list->buffer;
            }
            vkEndCommandBuffer(segment.commands);
        }
        tlsRecording = previous;
        main_.commands_ = VK_NULL_HANDLE;

        // The frame list closes every frame, so the last segment is on the graphics queue.
        std::uint32_t windowSegment = segmentCount_ - 1;
        for (std::uint32_t i = 0; i < segmentCount_; ++i)
            if (segments_[i].window)
            {
                windowSegment = i;
                break;
            }

        bool fine = true;
        for (std::uint32_t start = 0; start < segmentCount_;)
        {
            const Queue queue = segments_[start].queue;
            const std::uint32_t q = queueIndex(queue);
            std::uint32_t end = start + 1;
            while (end < segmentCount_ && segments_[end].queue == queue &&
                    segments_[end].waitCount == 0)
                ++end;
            const bool lastBatch = end == segmentCount_;

            VkCommandBufferSubmitInfo buffers[kMaxSegments];
            VkSemaphoreSubmitInfo waitInfos[kMaxListWaits + kMaxWindows + 1];
            VkSemaphoreSubmitInfo signalInfos[kMaxWindows + 1];
            std::uint32_t bufferCount = 0;
            std::uint32_t waitInfoCount = 0;
            std::uint32_t signalInfoCount = 0;
            bool windowBatch = false;
            for (std::uint32_t i = start; i < end; ++i)
            {
                buffers[bufferCount] = {};
                buffers[bufferCount].sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
                buffers[bufferCount++].commandBuffer = segments_[i].commands;
                windowBatch = windowBatch || i == windowSegment;
            }
            const Segment& first = segments_[start];
            if (queue != Queue::Graphics && transferValue_)
            {
                VkSemaphoreSubmitInfo& info = waitInfos[waitInfoCount++];
                info = {};
                info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
                info.semaphore = timelines_[0];
                info.value = transferValue_;
                info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            }
            for (std::uint32_t w = 0; w < first.waitCount; ++w)
            {
                const Segment& waited = segments_[first.waits[w]];
                if (waited.queue == queue) continue;
                VkSemaphoreSubmitInfo& info = waitInfos[waitInfoCount++];
                info = {};
                info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
                info.semaphore = timelines_[queueIndex(waited.queue)];
                info.value = waited.value;
                info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            }
            for (std::uint32_t w = 0; windowBatch && w < waitCount; ++w)
            {
                VkSemaphoreSubmitInfo& info = waitInfos[waitInfoCount++];
                info = {};
                info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
                info.semaphore = waits[w];
                info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            }
            const std::uint64_t value = ++timelineValues_[q];
            for (std::uint32_t i = start; i < end; ++i) segments_[i].value = value;
            frames_[frameIndex_].queueValues[q] = value;
            VkSemaphoreSubmitInfo& timeline = signalInfos[signalInfoCount++];
            timeline = {};
            timeline.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
            timeline.semaphore = timelines_[q];
            timeline.value = value;
            timeline.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            for (std::uint32_t i = 0; lastBatch && i < signalCount; ++i)
            {
                VkSemaphoreSubmitInfo& info = signalInfos[signalInfoCount++];
                info = {};
                info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
                info.semaphore = signals[i];
                info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            }
            VkSubmitInfo2 submit = {};
            submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
            submit.waitSemaphoreInfoCount = waitInfoCount;
            submit.pWaitSemaphoreInfos = waitInfos;
            submit.commandBufferInfoCount = bufferCount;
            submit.pCommandBufferInfos = buffers;
            submit.signalSemaphoreInfoCount = signalInfoCount;
            submit.pSignalSemaphoreInfos = signalInfos;
            const VkResult result =
                    vkQueueSubmit2(queues_[q], 1, &submit, lastBatch ? fence : VK_NULL_HANDLE);
            if (!checkDevice(result) || result != VK_SUCCESS) fine = false;
            start = end;
        }
        segmentCount_ = 0;
        transferValue_ = 0;
        listsOpen_ = false;
        ++listEpoch_;
        return fine;
    }

    VkCommandBuffer transferCommands()
    {
        if (frameReady_ && !r().passActive_)
        {
            settleImages(cmd());
            return cmd();
        }
        if (!pendingTransfer_)
        {
            pendingTransfer_ = allocateCommands();
            beginCommands(pendingTransfer_);
        }
        return pendingTransfer_;
    }

    bool beginImmediate()
    {
        if (!immediateCommands_) immediateCommands_ = allocateCommands();
        if (!immediateCommands_) return false;
        vkResetCommandBuffer(immediateCommands_, 0);
        beginCommands(immediateCommands_);
        return true;
    }

    bool endImmediate()
    {
        vkEndCommandBuffer(immediateCommands_);
        VkSubmitInfo submit = {};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &immediateCommands_;
        const bool submitted = vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS;
        vkQueueWaitIdle(queue_);
        return submitted;
    }

    // Submits everything recorded so far, every list included, and waits for the device.
    // The frame goes on in new command buffers; the lists of the frame are closed.
    void flush()
    {
        if (!frameReady_)
        {
            if (!pendingTransfer_) return;
            submitPendingTransfer();
            vkQueueWaitIdle(queues_[0]);
            stagingBytes_ = 0;
            return;
        }
        Recording* const current = tlsRecording;
        tlsRecording = nullptr;
        settleImages(cmd());
        tlsRecording = current;
        VkSemaphore waits[kMaxWindows];
        VkPipelineStageFlags stages[kMaxWindows];
        const std::uint32_t waitCount = pendingWaits(waits, stages, false);
        submitPendingTransfer();
        if (!submitSegments(waits, waitCount, nullptr, 0, VK_NULL_HANDLE))
            log("Vulkan: could not submit the pending commands");
        checkDevice(vkDeviceWaitIdle(device_));
        stagingBytes_ = 0;
        Frame& frame = frames_[frameIndex_];
        frame.usedMain = 0;
        resetLists(frame);
        resetBound(main_);
        mainWaitCount_ = 0;
        lastMainSegment_ = kMaxSegments;
        tlsRecording = nullptr;
    }

    bool supportedFormat(const TextureDesc& desc) const
    {
        const FormatFamily family = formatFamily(desc.format);
        if (family == FormatFamily::Plain) return true;
        if ((desc.usage & kTextureRenderTarget) || desc.type == TextureType::Texture3D)
            return false;
        if (family == FormatFamily::BC) return caps_.textureBC;
        if (family == FormatFamily::ETC2) return caps_.textureETC2;
        return caps_.textureASTC;
    }

    VkImageView attachmentView(VulkanTexture& texture, std::uint32_t mip, std::uint32_t layer)
    {
        SharedLock guard(viewMutex_, listsOpen_);
        for (size_t i = 0; i < texture.attachmentViews.size(); ++i)
            if (texture.attachmentViews[i].mip == mip && texture.attachmentViews[i].layer == layer)
                return texture.attachmentViews[i].view;

        VkImageViewCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        info.image = texture.image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = textureFormat(texture.format);
        info.subresourceRange.aspectMask = aspectOf(texture.format);
        info.subresourceRange.baseMipLevel = mip;
        info.subresourceRange.levelCount = 1;
        info.subresourceRange.baseArrayLayer = layer;
        info.subresourceRange.layerCount = 1;
        VkImageViewUsageCreateInfo usage = {};
        info.pNext = viewUsage(texture, usage);

        AttachmentView entry;
        if (vkCreateImageView(device_, &info, nullptr, &entry.view) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        entry.mip = mip;
        entry.layer = layer;
        texture.attachmentViews.push_back(entry);
        return entry.view;
    }

    void recordUpload(const VulkanTexture& texture, std::uint32_t mip, std::uint32_t layer,
            const void* data)
    {
        const bool volume = texture.type == TextureType::Texture3D;
        TextureRegion region;
        region.mip = mip;
        region.layer = volume ? 0 : layer;
        region.width = mipSize(texture.width, mip);
        region.height = mipSize(texture.height, mip);
        region.depth = volume ? mipSize(texture.depth, mip) : 1;
        recordCopy(texture, region, data);
    }

    void recordCopy(const VulkanTexture& texture, const TextureRegion& region, const void* data)
    {
        const UploadLayout layout = uploadLayout(texture.format, region);
        VulkanBuffer staging;
        staging.size = static_cast<std::uint32_t>(layout.size);
        staging.vkUsage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (!createVersion(staging, nullptr))
        {
            log("Vulkan: could not create the upload buffer of a texture");
            return;
        }
        memcpy(staging.versions[0].mapped, data, layout.size);
        Garbage item;
        item.frame = frameNumber_;
        item.buffer = staging.versions[0].buffer;
        item.allocation = staging.versions[0].allocation;
        retire(item);

        const bool volume = texture.type == TextureType::Texture3D;
        const std::uint32_t firstLayer = volume ? 0 : region.layer;
        const std::uint32_t layers = volume ? 1 : region.depth;
        const std::uint32_t barrierCount = volume ? VK_REMAINING_ARRAY_LAYERS : layers;
        VkCommandBuffer commands = transferCommands();
        takeMemory(texture, commands);
        imageBarrier(commands, texture.image, VK_IMAGE_ASPECT_COLOR_BIT, region.mip, 1, firstLayer,
                barrierCount, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy copy = {};
        copy.bufferRowLength = region.rowLength;
        copy.bufferImageHeight = region.imageHeight;
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.mipLevel = region.mip;
        copy.imageSubresource.baseArrayLayer = firstLayer;
        copy.imageSubresource.layerCount = layers;
        copy.imageOffset.x = static_cast<std::int32_t>(region.x);
        copy.imageOffset.y = static_cast<std::int32_t>(region.y);
        copy.imageOffset.z = static_cast<std::int32_t>(volume ? region.layer : 0);
        copy.imageExtent.width = region.width;
        copy.imageExtent.height = region.height;
        copy.imageExtent.depth = volume ? region.depth : 1;
        vkCmdCopyBufferToImage(commands, staging.versions[0].buffer, texture.image,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        imageBarrier(commands, texture.image, VK_IMAGE_ASPECT_COLOR_BIT, region.mip, 1, firstLayer,
                barrierCount, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        stagingUsed(layout.size);
    }

    void stagingUsed(std::uint64_t bytes)
    {
        stagingBytes_ += bytes;
        if (frameReady_ || stagingBytes_ < kStagingBudget) return;
        flush();
        collectGarbage(true);
    }

    void recordMipmaps(const VulkanTexture& texture)
    {
        VkFormatProperties properties = {};
        vkGetPhysicalDeviceFormatProperties(physicalDevice_, textureFormat(texture.format),
                &properties);
        const VkFormatFeatureFlags blit = VK_FORMAT_FEATURE_BLIT_SRC_BIT |
                                          VK_FORMAT_FEATURE_BLIT_DST_BIT;
        if ((properties.optimalTilingFeatures & blit) != blit)
        {
            log("generateMipmaps: the device cannot blit this format");
            return;
        }
        const VkFilter filter =
                (properties.optimalTilingFeatures &
                        VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)
                        ? VK_FILTER_LINEAR
                        : VK_FILTER_NEAREST;
        const bool volume = texture.type == TextureType::Texture3D;
        const std::uint32_t layers = imageLayers(texture);
        const std::uint32_t barrierCount = barrierLayers(texture);
        VkCommandBuffer commands = transferCommands();
        for (std::uint32_t mip = 1; mip < texture.mipLevels; ++mip)
        {
            imageBarrier(commands, texture.image, VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 1, 0,
                    barrierCount, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            imageBarrier(commands, texture.image, VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0,
                    barrierCount, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

            VkImageBlit blit = {};
            blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.srcSubresource.mipLevel = mip - 1;
            blit.srcSubresource.layerCount = layers;
            blit.srcOffsets[1].x = static_cast<std::int32_t>(mipSize(texture.width, mip - 1));
            blit.srcOffsets[1].y = static_cast<std::int32_t>(mipSize(texture.height, mip - 1));
            blit.srcOffsets[1].z =
                    volume ? static_cast<std::int32_t>(mipSize(texture.depth, mip - 1)) : 1;
            blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.dstSubresource.mipLevel = mip;
            blit.dstSubresource.layerCount = layers;
            blit.dstOffsets[1].x = static_cast<std::int32_t>(mipSize(texture.width, mip));
            blit.dstOffsets[1].y = static_cast<std::int32_t>(mipSize(texture.height, mip));
            blit.dstOffsets[1].z =
                    volume ? static_cast<std::int32_t>(mipSize(texture.depth, mip)) : 1;
            vkCmdBlitImage(commands, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                    filter);

            imageBarrier(commands, texture.image, VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 1, 0,
                    barrierCount, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            imageBarrier(commands, texture.image, VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0,
                    barrierCount, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    }

    bool bindTextures(const VulkanPipeline& pipeline, VkCommandBuffer commands)
    {
        Recording& rec = r();
        VkImageView views[PipelineDesc::kMaxTextures] = {};
        VkSampler samplers[PipelineDesc::kMaxTextures] = {};
        for (std::uint32_t i = 0; i < pipeline.textureCount; ++i)
        {
            const TextureSlot& binding = rec.textureBindings_[pipeline.textureSlots[i]];
            VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(binding.texture));
            const VulkanSampler* sampler =
                    samplers_.get(handleCast<SamplerSlotHandle>(binding.sampler));
            if (!texture || !sampler)
            {
                log("draw: a texture the pipeline needs is not bound");
                return false;
            }
            views[i] = binding.mip == kAllMips ? texture->view : mipView(*texture, binding.mip);
            if (!views[i])
            {
                log("draw: could not create the view of a texture level the pipeline needs");
                return false;
            }
            samplers[i] = sampler->sampler;
        }

        bool sameSet = rec.lastTextureSet_ != VK_NULL_HANDLE &&
                       rec.lastTextureSetLayout_ == pipeline.textureSetLayout;
        for (std::uint32_t i = 0; sameSet && i < pipeline.textureCount; ++i)
            if (rec.lastViews_[i] != views[i] || rec.lastSamplers_[i] != samplers[i])
                sameSet = false;

        if (!sameSet)
        {
            TextureSetKey key;
            key.count = pipeline.textureCount;
            key.compute = pipeline.compute;
            for (std::uint32_t i = 0; i < pipeline.textureCount; ++i)
            {
                key.slots[i] = pipeline.textureSlots[i];
                key.views[i] = views[i];
                key.samplers[i] = samplers[i];
                rec.lastViews_[i] = views[i];
                rec.lastSamplers_[i] = samplers[i];
            }
            rec.lastTextureSetLayout_ = pipeline.textureSetLayout;
            SharedLock guard(textureSetMutex_, listsOpen_);
            const VkDescriptorSet* cached = textureSets_.find(key);
            if (cached) rec.lastTextureSet_ = *cached;
            else
            {
                rec.lastTextureSet_ = allocateTextureSet(pipeline.textureSetLayout);
                if (rec.lastTextureSet_ == VK_NULL_HANDLE)
                {
                    log("draw: out of descriptor sets for the textures");
                    return false;
                }
                VkDescriptorImageInfo infos[PipelineDesc::kMaxTextures] = {};
                VkWriteDescriptorSet writes[PipelineDesc::kMaxTextures] = {};
                for (std::uint32_t i = 0; i < pipeline.textureCount; ++i)
                {
                    infos[i].sampler = samplers[i];
                    infos[i].imageView = views[i];
                    infos[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                    writes[i].dstSet = rec.lastTextureSet_;
                    writes[i].dstBinding = pipeline.textureSlots[i];
                    writes[i].descriptorCount = 1;
                    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                    writes[i].pImageInfo = &infos[i];
                }
                vkUpdateDescriptorSets(device_, pipeline.textureCount, writes, 0, nullptr);
                textureSets_.put(key, rec.lastTextureSet_);
            }
        }
        vkCmdBindDescriptorSets(commands, bindPoint(pipeline), pipeline.layout, 1, 1,
                &rec.lastTextureSet_, 0, nullptr);
        return true;
    }

    // The texture sets outlive the frame: a set is written once and found again by what
    // it holds. They live in a pool of their own; a set is freed once a view or sampler it
    // holds is gone, and the whole pool is dropped when it fills up, waiting for the frames
    // in flight like any other garbage.
    void retireTextureSets()
    {
        textureSets_.clear();
        r().lastTextureSet_ = VK_NULL_HANDLE;
        if (!textureSetPool_) return;
        Garbage item;
        item.frame = frameNumber_;
        item.descriptorPool = textureSetPool_;
        retire(item);
        textureSetPool_ = VK_NULL_HANDLE;
    }

    VkDescriptorSet allocateTextureSet(VkDescriptorSetLayout layout)
    {
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            if (!textureSetPool_)
            {
                const VkDescriptorPoolSize size = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                    kTextureSetPoolSets * 16 };
                VkDescriptorPoolCreateInfo info = {};
                info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
                info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
                info.maxSets = kTextureSetPoolSets;
                info.poolSizeCount = 1;
                info.pPoolSizes = &size;
                if (vkCreateDescriptorPool(device_, &info, nullptr, &textureSetPool_) != VK_SUCCESS)
                {
                    textureSetPool_ = VK_NULL_HANDLE;
                    return VK_NULL_HANDLE;
                }
            }
            VkDescriptorSetAllocateInfo allocate = {};
            allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            allocate.descriptorPool = textureSetPool_;
            allocate.descriptorSetCount = 1;
            allocate.pSetLayouts = &layout;
            VkDescriptorSet set = VK_NULL_HANDLE;
            if (vkAllocateDescriptorSets(device_, &allocate, &set) == VK_SUCCESS) return set;
            retireTextureSets();
        }
        return VK_NULL_HANDLE;
    }

    bool bindUniforms(const VulkanPipeline& pipeline, VkCommandBuffer commands)
    {
        Recording& rec = r();
        VkBuffer buffers[PipelineDesc::kMaxUniformBlocks] = {};
        std::uint32_t ranges[PipelineDesc::kMaxUniformBlocks] = {};
        std::uint32_t offsets[PipelineDesc::kMaxUniformBlocks] = {};
        for (std::uint32_t i = 0; i < pipeline.uniformCount; ++i)
        {
            const UniformBinding& binding = rec.uniformBindings_[pipeline.uniformSlots[i]];
            VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(binding.handle));
            if (!buffer)
            {
                log("draw: a uniform buffer the pipeline needs is not bound");
                return false;
            }
            BufferVersion& version = buffer->versions[buffer->current];
            markUsed(version.lastUsedFrame, frameNumber_);
            buffers[i] = version.buffer;
            ranges[i] = binding.size;
            offsets[i] = binding.offset;
        }

        bool sameSet = rec.lastSet_ != VK_NULL_HANDLE && rec.lastSetLayout_ == pipeline.setLayout;
        for (std::uint32_t i = 0; sameSet && i < pipeline.uniformCount; ++i)
            if (rec.lastSetBuffers_[i] != buffers[i] || rec.lastSetRanges_[i] != ranges[i])
                sameSet = false;

        if (!sameSet)
        {
            rec.lastSet_ = allocateSet(pipeline.setLayout);
            if (!rec.lastSet_) return false;

            VkDescriptorBufferInfo infos[PipelineDesc::kMaxUniformBlocks] = {};
            VkWriteDescriptorSet writes[PipelineDesc::kMaxUniformBlocks] = {};
            for (std::uint32_t i = 0; i < pipeline.uniformCount; ++i)
            {
                infos[i].buffer = buffers[i];
                infos[i].range = ranges[i];
                writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[i].dstSet = rec.lastSet_;
                writes[i].dstBinding = pipeline.uniformSlots[i];
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                writes[i].pBufferInfo = &infos[i];
                rec.lastSetBuffers_[i] = buffers[i];
                rec.lastSetRanges_[i] = ranges[i];
            }
            vkUpdateDescriptorSets(device_, pipeline.uniformCount, writes, 0, nullptr);
            rec.lastSetLayout_ = pipeline.setLayout;
        }
        vkCmdBindDescriptorSets(commands, bindPoint(pipeline), pipeline.layout, 0, 1, &rec.lastSet_,
                pipeline.uniformCount, offsets);
        return true;
    }

    const VulkanPipeline* prepareDraw(std::uint64_t vertexEnd, std::uint32_t instanceCount,
            std::uint32_t firstInstance = 0, bool mesh = false)
    {
        Recording& rec = r();
        const VulkanPipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(rec.pipeline_));
        if (rec.passSkipped_) return nullptr;
        if (!rec.passActive_ || !pipeline || !pipeline->pipeline || pipeline->compute ||
                instanceCount == 0)
        {
            log("draw: no active render pass, no pipeline bound in this pass or no instances");
            return nullptr;
        }
        if (!sameTargets(pipeline->targets, rec.passFormats_))
        {
            log("draw: the pipeline was created for different render targets than this pass");
            return nullptr;
        }
        if (pipeline->mesh != mesh)
        {
            log(mesh ? "drawMesh: the bound pipeline has no mesh shader"
                     : "draw: a mesh pipeline is drawn with drawMesh");
            return nullptr;
        }

        VkBuffer buffers[PipelineDesc::kMaxVertexBuffers] = {};
        VkDeviceSize offsets[PipelineDesc::kMaxVertexBuffers] = {};
        for (std::uint32_t i = 0; i < pipeline->vertexBufferCount; ++i)
        {
            VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(rec.vertexBuffers_[i]));
            if (!buffer ||
                    (buffer->usage != BufferUsage::Vertex && buffer->usage != BufferUsage::Storage))
            {
                log("draw: a vertex buffer the pipeline needs is not bound");
                return nullptr;
            }
            const VertexBufferLayout& layout = pipeline->vertexBuffers[i];
            const std::uint64_t count = layout.step == VertexStep::Instance
                                                ? static_cast<std::uint64_t>(firstInstance) +
                                                          instanceCount
                                                : vertexEnd;
            if (rec.vertexOffsets_[i] + count * layout.stride > buffer->size)
            {
                log("draw: vertex or instance range is outside the vertex buffer");
                return nullptr;
            }
            BufferVersion& version = buffer->versions[buffer->current];
            markUsed(version.lastUsedFrame, frameNumber_);
            buffers[i] = version.buffer;
            offsets[i] = rec.vertexOffsets_[i];
        }

        VkCommandBuffer commands = cmd(rec);
        if (rec.boundPipeline_ != pipeline->pipeline)
        {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
            rec.boundPipeline_ = pipeline->pipeline;
            if (rec.boundLayout_ != pipeline->layout)
            {
                rec.boundLayout_ = pipeline->layout;
                rec.uniformDirty_ = true;
                rec.textureDirty_ = true;
                rec.storageDirty_ = true;
                rec.bindlessDirty_ = true;
                rec.accelerationDirty_ = true;
            }
            if (!rec.storageDirty_) markStorageWrites(*pipeline);

            VkFrontFace frontFace = pipeline->frontFace;
            if (rec.passOffscreen_)
                frontFace = frontFace == VK_FRONT_FACE_CLOCKWISE ? VK_FRONT_FACE_COUNTER_CLOCKWISE
                                                                 : VK_FRONT_FACE_CLOCKWISE;
            vkCmdSetFrontFace(commands, frontFace);
        }
        if (rec.vertexDirty_ && pipeline->vertexBufferCount > 0)
        {
            vkCmdBindVertexBuffers(commands, 0, pipeline->vertexBufferCount, buffers, offsets);
            rec.vertexDirty_ = false;
        }
        if (rec.uniformDirty_ && pipeline->uniformCount > 0)
        {
            if (!bindUniforms(*pipeline, commands)) return nullptr;
            rec.uniformDirty_ = false;
        }
        if (rec.textureDirty_ && pipeline->textureCount > 0)
        {
            if (!bindTextures(*pipeline, commands)) return nullptr;
            rec.textureDirty_ = false;
        }
        if (rec.bindlessDirty_ && pipeline->bindless)
        {
            vkCmdBindDescriptorSets(commands, bindPoint(*pipeline), pipeline->layout, kBindlessSet,
                    1, &bindlessSet_, 0, nullptr);
            rec.bindlessDirty_ = false;
        }
        if (rec.accelerationDirty_ && pipeline->accelerationSlots)
        {
            if (!bindAccelerations(*pipeline, commands)) return nullptr;
            rec.accelerationDirty_ = false;
        }
        for (std::uint32_t i = 0; i < pipeline->storageCount; ++i)
            if (!(pipeline->storageReadOnly & (1u << pipeline->storageSlots[i])))
                rec.storageUsedInPass_ = true;
        if (pipeline->addresses) rec.storageUsedInPass_ = true;
        if (pipeline->writesAddresses) markAddressWrites();
        if (rec.storageDirty_ && pipeline->storageCount > 0)
        {
            if (!bindStorageBuffers(*pipeline, commands)) return nullptr;
            rec.storageDirty_ = false;
        }
        pushConstants(*pipeline, commands);
        return pipeline;
    }

    VkShaderStageFlags graphicsStages() const
    {
        VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        if (caps_.geometryShaders) stages |= VK_SHADER_STAGE_GEOMETRY_BIT;
        if (caps_.tessellation)
            stages |= VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT |
                      VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
        if (caps_.meshShaders)
            stages |= VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT;
        return stages;
    }

    static VkPipelineBindPoint bindPoint(const VulkanPipeline& pipeline)
    {
        return pipeline.compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS;
    }

    void mergeSlots(std::uint32_t* slots, std::uint32_t& count, std::uint32_t capacity,
            std::uint32_t slotLimit, const VulkanShader& shader, BindingKind kind)
    {
        const std::uint32_t index = static_cast<std::uint32_t>(kind);
        for (std::uint32_t i = 0; i < shader.slotCount[index]; ++i)
        {
            const std::uint32_t slot = shader.slots[index][i];
            bool present = false;
            for (std::uint32_t j = 0; j < count; ++j)
                if (slots[j] == slot) present = true;
            if (present) continue;
            if (count >= capacity || slot >= slotLimit)
            {
                log("createPipeline: a shader uses too many bindings or a slot out of range");
                slotOverflow_ = true;
                continue;
            }
            slots[count++] = slot;
        }
    }

    static std::uint32_t readOnlySlots(const VulkanShader* const* shaders, std::uint32_t count)
    {
        const std::uint32_t storage = static_cast<std::uint32_t>(BindingKind::StorageBuffer);
        std::uint32_t declared = 0;
        std::uint32_t written = 0;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            if (!shaders[i]) continue;
            for (std::uint32_t j = 0; j < shaders[i]->slotCount[storage]; ++j)
            {
                const std::uint32_t slot = shaders[i]->slots[storage][j];
                if (slot >= 32) continue;
                declared |= 1u << slot;
                if (!(shaders[i]->storageReadOnly & (1u << slot))) written |= 1u << slot;
            }
        }
        return declared & ~written;
    }

    static void sortSlots(std::uint32_t* slots, std::uint32_t count)
    {
        for (std::uint32_t i = 1; i < count; ++i)
            for (std::uint32_t j = i; j > 0 && slots[j - 1] > slots[j]; --j)
            {
                const std::uint32_t swapped = slots[j];
                slots[j] = slots[j - 1];
                slots[j - 1] = swapped;
            }
    }

    // Layouts are shared by every pipeline with the same bindings and live until shutdown, so
    // pipelines with equal layouts keep the descriptor sets bound when one replaces the other.
    bool createSlotLayout(const std::uint32_t* slots, std::uint32_t count, VkDescriptorType type,
            VkShaderStageFlags stages, VkDescriptorSetLayout* layout)
    {
        SetLayoutKey key;
        key.type = type;
        key.stages = stages;
        key.count = count;
        for (std::uint32_t i = 0; i < count; ++i) key.slots[i] = slots[i];
        const VkDescriptorSetLayout* cached = setLayouts_.find(key);
        if (cached)
        {
            *layout = *cached;
            return true;
        }
        VkDescriptorSetLayoutBinding bindings[SetLayoutKey::kMaxSlots] = {};
        for (std::uint32_t i = 0; i < count; ++i)
        {
            bindings[i].binding = slots[i];
            bindings[i].descriptorType = type;
            bindings[i].descriptorCount = 1;
            bindings[i].stageFlags = stages;
        }
        VkDescriptorSetLayoutCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        info.bindingCount = count;
        info.pBindings = bindings;
        if (vkCreateDescriptorSetLayout(device_, &info, nullptr, layout) != VK_SUCCESS)
            return false;
        setLayouts_.put(key, *layout);
        return true;
    }

    bool createPipelineLayout(const VkPipelineLayoutCreateInfo& info, VkPipelineLayout* layout)
    {
        PipelineLayoutKey key;
        key.count = info.setLayoutCount;
        for (std::uint32_t i = 0; i < info.setLayoutCount; ++i) key.sets[i] = info.pSetLayouts[i];
        if (info.pushConstantRangeCount > 0)
        {
            key.pushSize = info.pPushConstantRanges[0].size;
            key.pushStages = info.pPushConstantRanges[0].stageFlags;
        }
        const VkPipelineLayout* cached = pipelineLayouts_.find(key);
        if (cached)
        {
            *layout = *cached;
            return true;
        }
        if (vkCreatePipelineLayout(device_, &info, nullptr, layout) != VK_SUCCESS) return false;
        pipelineLayouts_.put(key, *layout);
        return true;
    }

    // Each frame owns a list of pools: a full pool moves the frame on to the next one,
    // made when first needed, and the frame resets all it used once its fence is waited.
    VkDescriptorSet allocateSet(VkDescriptorSetLayout layout)
    {
        FramePools& pools = *r().pools;
        for (;;)
        {
            if (pools.current == pools.pools.size())
            {
                VkDescriptorPool pool = VK_NULL_HANDLE;
                if (pools.pools.size() >= kMaxFramePools || !createDescriptorPool(&pool))
                {
                    log("draw: out of descriptor sets for this frame");
                    return VK_NULL_HANDLE;
                }
                pools.pools.push_back(pool);
            }
            VkDescriptorSetAllocateInfo allocate = {};
            allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            allocate.descriptorPool = pools.pools[pools.current];
            allocate.descriptorSetCount = 1;
            allocate.pSetLayouts = &layout;
            VkDescriptorSet set = VK_NULL_HANDLE;
            const VkResult result = vkAllocateDescriptorSets(device_, &allocate, &set);
            if (result == VK_SUCCESS) return set;
            if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL)
            {
                log("draw: could not allocate a descriptor set");
                return VK_NULL_HANDLE;
            }
            ++pools.current;
        }
    }

    bool rawBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool visible, const char* name,
            BufferVersion& out)
    {
        VulkanBuffer buffer;
        buffer.size = static_cast<std::uint32_t>(size);
        buffer.vkUsage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        if (size > 0xFFFFFFFFull || !createVersion(buffer, name, visible))
        {
            log("Vulkan: could not create an acceleration structure buffer");
            return false;
        }
        out = buffer.versions[0];
        out.mapped = visible ? buffer.versions[0].allocation.mapped : nullptr;
        return true;
    }

    static VkAccelerationStructureGeometryKHR instanceGeometry(VkDeviceAddress data)
    {
        VkAccelerationStructureGeometryKHR geometry = {};
        geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
        geometry.geometry.instances.sType =
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        geometry.geometry.instances.data.deviceAddress = data;
        return geometry;
    }

    bool bottomGeometry(const AccelerationStructureDesc& desc,
            ct::Vector<VkAccelerationStructureGeometryKHR>& geometries,
            ct::Vector<VkAccelerationStructureBuildRangeInfoKHR>& ranges)
    {
        if (desc.geometryCount == 0 || !desc.geometries) return false;
        for (std::uint32_t i = 0; i < desc.geometryCount; ++i)
        {
            const RayGeometry& source = desc.geometries[i];
            VulkanBuffer* vertices = buffers_.get(handleCast<BufferSlot>(source.vertexBuffer));
            VulkanBuffer* indices =
                    source.indexBuffer.valid()
                            ? buffers_.get(handleCast<BufferSlot>(source.indexBuffer))
                            : nullptr;
            if (!vertices || (source.indexBuffer.valid() && !indices) || source.vertexCount == 0 ||
                    source.vertexStride < 12 || source.vertexStride % 4 != 0 ||
                    source.vertexOffset % 4 != 0 ||
                    !(vertices->vkUsage &
                            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR) ||
                    static_cast<std::uint64_t>(source.vertexOffset) +
                                    static_cast<std::uint64_t>(source.vertexCount - 1) *
                                            source.vertexStride +
                                    12 >
                            vertices->size)
                return false;
            const std::uint32_t corners = indices ? source.indexCount : source.vertexCount;
            if (corners == 0 || corners % 3 != 0) return false;
            const std::uint32_t indexSize =
                    indices && indices->indexFormat == IndexFormat::UInt32 ? 4 : 2;
            if (indices &&
                    (indices->usage != BufferUsage::Index || source.indexOffset % indexSize != 0 ||
                            static_cast<std::uint64_t>(source.indexOffset) +
                                            static_cast<std::uint64_t>(corners) * indexSize >
                                    indices->size))
                return false;

            BufferVersion& vertexVersion = vertices->versions[vertices->current];
            markUsed(vertexVersion.lastUsedFrame, frameNumber_);
            VkAccelerationStructureGeometryKHR geometry = {};
            geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            geometry.flags = source.opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR : 0;
            VkAccelerationStructureGeometryTrianglesDataKHR& triangles =
                    geometry.geometry.triangles;
            triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            triangles.vertexData.deviceAddress = vertexVersion.address + source.vertexOffset;
            triangles.vertexStride = source.vertexStride;
            triangles.maxVertex = source.vertexCount - 1;
            triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
            if (indices)
            {
                BufferVersion& indexVersion = indices->versions[indices->current];
                markUsed(indexVersion.lastUsedFrame, frameNumber_);
                triangles.indexType = indexSize == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
                triangles.indexData.deviceAddress = indexVersion.address + source.indexOffset;
            }
            geometries.push_back(geometry);
            VkAccelerationStructureBuildRangeInfoKHR range = {};
            range.primitiveCount = corners / 3;
            ranges.push_back(range);
        }
        return true;
    }

    bool recordBuild(VkAccelerationStructureBuildGeometryInfoKHR& build,
            const VkAccelerationStructureBuildRangeInfoKHR* ranges, VkDeviceSize scratchSize)
    {
        BufferVersion scratch;
        if (!rawBuffer(scratchSize + scratchAlignment_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false,
                    nullptr, scratch))
            return false;
        Garbage item;
        item.frame = frameNumber_;
        item.buffer = scratch.buffer;
        item.allocation = scratch.allocation;
        retire(item);
        build.scratchData.deviceAddress =
                (scratch.address + scratchAlignment_ - 1) / scratchAlignment_ * scratchAlignment_;

        VkCommandBuffer commands = transferCommands();
        VkMemoryBarrier2 before = {};
        before.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        before.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        before.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        before.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        before.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                               VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR |
                               VK_ACCESS_2_SHADER_READ_BIT;
        VkDependencyInfo dependency = {};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &before;
        cmdBarrier(commands, &dependency);
        buildAccel_(commands, 1, &build, &ranges);
        VkMemoryBarrier2 after = {};
        after.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        after.srcStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        after.srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        after.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        after.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        dependency.pMemoryBarriers = &after;
        cmdBarrier(commands, &dependency);
        return true;
    }

    bool createRayLayouts()
    {
        VkDescriptorSetLayoutBinding bindings[kMaxAccelerationStructures] = {};
        for (std::uint32_t i = 0; i < kMaxAccelerationStructures; ++i)
        {
            bindings[i].binding = i;
            bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            bindings[i].descriptorCount = 1;
            bindings[i].stageFlags = VK_SHADER_STAGE_ALL;
        }
        VkDescriptorSetLayoutCreateInfo layout = {};
        layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layout.bindingCount = kMaxAccelerationStructures;
        layout.pBindings = bindings;
        if (vkCreateDescriptorSetLayout(device_, &layout, nullptr, &rayLayout_) != VK_SUCCESS)
            return false;
        layout.bindingCount = 0;
        layout.pBindings = nullptr;
        return vkCreateDescriptorSetLayout(device_, &layout, nullptr, &emptyLayout_) == VK_SUCCESS;
    }

    bool bindAccelerations(const VulkanPipeline& pipeline, VkCommandBuffer commands)
    {
        Recording& rec = r();
        VkAccelerationStructureKHR handles[kMaxAccelerationStructures] = {};
        VkWriteDescriptorSetAccelerationStructureKHR infos[kMaxAccelerationStructures] = {};
        VkWriteDescriptorSet writes[kMaxAccelerationStructures] = {};
        std::uint32_t count = 0;
        for (std::uint32_t slot = 0; slot < kMaxAccelerationStructures; ++slot)
        {
            if (!(pipeline.accelerationSlots & (1u << slot))) continue;
            const VulkanAccel* accel = accels_.get(handleCast<AccelSlot>(rec.accelerations_[slot]));
            if (!accel || !accel->built)
            {
                log("draw: an acceleration structure the pipeline needs is not bound or not built");
                return false;
            }
            handles[count] = accel->handle;
            infos[count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
            infos[count].accelerationStructureCount = 1;
            infos[count].pAccelerationStructures = &handles[count];
            writes[count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[count].pNext = &infos[count];
            writes[count].dstBinding = slot;
            writes[count].descriptorCount = 1;
            writes[count].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            ++count;
        }
        const VkDescriptorSet set = allocateSet(rayLayout_);
        if (!set) return false;
        for (std::uint32_t i = 0; i < count; ++i) writes[i].dstSet = set;
        vkUpdateDescriptorSets(device_, count, writes, 0, nullptr);
        vkCmdBindDescriptorSets(commands, bindPoint(pipeline), pipeline.layout, kRaySet, 1, &set, 0,
                nullptr);
        return true;
    }

    // A shader that writes through addresses may write any buffer whose address was handed
    // out: nothing tells which, and addresses can come from other buffers.
    void markAddressWrites()
    {
        if (addressedCount_.load(ct::MemoryOrder::Relaxed) == 0) return;
        SharedLock guard(addressMutex_, listsOpen_);
        for (std::size_t i = 0; i < addressed_.size(); ++i)
        {
            VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(addressed_[i]));
            if (!buffer) continue;
            buffer->listed = false;
            if (buffer->addressed) markWritten(buffer->gpuWritten);
        }
        addressed_.clear();
        addressedCount_.store(0, ct::MemoryOrder::Relaxed);
    }

    void unlistAddressed(BufferHandle handle)
    {
        SharedLock guard(addressMutex_, listsOpen_);
        for (std::size_t i = 0; i < addressed_.size(); ++i)
        {
            if (!(addressed_[i] == handle)) continue;
            addressed_[i] = addressed_.back();
            addressed_.pop_back();
            break;
        }
        addressedCount_.store(static_cast<std::uint32_t>(addressed_.size()),
                ct::MemoryOrder::Relaxed);
    }

    void markStorageWrites(const VulkanPipeline& pipeline)
    {
        const Recording& rec = r();
        for (std::uint32_t i = 0; i < pipeline.storageCount; ++i)
        {
            const std::uint32_t slot = pipeline.storageSlots[i];
            VulkanBuffer* buffer =
                    buffers_.get(handleCast<BufferSlot>(rec.storageBindings_[slot].handle));
            if (buffer && !(pipeline.storageReadOnly & (1u << slot)))
                markWritten(buffer->gpuWritten);
        }
    }

    bool bindStorageBuffers(const VulkanPipeline& pipeline, VkCommandBuffer commands)
    {
        Recording& rec = r();
        VkDescriptorBufferInfo infos[PipelineDesc::kMaxStorageBuffers] = {};
        for (std::uint32_t i = 0; i < pipeline.storageCount; ++i)
        {
            const UniformBinding& binding = rec.storageBindings_[pipeline.storageSlots[i]];
            VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(binding.handle));
            if (!buffer)
            {
                log("draw: a storage buffer the pipeline needs is not bound");
                return false;
            }
            BufferVersion& version = buffer->versions[buffer->current];
            markUsed(version.lastUsedFrame, frameNumber_);
            infos[i].buffer = version.buffer;
            infos[i].offset = binding.offset;
            infos[i].range = binding.size;
        }
        markStorageWrites(pipeline);
        bool sameSet = rec.lastStorageSet_ != VK_NULL_HANDLE &&
                       rec.lastStorageSetLayout_ == pipeline.storageSetLayout;
        for (std::uint32_t i = 0; sameSet && i < pipeline.storageCount; ++i)
            if (rec.lastStorageInfos_[i].buffer != infos[i].buffer ||
                    rec.lastStorageInfos_[i].offset != infos[i].offset ||
                    rec.lastStorageInfos_[i].range != infos[i].range)
                sameSet = false;

        if (!sameSet)
        {
            rec.lastStorageSet_ = allocateSet(pipeline.storageSetLayout);
            if (!rec.lastStorageSet_) return false;

            VkWriteDescriptorSet writes[PipelineDesc::kMaxStorageBuffers] = {};
            for (std::uint32_t i = 0; i < pipeline.storageCount; ++i)
            {
                writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[i].dstSet = rec.lastStorageSet_;
                writes[i].dstBinding = pipeline.storageSlots[i];
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                writes[i].pBufferInfo = &infos[i];
                rec.lastStorageInfos_[i] = infos[i];
            }
            vkUpdateDescriptorSets(device_, pipeline.storageCount, writes, 0, nullptr);
            rec.lastStorageSetLayout_ = pipeline.storageSetLayout;
        }
        vkCmdBindDescriptorSets(commands, bindPoint(pipeline), pipeline.layout, 2, 1,
                &rec.lastStorageSet_, 0, nullptr);
        return true;
    }

    VkImageView mipView(VulkanTexture& texture, std::uint32_t mip)
    {
        if (mip >= VulkanTexture::kMaxMipViews) return VK_NULL_HANDLE;
        SharedLock guard(viewMutex_, listsOpen_);
        if (texture.mipViews[mip]) return texture.mipViews[mip];

        VkImageViewCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        info.image = texture.image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        if (texture.type == TextureType::Texture2DArray)
            info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        if (texture.type == TextureType::TextureCube) info.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        if (texture.type == TextureType::TextureCubeArray)
            info.viewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
        if (texture.type == TextureType::Texture3D) info.viewType = VK_IMAGE_VIEW_TYPE_3D;
        info.format = textureFormat(texture.format);
        info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        info.subresourceRange.baseMipLevel = mip;
        info.subresourceRange.levelCount = 1;
        info.subresourceRange.layerCount = imageLayers(texture);
        VkImageViewUsageCreateInfo usage = {};
        info.pNext = viewUsage(texture, usage);
        if (vkCreateImageView(device_, &info, nullptr, &texture.mipViews[mip]) != VK_SUCCESS)
            texture.mipViews[mip] = VK_NULL_HANDLE;
        return texture.mipViews[mip];
    }

    bool bindStorageImages(const VulkanPipeline& pipeline, VkCommandBuffer commands)
    {
        VkDescriptorImageInfo infos[ComputePipelineDesc::kMaxStorageTextures] = {};
        VkWriteDescriptorSet writes[ComputePipelineDesc::kMaxStorageTextures] = {};
        for (std::uint32_t i = 0; i < pipeline.imageCount; ++i)
        {
            const ImageSlot& binding = r().imageBindings_[pipeline.imageSlots[i]];
            VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(binding.texture));
            infos[i].imageView = texture ? mipView(*texture, binding.mip) : VK_NULL_HANDLE;
            infos[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            if (!infos[i].imageView)
            {
                log("dispatch: a storage texture the pipeline needs is not bound");
                return false;
            }
        }
        const VkDescriptorSet set = allocateSet(pipeline.imageSetLayout);
        if (!set) return false;
        for (std::uint32_t i = 0; i < pipeline.imageCount; ++i)
        {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = pipeline.imageSlots[i];
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            writes[i].pImageInfo = &infos[i];
        }
        vkUpdateDescriptorSets(device_, pipeline.imageCount, writes, 0, nullptr);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.layout, 3, 1,
                &set, 0, nullptr);
        return true;
    }

    static bool listed(const ct::Vector<ComputeAccess>& list, const ComputeAccess& access)
    {
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i] == access) return true;
        return false;
    }

    // Before a dispatch: a barrier only when it touches what an earlier dispatch of the pass
    // wrote, or writes what one read, since the last barrier.
    void trackDispatch(const VulkanPipeline& pipeline, VkCommandBuffer commands, VkBuffer arguments)
    {
        Recording& rec = r();
        const std::uint32_t kMaxAccesses =
                PipelineDesc::kMaxStorageBuffers + ComputePipelineDesc::kMaxStorageTextures + 2;
        ComputeAccess accesses[kMaxAccesses];
        bool writes[kMaxAccesses];
        std::uint32_t count = 0;
        for (std::uint32_t i = 0; i < pipeline.storageCount; ++i)
        {
            const std::uint32_t slot = pipeline.storageSlots[i];
            const VulkanBuffer* buffer =
                    buffers_.get(handleCast<BufferSlot>(rec.storageBindings_[slot].handle));
            if (!buffer) continue;
            accesses[count].object = (std::uint64_t) buffer->versions[buffer->current].buffer;
            accesses[count].mip = ~0u;
            writes[count++] = !(pipeline.storageReadOnly & (1u << slot));
        }
        for (std::uint32_t i = 0; i < pipeline.imageCount; ++i)
        {
            const ImageSlot& binding = rec.imageBindings_[pipeline.imageSlots[i]];
            const VulkanTexture* texture =
                    textures_.get(handleCast<TextureSlotHandle>(binding.texture));
            if (!texture) continue;
            accesses[count].object = (std::uint64_t) texture->image;
            accesses[count].mip = binding.mip;
            writes[count++] = binding.access != StorageAccess::Read;
        }
        if (arguments)
        {
            accesses[count].object = (std::uint64_t) arguments;
            accesses[count].mip = ~0u;
            writes[count++] = false;
        }
        if (pipeline.addresses)
        {
            accesses[count].object = kAnyBuffer;
            accesses[count].mip = ~0u;
            writes[count++] = true;
        }
        bool hazard =
                listed(rec.computeWrites_, kAnyAccess) ||
                (pipeline.addresses && (!rec.computeWrites_.empty() || !rec.computeReads_.empty()));
        for (std::uint32_t i = 0; i < count && !hazard; ++i)
            hazard = listed(rec.computeWrites_, accesses[i]) ||
                     (writes[i] && listed(rec.computeReads_, accesses[i]));
        if (hazard)
        {
            VkMemoryBarrier2 barrier = {};
            barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
            barrier.srcStageMask =
                    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT;
            barrier.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
            barrier.dstStageMask = barrier.srcStageMask;
            barrier.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT |
                                    VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT;
            VkDependencyInfo info = {};
            info.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            info.memoryBarrierCount = 1;
            info.pMemoryBarriers = &barrier;
            cmdBarrier(commands, &info);
            rec.computeWrites_.clear();
            rec.computeReads_.clear();
        }
        for (std::uint32_t i = 0; i < count; ++i)
        {
            ct::Vector<ComputeAccess>& list = writes[i] ? rec.computeWrites_ : rec.computeReads_;
            if (!listed(list, accesses[i])) list.push_back(accesses[i]);
        }
    }

    // What the compute pass wrote becomes visible to every later command.
    void settleImages(VkCommandBuffer commands)
    {
        Recording& rec = r();
        if (!rec.computeWrites_.empty()) finishDispatch(commands);
        rec.computeWrites_.clear();
        rec.computeReads_.clear();
        for (size_t i = 0; i < rec.generalImages_.size(); ++i)
            restoreImage(commands, rec.generalImages_[i]);
        rec.generalImages_.clear();
    }

    void restoreImage(VkCommandBuffer commands, const ImageSlot& entry)
    {
        const VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(entry.texture));
        if (!texture) return;
        imageBarrier(commands, texture->image, VK_IMAGE_ASPECT_COLOR_BIT, entry.mip, 1, 0,
                barrierLayers(*texture), VK_IMAGE_LAYOUT_GENERAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    void prepareStorageImages(const VulkanPipeline& pipeline, VkCommandBuffer commands)
    {
        Recording& rec = r();
        for (std::uint32_t i = 0; i < pipeline.textureCount && !rec.generalImages_.empty(); ++i)
        {
            const TextureHandle sampled = rec.textureBindings_[pipeline.textureSlots[i]].texture;
            for (size_t j = rec.generalImages_.size(); j-- > 0;)
            {
                if (rec.generalImages_[j].texture != sampled) continue;
                restoreImage(commands, rec.generalImages_[j]);
                rec.generalImages_[j] = rec.generalImages_.back();
                rec.generalImages_.pop_back();
            }
        }
        for (std::uint32_t i = 0; i < pipeline.imageCount; ++i)
        {
            const ImageSlot& binding = rec.imageBindings_[pipeline.imageSlots[i]];
            const VulkanTexture* texture =
                    textures_.get(handleCast<TextureSlotHandle>(binding.texture));
            if (!texture) continue;
            bool general = false;
            for (size_t j = 0; j < rec.generalImages_.size() && !general; ++j)
                general = rec.generalImages_[j].texture == binding.texture &&
                          rec.generalImages_[j].mip == binding.mip;
            if (general) continue;
            takeMemory(*texture, commands);
            imageBarrier(commands, texture->image, VK_IMAGE_ASPECT_COLOR_BIT, binding.mip, 1, 0,
                    barrierLayers(*texture), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_GENERAL);
            rec.generalImages_.push_back(binding);
        }
    }

    const VulkanPipeline* prepareDispatch(VkCommandBuffer commands)
    {
        Recording& rec = r();
        const VulkanPipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(rec.pipeline_));
        if (!rec.computeActive_ || !pipeline || !pipeline->compute)
        {
            log("dispatch: no active compute pass or no compute pipeline bound in this pass");
            return nullptr;
        }
        if (rec.boundPipeline_ != pipeline->pipeline)
        {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->pipeline);
            rec.boundPipeline_ = pipeline->pipeline;
            if (rec.boundLayout_ != pipeline->layout)
            {
                rec.boundLayout_ = pipeline->layout;
                rec.uniformDirty_ = true;
                rec.textureDirty_ = true;
                rec.storageDirty_ = true;
                rec.imageDirty_ = true;
                rec.bindlessDirty_ = true;
                rec.accelerationDirty_ = true;
            }
            if (!rec.storageDirty_) markStorageWrites(*pipeline);
        }
        if (rec.uniformDirty_ && pipeline->uniformCount > 0)
        {
            if (!bindUniforms(*pipeline, commands)) return nullptr;
            rec.uniformDirty_ = false;
        }
        if (rec.textureDirty_ && pipeline->textureCount > 0)
        {
            if (!bindTextures(*pipeline, commands)) return nullptr;
            rec.textureDirty_ = false;
        }
        if (rec.bindlessDirty_ && pipeline->bindless)
        {
            vkCmdBindDescriptorSets(commands, bindPoint(*pipeline), pipeline->layout, kBindlessSet,
                    1, &bindlessSet_, 0, nullptr);
            rec.bindlessDirty_ = false;
        }
        if (rec.accelerationDirty_ && pipeline->accelerationSlots)
        {
            if (!bindAccelerations(*pipeline, commands)) return nullptr;
            rec.accelerationDirty_ = false;
        }
        if (rec.storageDirty_ && pipeline->storageCount > 0)
        {
            if (!bindStorageBuffers(*pipeline, commands)) return nullptr;
            rec.storageDirty_ = false;
        }
        if (rec.imageDirty_ && pipeline->imageCount > 0)
        {
            if (!bindStorageImages(*pipeline, commands)) return nullptr;
            rec.imageDirty_ = false;
        }
        prepareStorageImages(*pipeline, commands);
        if (pipeline->writesAddresses) markAddressWrites();
        pushConstants(*pipeline, commands);
        return pipeline;
    }

    void finishDispatch(VkCommandBuffer commands)
    {
        VkMemoryBarrier2 barrier = {};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        VkDependencyInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        info.memoryBarrierCount = 1;
        info.pMemoryBarriers = &barrier;
        cmdBarrier(commands, &info);
    }

    VulkanBuffer* indirectBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride, std::uint32_t commandSize)
    {
        VulkanBuffer* arguments = buffers_.get(handleCast<BufferSlot>(handle));
        const bool usable = arguments && (arguments->usage == BufferUsage::Indirect ||
                                                 arguments->usage == BufferUsage::Storage);
        if (!validIndirect(usable, usable ? arguments->size : 0, offset, drawCount, stride,
                    commandSize))
        {
            log("drawIndirect: indirect draws not supported, or invalid buffer, offset, count or "
                "stride");
            return nullptr;
        }
        return arguments;
    }

    static VkAttachmentLoadOp toLoadOp(LoadOp op)
    {
        switch (op)
        {
            case LoadOp::Load:
                return VK_ATTACHMENT_LOAD_OP_LOAD;
            case LoadOp::Clear:
                return VK_ATTACHMENT_LOAD_OP_CLEAR;
            case LoadOp::DontCare:
                return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        }
        return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }

    static VKAPI_ATTR VkBool32 VKAPI_CALL debugMessage(
            VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
            const VkDebugUtilsMessengerCallbackDataEXT* data, void* user)
    {
        const bool error = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
        char text[1200];
        snprintf(text, sizeof(text), "Vulkan %s: %s", error ? "error" : "warning", data->pMessage);
        static_cast<const VulkanDriver*>(user)->log(text);
        return VK_FALSE;
    }

    void destroyMessenger(VkInstance instance, VkDebugUtilsMessengerEXT messenger)
    {
        const PFN_vkDestroyDebugUtilsMessengerEXT destroy =
                reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                        vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroy) destroy(instance, messenger, nullptr);
    }

    bool hasInstanceExtension(const char* layer, const char* name)
    {
        std::uint32_t count = 0;
        vkEnumerateInstanceExtensionProperties(layer, &count, nullptr);
        ct::Vector<VkExtensionProperties> found;
        found.resize(count);
        vkEnumerateInstanceExtensionProperties(layer, &count, found.data());
        for (std::uint32_t i = 0; i < count; ++i)
            if (strcmp(found[i].extensionName, name) == 0) return true;
        return false;
    }

    bool createInstance(bool debug)
    {
        std::uint32_t version = VK_API_VERSION_1_0;
        vkEnumerateInstanceVersion(&version);
        if (version < VK_API_VERSION_1_3)
        {
            log("Vulkan: the loader is older than 1.3");
            return false;
        }

        std::uint32_t platformCount = 0;
        const char* const* platformExtensions =
                platform_.instanceExtensions(platform_.user, &platformCount);
        ct::Vector<const char*> extensions;
        bool surface = false;
        for (std::uint32_t i = 0; i < platformCount; ++i)
        {
            extensions.push_back(platformExtensions[i]);
            if (strcmp(platformExtensions[i], VK_KHR_SURFACE_EXTENSION_NAME) == 0) surface = true;
        }

        bool validation = false;
        bool utils = hasInstanceExtension(nullptr, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        if (debug)
        {
            std::uint32_t layerCount = 0;
            vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
            ct::Vector<VkLayerProperties> layers;
            layers.resize(layerCount);
            vkEnumerateInstanceLayerProperties(&layerCount, layers.data());
            for (std::uint32_t i = 0; i < layerCount; ++i)
                if (strcmp(layers[i].layerName, kValidationLayer) == 0) validation = true;
            utils = utils || (validation && hasInstanceExtension(kValidationLayer,
                                                    VK_EXT_DEBUG_UTILS_EXTENSION_NAME));
        }
        if (utils) extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        debugUtils_ = utils;
        if (surface && hasInstanceExtension(nullptr, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME))
            extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);

        VkApplicationInfo application = {};
        application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        application.pEngineName = "prisma";
        application.apiVersion = VK_API_VERSION_1_3;

        VkInstanceCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        info.pApplicationInfo = &application;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        if (validation)
        {
            info.enabledLayerCount = 1;
            info.ppEnabledLayerNames = &kValidationLayer;
        }
        if (vkCreateInstance(&info, nullptr, &instance_) != VK_SUCCESS)
        {
            log("Vulkan: could not create the instance");
            return false;
        }
        if (!loadInstance(instance_, platform_.createSurface != nullptr))
        {
            log("Vulkan: the loader lacks functions of the instance");
            const PFN_vkDestroyInstance destroy = reinterpret_cast<PFN_vkDestroyInstance>(
                    vkGetInstanceProcAddr(instance_, "vkDestroyInstance"));
            if (destroy) destroy(instance_, nullptr);
            instance_ = VK_NULL_HANDLE;
            return false;
        }

        if (utils)
        {
            beginLabel_ = reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(
                    vkGetInstanceProcAddr(instance_, "vkCmdBeginDebugUtilsLabelEXT"));
            endLabel_ = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(
                    vkGetInstanceProcAddr(instance_, "vkCmdEndDebugUtilsLabelEXT"));
            if (!beginLabel_ || !endLabel_) beginLabel_ = nullptr;
        }
        if (utils && debug)
        {
            VkDebugUtilsMessengerCreateInfoEXT messenger = {};
            messenger.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            messenger.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                        VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                    VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                    VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            messenger.pfnUserCallback = &VulkanDriver::debugMessage;
            messenger.pUserData = this;
            const PFN_vkCreateDebugUtilsMessengerEXT create =
                    reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
            if (create && create(instance_, &messenger, nullptr, &messenger_) == VK_SUCCESS)
                caps_.debugOutput = validation;
        }
        return true;
    }

    bool pickPhysicalDevice()
    {
        std::uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance_, &count, nullptr);
        ct::Vector<VkPhysicalDevice> devices;
        devices.resize(count);
        vkEnumeratePhysicalDevices(instance_, &count, devices.data());

        int bestScore = -1;
        VkPhysicalDeviceProperties skippedDevice = {};
        for (std::uint32_t d = 0; d < count; ++d)
        {
            VkPhysicalDeviceProperties properties;
            vkGetPhysicalDeviceProperties(devices[d], &properties);
            if (properties.apiVersion < VK_API_VERSION_1_3) continue;

            VkPhysicalDeviceVulkan13Features features13 = {};
            features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
            VkPhysicalDeviceVulkan12Features features12 = {};
            features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
            features13.pNext = &features12;
            VkPhysicalDeviceFeatures2 features = {};
            features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            features.pNext = &features13;
            vkGetPhysicalDeviceFeatures2(devices[d], &features);
            if (!features13.dynamicRendering || !features13.synchronization2) continue;

            std::uint32_t familyCount = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &familyCount, nullptr);
            ct::Vector<VkQueueFamilyProperties> families;
            families.resize(familyCount);
            vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &familyCount, families.data());

            std::uint32_t family = familyCount;
            for (std::uint32_t f = 0; f < familyCount && family == familyCount; ++f)
            {
                VkBool32 presents = offscreen_ ? VK_TRUE : VK_FALSE;
                if (!offscreen_)
                    vkGetPhysicalDeviceSurfaceSupportKHR(devices[d], f, window_->surface,
                            &presents);
                if ((families[f].queueFlags & VK_QUEUE_GRAPHICS_BIT) && presents) family = f;
            }
            const bool cpu = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
            if (family == familyCount)
            {
                if (!cpu) skippedDevice = properties;
                continue;
            }

            int score = cpu ? 0 : 1;
            if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 3;
            if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 2;
            if (score > bestScore)
            {
                bestScore = score;
                physicalDevice_ = devices[d];
                queueFamily_ = family;
                pickQueues(families, family);
                caps_.memoryBudget =
                        hasDeviceExtension(devices[d], VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
                timestampMask_ = families[family].timestampValidBits >= 64
                                         ? ~0ull
                                         : (1ull << families[family].timestampValidBits) - 1;
                caps_.softwareDevice = cpu;
                snprintf(caps_.deviceName, sizeof(caps_.deviceName), "%s", properties.deviceName);
                snprintf(caps_.deviceVendor, sizeof(caps_.deviceVendor), "%s",
                        vendorName(properties.vendorID));
                caps_.versionMajor = VK_API_VERSION_MAJOR(properties.apiVersion);
                caps_.versionMinor = VK_API_VERSION_MINOR(properties.apiVersion);
                caps_.maxTextureSize = properties.limits.maxImageDimension2D;
                caps_.maxCubeTextureSize = properties.limits.maxImageDimensionCube;
                caps_.max3DTextureSize = properties.limits.maxImageDimension3D;
                caps_.maxArrayLayers = properties.limits.maxImageArrayLayers;
                caps_.maxTextureBindings = kMaxTextureSlots;
                caps_.maxStageTextures = properties.limits.maxPerStageDescriptorSamplers;
                if (properties.limits.maxPerStageDescriptorSampledImages < caps_.maxStageTextures)
                    caps_.maxStageTextures = properties.limits.maxPerStageDescriptorSampledImages;
                if (caps_.maxStageTextures > kMaxTextureSlots)
                    caps_.maxStageTextures = kMaxTextureSlots;
                caps_.maxUniformBindings = kMaxUniformSlots;
                caps_.maxStageUniformBlocks = properties.limits.maxPerStageDescriptorUniformBuffers;
                if (properties.limits.maxDescriptorSetUniformBuffersDynamic <
                        caps_.maxStageUniformBlocks)
                    caps_.maxStageUniformBlocks =
                            properties.limits.maxDescriptorSetUniformBuffersDynamic;
                if (caps_.maxStageUniformBlocks > PipelineDesc::kMaxUniformBlocks)
                    caps_.maxStageUniformBlocks = PipelineDesc::kMaxUniformBlocks;
                caps_.maxUniformBlockSize = properties.limits.maxUniformBufferRange;
                caps_.maxVertexStride = properties.limits.maxVertexInputBindingStride;
                caps_.maxColorTargets = properties.limits.maxColorAttachments;
                const VkSampleCountFlags counts = properties.limits.framebufferColorSampleCounts &
                                                  properties.limits.framebufferDepthSampleCounts &
                                                  properties.limits.framebufferStencilSampleCounts;
                caps_.maxSamples = (counts & VK_SAMPLE_COUNT_8_BIT)   ? 8
                                   : (counts & VK_SAMPLE_COUNT_4_BIT) ? 4
                                   : (counts & VK_SAMPLE_COUNT_2_BIT) ? 2
                                                                      : 1;
                caps_.wireframe = features.features.fillModeNonSolid;
                caps_.depthClamp = features.features.depthClamp;
                caps_.depthBiasClamp = features.features.depthBiasClamp;
                caps_.sampleShading = features.features.sampleRateShading;
                caps_.dualSourceBlend = features.features.dualSrcBlend &&
                                        properties.limits.maxFragmentDualSrcAttachments >= 1;
                caps_.textureBC = features.features.textureCompressionBC;
                caps_.textureETC2 = features.features.textureCompressionETC2;
                caps_.textureASTC = features.features.textureCompressionASTC_LDR;
                caps_.cubeArrays = features.features.imageCubeArray;
                caps_.sampledMultisample = true;
                VkFormatProperties floatProperties = {};
                vkGetPhysicalDeviceFormatProperties(devices[d], VK_FORMAT_R32G32B32A32_SFLOAT,
                        &floatProperties);
                caps_.floatLinearFiltering =
                        (floatProperties.optimalTilingFeatures &
                                VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
                caps_.geometryShaders = features.features.geometryShader;
                caps_.independentBlend = features.features.independentBlend;
                fragmentStores_ = features.features.fragmentStoresAndAtomics;
                vertexStores_ = features.features.vertexPipelineStoresAndAtomics;
                caps_.tessellation = features.features.tessellationShader;
                caps_.maxPatchControlPoints = properties.limits.maxTessellationPatchSize;
                multiDrawIndirect_ = features.features.multiDrawIndirect;
                caps_.storageBufferOffsetAlignment = static_cast<std::uint32_t>(
                        properties.limits.minStorageBufferOffsetAlignment);
                caps_.maxComputeStorageBuffers =
                        properties.limits.maxPerStageDescriptorStorageBuffers <
                                        ComputePipelineDesc::kMaxStorageBuffers
                                ? properties.limits.maxPerStageDescriptorStorageBuffers
                                : ComputePipelineDesc::kMaxStorageBuffers;
                caps_.maxComputeStorageTextures =
                        properties.limits.maxPerStageDescriptorStorageImages <
                                        ComputePipelineDesc::kMaxStorageTextures
                                ? properties.limits.maxPerStageDescriptorStorageImages
                                : ComputePipelineDesc::kMaxStorageTextures;
                caps_.maxComputeInvocations = properties.limits.maxComputeWorkGroupInvocations;
                caps_.maxComputeOutputResources =
                        properties.limits.maxPerStageDescriptorStorageBuffers +
                        properties.limits.maxPerStageDescriptorStorageImages;
                caps_.compressedTextureCopy = true;
                caps_.occlusionQueries = features12.hostQueryReset;
                caps_.sampleQueries =
                        caps_.occlusionQueries && features.features.occlusionQueryPrecise;
                caps_.timerQueries =
                        features12.hostQueryReset && properties.limits.timestampComputeAndGraphics;
                timestampPeriod_ = properties.limits.timestampPeriod;
                caps_.maxAnisotropy = features.features.samplerAnisotropy
                                              ? properties.limits.maxSamplerAnisotropy
                                              : 1.0f;
                caps_.uniformBufferOffsetAlignment = static_cast<std::uint32_t>(
                        properties.limits.minUniformBufferOffsetAlignment);
                pickBindless(devices[d], properties, features12);
                pickMesh(devices[d]);
                caps_.bufferAddress = features12.bufferDeviceAddress;
                caps_.indirectCount = features12.drawIndirectCount;
                pickRay(devices[d]);
            }
        }
        if (bestScore < 0)
        {
            log("Vulkan: no device with Vulkan 1.3, dynamic rendering and presentation");
            return false;
        }
        if (caps_.softwareDevice && skippedDevice.apiVersion != 0)
        {
            char text[640];
            snprintf(text, sizeof(text),
                    "Vulkan: %s cannot present to this window, drawing on the CPU with %s",
                    skippedDevice.deviceName, caps_.deviceName);
            log(text);
        }
        caps_.windowFragCoordFromTop = true;
        caps_.compute = true;
        caps_.textureViews = true;
        caps_.indirectDraw = true;
        caps_.baseVertex = true;
        caps_.baseInstance = true;
#ifndef __ANDROID__
        caps_.multipleWindows = !offscreen_;
#endif
        caps_.storageBuffersInGraphics = true;
        caps_.storageWritesInGraphics = fragmentStores_;
        caps_.storageWritesInVertexStages = vertexStores_;
        caps_.floatColorTargets = true;
        caps_.halfFloatColorTargets = true;
        return true;
    }

    void pickBindless(VkPhysicalDevice device, const VkPhysicalDeviceProperties& properties,
            const VkPhysicalDeviceVulkan12Features& features)
    {
        VkPhysicalDeviceVulkan12Properties properties12 = {};
        properties12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
        VkPhysicalDeviceProperties2 properties2 = {};
        properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties2.pNext = &properties12;
        vkGetPhysicalDeviceProperties2(device, &properties2);
        const std::uint32_t reserved = kMaxTextureSlots;
        std::uint32_t textures = properties12.maxDescriptorSetUpdateAfterBindSampledImages / 2;
        if (properties12.maxPerStageDescriptorUpdateAfterBindSampledImages < textures)
            textures = properties12.maxPerStageDescriptorUpdateAfterBindSampledImages;
        if (textures > kBindlessTextureCapacity) textures = kBindlessTextureCapacity;
        textures = textures > reserved ? textures - reserved : 0;
        std::uint32_t samplers = properties12.maxDescriptorSetUpdateAfterBindSamplers;
        if (properties12.maxPerStageDescriptorUpdateAfterBindSamplers < samplers)
            samplers = properties12.maxPerStageDescriptorUpdateAfterBindSamplers;
        if (samplers > kBindlessSamplerCapacity) samplers = kBindlessSamplerCapacity;
        samplers = samplers > reserved ? samplers - reserved : 0;
        caps_.bindless = properties.limits.maxBoundDescriptorSets > kBindlessSet &&
                         features.runtimeDescriptorArray &&
                         features.descriptorBindingPartiallyBound &&
                         features.descriptorBindingSampledImageUpdateAfterBind &&
                         features.descriptorBindingUpdateUnusedWhilePending &&
                         features.shaderSampledImageArrayNonUniformIndexing && textures >= 2 &&
                         samplers >= 2;
        caps_.maxBindlessTextures = caps_.bindless ? textures : 0;
        caps_.maxBindlessSamplers = caps_.bindless ? samplers : 0;
    }

    void pickRay(VkPhysicalDevice device)
    {
        caps_.rayQuery = false;
        if (!caps_.bufferAddress ||
                !hasDeviceExtension(device, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) ||
                !hasDeviceExtension(device, VK_KHR_RAY_QUERY_EXTENSION_NAME) ||
                !hasDeviceExtension(device, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME))
            return;
        VkPhysicalDeviceRayQueryFeaturesKHR query = {};
        query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
        VkPhysicalDeviceAccelerationStructureFeaturesKHR structures = {};
        structures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
        structures.pNext = &query;
        VkPhysicalDeviceFeatures2 features = {};
        features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features.pNext = &structures;
        vkGetPhysicalDeviceFeatures2(device, &features);
        VkPhysicalDeviceAccelerationStructurePropertiesKHR limits = {};
        limits.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
        VkPhysicalDeviceProperties2 properties = {};
        properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties.pNext = &limits;
        vkGetPhysicalDeviceProperties2(device, &properties);
        caps_.rayQuery = structures.accelerationStructure && query.rayQuery;
        scratchAlignment_ = limits.minAccelerationStructureScratchOffsetAlignment
                                    ? limits.minAccelerationStructureScratchOffsetAlignment
                                    : 1;
    }

    void pickMesh(VkPhysicalDevice device)
    {
        caps_.meshShaders = false;
        caps_.maxMeshGroups = 0;
        if (!hasDeviceExtension(device, VK_EXT_MESH_SHADER_EXTENSION_NAME)) return;
        VkPhysicalDeviceMeshShaderFeaturesEXT mesh = {};
        mesh.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
        VkPhysicalDeviceFeatures2 features = {};
        features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features.pNext = &mesh;
        vkGetPhysicalDeviceFeatures2(device, &features);
        VkPhysicalDeviceMeshShaderPropertiesEXT limits = {};
        limits.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT;
        VkPhysicalDeviceProperties2 properties = {};
        properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties.pNext = &limits;
        vkGetPhysicalDeviceProperties2(device, &properties);
        caps_.meshShaders = mesh.meshShader && mesh.taskShader;
        if (!caps_.meshShaders) return;
        std::uint32_t groups = ~0u;
        for (int i = 0; i < 3; ++i)
        {
            if (limits.maxTaskWorkGroupCount[i] < groups) groups = limits.maxTaskWorkGroupCount[i];
            if (limits.maxMeshWorkGroupCount[i] < groups) groups = limits.maxMeshWorkGroupCount[i];
        }
        caps_.maxMeshGroups = groups;
        meshGroupTotal_ = limits.maxTaskWorkGroupTotalCount < limits.maxMeshWorkGroupTotalCount
                                  ? limits.maxTaskWorkGroupTotalCount
                                  : limits.maxMeshWorkGroupTotalCount;
    }

    bool hasDeviceExtension(VkPhysicalDevice device, const char* name)
    {
        std::uint32_t count = 0;
        vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
        ct::Vector<VkExtensionProperties> extensions;
        extensions.resize(count);
        vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
        for (const VkExtensionProperties& extension: extensions)
            if (strcmp(extension.extensionName, name) == 0) return true;
        return false;
    }

    // A compute family without graphics and a transfer family with neither, when the device
    // has them; otherwise those lists run on the graphics queue.
    void pickQueues(const ct::Vector<VkQueueFamilyProperties>& families, std::uint32_t graphics)
    {
        families_[0] = families_[1] = families_[2] = graphics;
        for (std::uint32_t f = 0; asyncQueues_ && f < families.size(); ++f)
        {
            const VkQueueFlags flags = families[f].queueFlags;
            const VkExtent3D grain = families[f].minImageTransferGranularity;
            if (flags & VK_QUEUE_GRAPHICS_BIT) continue;
            if ((flags & VK_QUEUE_COMPUTE_BIT) && families_[1] == graphics) families_[1] = f;
            if (!(flags & VK_QUEUE_COMPUTE_BIT) && (flags & VK_QUEUE_TRANSFER_BIT) &&
                    families_[2] == graphics && grain.width == 1 && grain.height == 1 &&
                    grain.depth == 1)
                families_[2] = f;
        }
        caps_.asyncCompute = families_[1] != graphics;
        caps_.asyncTransfer = families_[2] != graphics;
    }

    bool createDevice()
    {
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queues[3] = {};
        std::uint32_t queueCount = 0;
        for (std::uint32_t q = 0; q < 3; ++q)
        {
            if (q > 0 && families_[q] == families_[0]) continue;
            VkDeviceQueueCreateInfo& queue = queues[queueCount++];
            queue.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            queue.queueFamilyIndex = families_[q];
            queue.queueCount = 1;
            queue.pQueuePriorities = &priority;
        }

        VkPhysicalDeviceVulkan13Features features13 = {};
        features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        features13.dynamicRendering = VK_TRUE;
        VkPhysicalDeviceVulkan12Features features12 = {};
        features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        features12.hostQueryReset = caps_.occlusionQueries;
        features12.bufferDeviceAddress = caps_.bufferAddress;
        features12.drawIndirectCount = caps_.indirectCount;
        features12.timelineSemaphore = VK_TRUE;
        if (caps_.bindless)
        {
            features12.runtimeDescriptorArray = VK_TRUE;
            features12.descriptorBindingPartiallyBound = VK_TRUE;
            features12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
            features12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
            features12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        }
        features13.pNext = &features12;
        features13.synchronization2 = VK_TRUE;
        VkPhysicalDeviceMeshShaderFeaturesEXT meshFeatures = {};
        meshFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
        meshFeatures.meshShader = VK_TRUE;
        meshFeatures.taskShader = VK_TRUE;
        if (caps_.meshShaders) features12.pNext = &meshFeatures;
        VkPhysicalDeviceRayQueryFeaturesKHR rayFeatures = {};
        rayFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
        rayFeatures.rayQuery = VK_TRUE;
        VkPhysicalDeviceAccelerationStructureFeaturesKHR structureFeatures = {};
        structureFeatures.sType =
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
        structureFeatures.accelerationStructure = VK_TRUE;
        structureFeatures.pNext = &rayFeatures;
        if (caps_.rayQuery)
        {
            rayFeatures.pNext = features12.pNext;
            features12.pNext = &structureFeatures;
        }

        VkPhysicalDeviceFeatures enabled = {};
        enabled.occlusionQueryPrecise = caps_.sampleQueries;
        enabled.samplerAnisotropy = caps_.maxAnisotropy > 1.0f;
        enabled.fillModeNonSolid = caps_.wireframe;
        enabled.depthClamp = caps_.depthClamp;
        enabled.depthBiasClamp = caps_.depthBiasClamp;
        enabled.sampleRateShading = caps_.sampleShading;
        enabled.dualSrcBlend = caps_.dualSourceBlend;
        enabled.textureCompressionBC = caps_.textureBC;
        enabled.textureCompressionETC2 = caps_.textureETC2;
        enabled.textureCompressionASTC_LDR = caps_.textureASTC;
        enabled.imageCubeArray = caps_.cubeArrays;
        enabled.geometryShader = caps_.geometryShaders;
        enabled.tessellationShader = caps_.tessellation;
        enabled.multiDrawIndirect = multiDrawIndirect_;
        enabled.independentBlend = caps_.independentBlend;
        enabled.fragmentStoresAndAtomics = fragmentStores_;
        enabled.vertexPipelineStoresAndAtomics = vertexStores_;

        const char* extensions[6];
        std::uint32_t extensionCount = 0;
        if (!offscreen_) extensions[extensionCount++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        if (caps_.memoryBudget) extensions[extensionCount++] = VK_EXT_MEMORY_BUDGET_EXTENSION_NAME;
        if (caps_.meshShaders) extensions[extensionCount++] = VK_EXT_MESH_SHADER_EXTENSION_NAME;
        if (caps_.rayQuery)
        {
            extensions[extensionCount++] = VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME;
            extensions[extensionCount++] = VK_KHR_RAY_QUERY_EXTENSION_NAME;
            extensions[extensionCount++] = VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME;
        }
        VkDeviceCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        info.pNext = &features13;
        info.pEnabledFeatures = &enabled;
        info.queueCreateInfoCount = queueCount;
        info.pQueueCreateInfos = queues;
        info.enabledExtensionCount = extensionCount;
        info.ppEnabledExtensionNames = extensionCount ? extensions : nullptr;
        if (vkCreateDevice(physicalDevice_, &info, nullptr, &device_) != VK_SUCCESS)
        {
            log("Vulkan: could not create the device");
            return false;
        }
        if (!loadDevice(device_, !offscreen_))
        {
            log("Vulkan: the driver lacks functions of the device");
            const PFN_vkDestroyDevice destroy = reinterpret_cast<PFN_vkDestroyDevice>(
                    vkGetDeviceProcAddr(device_, "vkDestroyDevice"));
            if (destroy) destroy(device_, nullptr);
            device_ = VK_NULL_HANDLE;
            return false;
        }
        vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);
        VkSemaphoreTypeCreateInfo type = {};
        type.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo timeline = {};
        timeline.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        timeline.pNext = &type;
        for (std::uint32_t q = 0; q < 3; ++q)
        {
            if (q > 0 && families_[q] == families_[0]) continue;
            vkGetDeviceQueue(device_, families_[q], 0, &queues_[q]);
            if (vkCreateSemaphore(device_, &timeline, nullptr, &timelines_[q]) != VK_SUCCESS)
                return false;
        }
        caps_.commandLists = true;
        caps_.memoryAliasing = true;
        main_.owner = this;
        main_.implicit = true;
        main_.pools = &descriptorPools_[0];
        memory_.init(*this, physicalDevice_, device_, caps_.bufferAddress);
        VkPhysicalDeviceMemoryProperties memory = {};
        vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memory);
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i)
            if (memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)
                caps_.memorylessTargets = true;
        VkFormatProperties depthProperties;
        vkGetPhysicalDeviceFormatProperties(physicalDevice_, VK_FORMAT_D24_UNORM_S8_UINT,
                &depthProperties);
        depthStencilFormat_ = (depthProperties.optimalTilingFeatures &
                                      VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
                                      ? VK_FORMAT_D24_UNORM_S8_UINT
                                      : VK_FORMAT_D32_SFLOAT_S8_UINT;
        depthFormat_ = depthStencilFormat_;
        if (debugUtils_)
            setObjectName_ = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
                    vkGetDeviceProcAddr(device_, "vkSetDebugUtilsObjectNameEXT"));
        if (caps_.meshShaders)
        {
            drawMeshTasks_ = reinterpret_cast<PFN_vkCmdDrawMeshTasksEXT>(
                    vkGetDeviceProcAddr(device_, "vkCmdDrawMeshTasksEXT"));
            drawMeshTasksIndirect_ = reinterpret_cast<PFN_vkCmdDrawMeshTasksIndirectEXT>(
                    vkGetDeviceProcAddr(device_, "vkCmdDrawMeshTasksIndirectEXT"));
            caps_.meshShaders = drawMeshTasks_ && drawMeshTasksIndirect_;
        }
        if (caps_.rayQuery)
        {
            createAccel_ = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(
                    vkGetDeviceProcAddr(device_, "vkCreateAccelerationStructureKHR"));
            destroyAccel_ = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(
                    vkGetDeviceProcAddr(device_, "vkDestroyAccelerationStructureKHR"));
            accelSizes_ = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(
                    vkGetDeviceProcAddr(device_, "vkGetAccelerationStructureBuildSizesKHR"));
            buildAccel_ = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(
                    vkGetDeviceProcAddr(device_, "vkCmdBuildAccelerationStructuresKHR"));
            accelAddress_ = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(
                    vkGetDeviceProcAddr(device_, "vkGetAccelerationStructureDeviceAddressKHR"));
            caps_.rayQuery = createAccel_ && destroyAccel_ && accelSizes_ && buildAccel_ &&
                             accelAddress_ && createRayLayouts();
        }
        return true;
    }

    bool createFrames()
    {
        VkCommandPoolCreateInfo pool = {};
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = queueFamily_;
        if (vkCreateCommandPool(device_, &pool, nullptr, &commandPool_) != VK_SUCCESS) return false;

        VkCommandBuffer commands[kFramesInFlight];
        VkCommandBufferAllocateInfo allocate = {};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = commandPool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = kFramesInFlight;
        if (vkAllocateCommandBuffers(device_, &allocate, commands) != VK_SUCCESS) return false;

        VkSemaphoreCreateInfo semaphore = {};
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkFenceCreateInfo fence = {};
        fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        for (std::uint32_t i = 0; i < kFramesInFlight; ++i)
        {
            frames_[i].mainBuffers.push_back(commands[i]);
            if (vkCreateSemaphore(device_, &semaphore, nullptr, &frames_[i].imageAvailable) !=
                            VK_SUCCESS ||
                    vkCreateFence(device_, &fence, nullptr, &frames_[i].inFlight) != VK_SUCCESS)
                return false;
        }
        return true;
    }

    bool createQueryPools()
    {
        VkQueryPoolCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        info.queryCount = kPoolQueries;
        if (caps_.occlusionQueries)
        {
            info.queryType = VK_QUERY_TYPE_OCCLUSION;
            if (vkCreateQueryPool(device_, &info, nullptr, &occlusionPool_) != VK_SUCCESS)
                return false;
        }
        if (caps_.timerQueries)
        {
            info.queryType = VK_QUERY_TYPE_TIMESTAMP;
            if (vkCreateQueryPool(device_, &info, nullptr, &timePool_) != VK_SUCCESS) return false;
        }
        return true;
    }

    bool createDescriptorPool(VkDescriptorPool* pool)
    {
        const VkDescriptorPoolSize sizes[5] = {
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kFramePoolSets * 2 },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramePoolSets * 2 },
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kFramePoolSets },
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kFramePoolSets / 2 },
            { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, kFramePoolSets / 2 },
        };
        VkDescriptorPoolCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        info.maxSets = kFramePoolSets;
        info.poolSizeCount = caps_.rayQuery ? 5 : 4;
        info.pPoolSizes = sizes;
        if (vkCreateDescriptorPool(device_, &info, nullptr, pool) == VK_SUCCESS) return true;
        *pool = VK_NULL_HANDLE;
        return false;
    }

    bool createBindlessSet()
    {
        if (!caps_.bindless) return true;
        const VkDescriptorPoolSize sizes[2] = {
            { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, caps_.maxBindlessTextures },
            { VK_DESCRIPTOR_TYPE_SAMPLER, caps_.maxBindlessSamplers }
        };
        VkDescriptorPoolCreateInfo pool = {};
        pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
        pool.maxSets = 1;
        pool.poolSizeCount = 2;
        pool.pPoolSizes = sizes;
        if (vkCreateDescriptorPool(device_, &pool, nullptr, &bindlessPool_) != VK_SUCCESS)
            return false;

        VkDescriptorSetLayoutBinding bindings[2] = {};
        bindings[0].binding = 0;
        bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        bindings[0].descriptorCount = caps_.maxBindlessTextures;
        bindings[0].stageFlags = VK_SHADER_STAGE_ALL;
        bindings[1].binding = 1;
        bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        bindings[1].descriptorCount = caps_.maxBindlessSamplers;
        bindings[1].stageFlags = VK_SHADER_STAGE_ALL;
        const VkDescriptorBindingFlags flags[2] = { kBindlessFlags, kBindlessFlags };
        VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlags = {};
        bindingFlags.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
        bindingFlags.bindingCount = 2;
        bindingFlags.pBindingFlags = flags;
        VkDescriptorSetLayoutCreateInfo layout = {};
        layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layout.pNext = &bindingFlags;
        layout.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
        layout.bindingCount = 2;
        layout.pBindings = bindings;
        if (vkCreateDescriptorSetLayout(device_, &layout, nullptr, &bindlessLayout_) != VK_SUCCESS)
            return false;

        VkDescriptorSetAllocateInfo allocate = {};
        allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocate.descriptorPool = bindlessPool_;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &bindlessLayout_;
        if (vkAllocateDescriptorSets(device_, &allocate, &bindlessSet_) != VK_SUCCESS) return false;

        freeBindlessTextures_.reserve(caps_.maxBindlessTextures);
        for (std::uint32_t i = caps_.maxBindlessTextures; i > 0; --i)
            freeBindlessTextures_.push_back(i - 1);
        freeBindlessSamplers_.reserve(caps_.maxBindlessSamplers);
        for (std::uint32_t i = caps_.maxBindlessSamplers; i > 0; --i)
            freeBindlessSamplers_.push_back(i - 1);

        const std::uint32_t black = 0;
        TextureDesc texture;
        texture.width = 1;
        texture.height = 1;
        texture.data = &black;
        texture.debugName = "bindless null texture";
        SamplerDesc sampler;
        sampler.debugName = "bindless null sampler";
        return createTexture(texture).valid() && createSampler(sampler).valid();
    }

    std::uint32_t addBindless(VkImageView view)
    {
        if (!caps_.bindless || freeBindlessTextures_.empty()) return 0;
        const std::uint32_t index = freeBindlessTextures_.back();
        freeBindlessTextures_.pop_back();
        VkDescriptorImageInfo image = {};
        image.imageView = view;
        image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writeBindless(0, index, &image);
        return index;
    }

    std::uint32_t addBindless(VkSampler sampler)
    {
        if (!caps_.bindless || freeBindlessSamplers_.empty()) return 0;
        const std::uint32_t index = freeBindlessSamplers_.back();
        freeBindlessSamplers_.pop_back();
        VkDescriptorImageInfo image = {};
        image.sampler = sampler;
        writeBindless(1, index, &image);
        return index;
    }

    void writeBindless(std::uint32_t binding, std::uint32_t index,
            const VkDescriptorImageInfo* image)
    {
        VkWriteDescriptorSet write = {};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = bindlessSet_;
        write.dstBinding = binding;
        write.dstArrayElement = index;
        write.descriptorCount = 1;
        write.descriptorType =
                binding == 0 ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLER;
        write.pImageInfo = image;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }

    std::uint64_t bufferAddress(BufferHandle handle) const override
    {
        const VulkanBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer) return 0;
        const std::uint64_t address = buffer->versions[buffer->current].address;
        // A gpuWritten buffer never moves, so there is nothing to remember.
        if (address && !isWritten(buffer->gpuWritten))
        {
            SharedLock guard(addressMutex_, listsOpen_);
            buffer->addressed = true;
            if (!buffer->listed)
            {
                buffer->listed = true;
                addressed_.push_back(handle);
                addressedCount_.store(static_cast<std::uint32_t>(addressed_.size()),
                        ct::MemoryOrder::Relaxed);
            }
        }
        return address;
    }

    std::uint32_t bindlessIndex(TextureHandle handle) const override
    {
        const VulkanTexture* texture = textures_.get(handleCast<TextureSlotHandle>(handle));
        return texture ? texture->bindlessIndex : 0;
    }

    std::uint32_t bindlessIndex(SamplerHandle handle) const override
    {
        const VulkanSampler* sampler = samplers_.get(handleCast<SamplerSlotHandle>(handle));
        return sampler ? sampler->bindlessIndex : 0;
    }

    bool createDescriptorPools()
    {
        for (std::uint32_t i = 0; i < kFramesInFlight; ++i)
        {
            VkDescriptorPool pool = VK_NULL_HANDLE;
            if (!createDescriptorPool(&pool)) return false;
            descriptorPools_[i].pools.push_back(pool);
        }
        return true;
    }

    void destroyDepth()
    {
        if (window_->depthView) vkDestroyImageView(device_, window_->depthView, nullptr);
        if (window_->depthImage) vkDestroyImage(device_, window_->depthImage, nullptr);
        memory_.free(window_->depthAllocation);
        window_->depthView = VK_NULL_HANDLE;
        window_->depthImage = VK_NULL_HANDLE;
        window_->depthAllocation = VulkanAllocation();
        window_->depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    }

    bool createDepth()
    {
        VkImageCreateInfo image = {};
        image.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image.imageType = VK_IMAGE_TYPE_2D;
        image.format = depthFormat_;
        image.extent.width = window_->extent.width;
        image.extent.height = window_->extent.height;
        image.extent.depth = 1;
        image.mipLevels = 1;
        image.arrayLayers = 1;
        image.samples = VK_SAMPLE_COUNT_1_BIT;
        image.tiling = VK_IMAGE_TILING_OPTIMAL;
        image.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        image.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        image.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device_, &image, nullptr, &window_->depthImage) != VK_SUCCESS)
            return false;

        if (!memory_.allocateImage(window_->depthImage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false,
                    &window_->depthAllocation) ||
                vkBindImageMemory(device_, window_->depthImage, window_->depthAllocation.memory,
                        window_->depthAllocation.offset) != VK_SUCCESS)
            return false;

        VkImageViewCreateInfo view = {};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = window_->depthImage;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = depthFormat_;
        view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        view.subresourceRange.levelCount = 1;
        view.subresourceRange.layerCount = 1;
        return vkCreateImageView(device_, &view, nullptr, &window_->depthView) == VK_SUCCESS;
    }

    void transitionDepth(VkCommandBuffer commands, bool keep)
    {
        VkImageMemoryBarrier2 barrier = {};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                               VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        barrier.dstStageMask = barrier.srcStageMask;
        barrier.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        barrier.oldLayout = keep ? window_->depthLayout : VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = window_->depthImage;
        barrier.subresourceRange.aspectMask =
                VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;

        VkDependencyInfo dependency = {};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        cmdBarrier(commands, &dependency);
        window_->depthLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    }

    void destroySwapchain()
    {
        destroyDepth();
        for (std::size_t i = 0; i < window_->images.size(); ++i)
        {
            vkDestroyImageView(device_, window_->images[i].view, nullptr);
            vkDestroySemaphore(device_, window_->images[i].renderFinished, nullptr);
            if (window_->images[i].allocation.memory)
            {
                vkDestroyImage(device_, window_->images[i].image, nullptr);
                memory_.free(window_->images[i].allocation);
            }
        }
        window_->images.clear();
        if (window_->swapchain) vkDestroySwapchainKHR(device_, window_->swapchain, nullptr);
        window_->swapchain = VK_NULL_HANDLE;
    }

    bool rebuildOffscreen()
    {
        destroySwapchain();
        VkExtent2D extent = { 0, 0 };
        window_->platform.framebufferSize(window_->platform.user, &extent.width, &extent.height);
        if (extent.width == 0 || extent.height == 0) return false;
        window_->extent = extent;
        // No display: the images take the format of the colour space asked for.
        const VkSurfaceFormatKHR wanted = hdrFormat(requestedColorSpace_);
        window_->format =
                wanted.format != VK_FORMAT_UNDEFINED ? wanted.format : VK_FORMAT_R8G8B8A8_UNORM;
        colorSpace_ =
                wanted.format != VK_FORMAT_UNDEFINED ? requestedColorSpace_ : ColorSpace::SRGB;
        window_->canRead = colorSpace_ == ColorSpace::SRGB;
        format_ = window_->format;

        VkSemaphoreCreateInfo semaphore = {};
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        for (std::uint32_t i = 0; i < 2; ++i)
        {
            SwapchainImage target;
            VkImageCreateInfo image = {};
            image.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            image.imageType = VK_IMAGE_TYPE_2D;
            image.format = window_->format;
            image.extent.width = extent.width;
            image.extent.height = extent.height;
            image.extent.depth = 1;
            image.mipLevels = 1;
            image.arrayLayers = 1;
            image.samples = VK_SAMPLE_COUNT_1_BIT;
            image.tiling = VK_IMAGE_TILING_OPTIMAL;
            image.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            image.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            image.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(device_, &image, nullptr, &target.image) != VK_SUCCESS) return false;
            if (!memory_.allocateImage(target.image, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false,
                        &target.allocation) ||
                    vkBindImageMemory(device_, target.image, target.allocation.memory,
                            target.allocation.offset) != VK_SUCCESS)
            {
                vkDestroyImage(device_, target.image, nullptr);
                memory_.free(target.allocation);
                log("Vulkan: could not allocate the off-screen image");
                return false;
            }

            VkImageViewCreateInfo view = {};
            view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view.image = target.image;
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = window_->format;
            view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view.subresourceRange.levelCount = 1;
            view.subresourceRange.layerCount = 1;
            vkCreateImageView(device_, &view, nullptr, &target.view);
            vkCreateSemaphore(device_, &semaphore, nullptr, &target.renderFinished);
            window_->images.push_back(target);
        }
        window_->imageIndex = 0;
        if (!createDepth())
        {
            log("Vulkan: could not create the depth buffer of the window");
            return false;
        }
        return true;
    }

    bool rebuildSwapchain()
    {
        vkDeviceWaitIdle(device_);
        if (offscreen_ && window_ == &mainWindow_) return rebuildOffscreen();

        if (!window_->surface) return false;
        VkSurfaceCapabilitiesKHR capabilities = {};
        const VkResult queried = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_,
                window_->surface, &capabilities);
        if (queried != VK_SUCCESS)
        {
            checkDevice(queried);
            log("Vulkan: could not read the surface capabilities");
            return false;
        }

        VkExtent2D extent = capabilities.currentExtent;
        if (extent.width == UINT32_MAX)
        {
            window_->platform.framebufferSize(window_->platform.user, &extent.width,
                    &extent.height);
            if (extent.width < capabilities.minImageExtent.width)
                extent.width = capabilities.minImageExtent.width;
            if (extent.width > capabilities.maxImageExtent.width)
                extent.width = capabilities.maxImageExtent.width;
            if (extent.height < capabilities.minImageExtent.height)
                extent.height = capabilities.minImageExtent.height;
            if (extent.height > capabilities.maxImageExtent.height)
                extent.height = capabilities.maxImageExtent.height;
        }
        if (extent.width == 0 || extent.height == 0) return false;

        std::uint32_t formatCount = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, window_->surface, &formatCount,
                nullptr);
        ct::Vector<VkSurfaceFormatKHR> formats;
        formats.resize(formatCount);
        vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, window_->surface, &formatCount,
                formats.data());
        if (formatCount == 0) return false;
        // The main window takes the colour space asked for when the surface has it, and every
        // other window the main window's format and colour space.
        const bool first = window_ == &mainWindow_ && format_ == VK_FORMAT_UNDEFINED;
        VkSurfaceFormatKHR wanted = { format_, surfaceColorSpace_ };
        if (first) wanted = hdrFormat(requestedColorSpace_);
        VkSurfaceFormatKHR chosen = {};
        bool found = false;
        for (std::uint32_t i = 0; !found && wanted.format != VK_FORMAT_UNDEFINED && i < formatCount;
                ++i)
        {
            found = formats[i].format == wanted.format &&
                    formats[i].colorSpace == wanted.colorSpace;
            if (found) chosen = formats[i];
        }
        for (std::uint32_t i = 0;
                !found && (first || format_ == VK_FORMAT_UNDEFINED) && i < formatCount; ++i)
        {
            found = (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM ||
                            formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) &&
                    formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
            if (found) chosen = formats[i];
        }
        for (std::uint32_t i = 0;
                !found && (first || format_ == VK_FORMAT_UNDEFINED) && i < formatCount; ++i)
        {
            found = formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
            if (found) chosen = formats[i];
        }
        if (!found)
        {
            log("Vulkan: the window cannot use the colour format of the main window");
            return false;
        }

        std::uint32_t imageCount = capabilities.minImageCount + 1;
        // Mailbox needs one image on screen, one waiting and one being drawn.
        if (!vsync_ && mailbox_ && imageCount < 3) imageCount = 3;
        if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount)
            imageCount = capabilities.maxImageCount;

        const VkCompositeAlphaFlagBitsKHR alphas[4] = { VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR };
        VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        for (VkCompositeAlphaFlagBitsKHR candidate: alphas)
        {
            if (capabilities.supportedCompositeAlpha & candidate)
            {
                alpha = candidate;
                break;
            }
        }

        const VkSwapchainKHR old = window_->swapchain;
        VkSwapchainCreateInfoKHR info = {};
        info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        info.surface = window_->surface;
        info.minImageCount = imageCount;
        info.imageFormat = chosen.format;
        info.imageColorSpace = chosen.colorSpace;
        info.imageExtent = extent;
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        const bool eightBit = chosen.format == VK_FORMAT_B8G8R8A8_UNORM ||
                              chosen.format == VK_FORMAT_R8G8B8A8_UNORM ||
                              chosen.format == VK_FORMAT_B8G8R8A8_SRGB ||
                              chosen.format == VK_FORMAT_R8G8B8A8_SRGB;
        window_->canRead =
                eightBit && (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        if (window_->canRead) info.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform =
                (capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                        ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                        : capabilities.currentTransform;
        info.compositeAlpha = alpha;
        info.presentMode = choosePresentMode(window_->surface);
        info.clipped = VK_TRUE;
        info.oldSwapchain = old;

        VkSwapchainKHR created = VK_NULL_HANDLE;
        const VkResult result = vkCreateSwapchainKHR(device_, &info, nullptr, &created);
        destroySwapchain();
        if (result != VK_SUCCESS)
        {
            log("Vulkan: could not create the swapchain");
            return false;
        }
        window_->swapchain = created;
        window_->extent = extent;
        window_->format = chosen.format;
        if (window_ == &mainWindow_)
        {
            format_ = chosen.format;
            surfaceColorSpace_ = chosen.colorSpace;
            colorSpace_ = chosen.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT ? ColorSpace::HDR10
                          : chosen.colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT
                                  ? ColorSpace::HDRLinear
                                  : ColorSpace::SRGB;
        }

        vkGetSwapchainImagesKHR(device_, window_->swapchain, &imageCount, nullptr);
        ct::Vector<VkImage> images;
        images.resize(imageCount);
        vkGetSwapchainImagesKHR(device_, window_->swapchain, &imageCount, images.data());

        VkSemaphoreCreateInfo semaphore = {};
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        for (std::uint32_t i = 0; i < imageCount; ++i)
        {
            SwapchainImage image;
            image.image = images[i];
            setName(VK_OBJECT_TYPE_IMAGE, (std::uint64_t) images[i],
                    window_ == &mainWindow_ ? "main window" : "extra window");

            VkImageViewCreateInfo view = {};
            view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view.image = images[i];
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = window_->format;
            view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view.subresourceRange.levelCount = 1;
            view.subresourceRange.layerCount = 1;
            const bool viewMade = vkCreateImageView(device_, &view, nullptr, &image.view) ==
                                  VK_SUCCESS;
            const bool semaphoreMade =
                    vkCreateSemaphore(device_, &semaphore, nullptr, &image.renderFinished) ==
                    VK_SUCCESS;
            window_->images.push_back(image);
            if (!viewMade || !semaphoreMade)
            {
                log("Vulkan: could not create the views of the swapchain images");
                destroySwapchain();
                return false;
            }
        }
        if (!createDepth())
        {
            log("Vulkan: could not create the depth buffer of the window");
            destroySwapchain();
            return false;
        }
        return true;
    }

    static void windowUse(VkImageLayout layout, VkPipelineStageFlags2& stage,
            VkAccessFlags2& access)
    {
        if (layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)
        {
            stage = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
            access = VK_ACCESS_2_TRANSFER_READ_BIT;
            return;
        }
        stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        access = layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                         ? VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
                         : 0;
    }

    void transition(VkCommandBuffer commands, SwapchainImage& target, VkImageLayout from,
            VkImageLayout to)
    {
        if (from == to && to != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) return;

        VkImageMemoryBarrier2 barrier = {};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        windowUse(target.layout, barrier.srcStageMask, barrier.srcAccessMask);
        windowUse(to, barrier.dstStageMask, barrier.dstAccessMask);
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = target.image;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;

        VkDependencyInfo dependency = {};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        cmdBarrier(commands, &dependency);
        target.layout = to;
    }

    VulkanPlatform platform_;
    void (*log_)(const char*);
    Caps caps_;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    BlobCache blobs_;
    VkPipelineCache pipelineCache_ = VK_NULL_HANDLE;
    std::size_t savedCacheSize_ = 0;
    std::uint64_t pipelinesCreated_ = 0;
    ct::ThreadPool* pipelineThreads_ = nullptr;
    ct::Mutex pendingMutex_;
    ct::Vector<VulkanPendingGroup> pendingGroups_;
    std::uint64_t savedPipelines_ = 0;
    std::uint32_t quietFrames_ = 0;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::uint32_t queueFamily_ = 0;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;

    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR surfaceColorSpace_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ColorSpace requestedColorSpace_ = ColorSpace::SRGB;
    ColorSpace colorSpace_ = ColorSpace::SRGB;

    Frame frames_[kFramesInFlight];
    std::uint32_t frameIndex_ = 0;
    bool slotOverflow_ = false;
    bool frameReady_ = false;
    bool framePending_ = false;
    bool deviceLost_ = false;
    bool vsync_ = true;
    bool mailbox_ = false;
    bool presentModeDirty_ = false;
    bool fragmentStores_ = false;
    bool vertexStores_ = false;
    bool multiDrawIndirect_ = false;
    VkDescriptorSetLayout bindlessLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool bindlessPool_ = VK_NULL_HANDLE;
    VkDescriptorSet bindlessSet_ = VK_NULL_HANDLE;
    ct::Vector<std::uint32_t> freeBindlessTextures_;
    ct::Vector<std::uint32_t> freeBindlessSamplers_;
    ct::HashMap<std::uint64_t, std::uint32_t> imageOwners_;
    ct::HashMap<std::uint32_t, AliasGroup> aliasGroups_;
    std::uint32_t nextAliasGroup_ = 1;
    std::uint64_t frameNumber_ = 0;
    std::uint64_t stagingBytes_ = 0;

    PFN_vkSetDebugUtilsObjectNameEXT setObjectName_ = nullptr;
    PFN_vkCmdDrawMeshTasksEXT drawMeshTasks_ = nullptr;
    PFN_vkCreateAccelerationStructureKHR createAccel_ = nullptr;
    PFN_vkDestroyAccelerationStructureKHR destroyAccel_ = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR accelSizes_ = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR buildAccel_ = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR accelAddress_ = nullptr;
    VkDeviceSize scratchAlignment_ = 1;
    VkDescriptorSetLayout rayLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout emptyLayout_ = VK_NULL_HANDLE;
    using AccelSlot = ct::Handle32<VulkanAccel>;
    ct::SlotMap32<VulkanAccel> accels_;
    PFN_vkCmdDrawMeshTasksIndirectEXT drawMeshTasksIndirect_ = nullptr;
    std::uint32_t meshGroupTotal_ = 0;
    PFN_vkCmdBeginDebugUtilsLabelEXT beginLabel_ = nullptr;
    PFN_vkCmdEndDebugUtilsLabelEXT endLabel_ = nullptr;
    bool debugUtils_ = false;

    ct::SlotMap32<VulkanBuffer> buffers_;
    ct::SlotMap32<VulkanShader> shaders_;
    ct::SlotMap32<VulkanPipeline> pipelines_;
    ct::SlotMap32<VulkanTexture> textures_;
    ct::SlotMap32<VulkanSampler> samplers_;
    ct::Vector<Garbage> garbage_;


    enum : std::uint32_t
    {
        kMaxUniformSlots = kUniformSlotCount
    };

    static constexpr std::uint32_t kFramePoolSets = 4096;
    static constexpr std::size_t kMaxFramePools = 64;
    FramePools descriptorPools_[kFramesInFlight];

    enum : std::uint32_t
    {
        kMaxTextureSlots = PipelineDesc::kMaxTextures
    };
    static constexpr std::uint32_t kTextureSetPoolSets = 4096;
    VkDescriptorPool textureSetPool_ = VK_NULL_HANDLE;
    ct::HashMap<TextureSetKey, VkDescriptorSet> textureSets_;
    ct::HashMap<SetLayoutKey, VkDescriptorSetLayout> setLayouts_;
    ct::HashMap<PipelineLayoutKey, VkPipelineLayout> pipelineLayouts_;
    ct::Vector<VkImageView> deadViews_;
    ct::Vector<VkSampler> deadSamplers_;
    using QuerySlotHandle = ct::Handle32<VulkanQuery>;
    ct::SlotMap32<VulkanQuery> queries_;
    using ReadbackSlotHandle = ct::Handle32<VulkanReadback>;
    ct::SlotMap32<VulkanReadback> readbacks_;
    ct::Vector<VulkanReadback> spareReadbacks_;
    std::uint64_t waitedFrame_ = 0;
    VkQueryPool occlusionPool_ = VK_NULL_HANDLE;
    VkQueryPool timePool_ = VK_NULL_HANDLE;
    ct::Vector<std::uint32_t> freeOcclusion_;
    ct::Vector<std::uint32_t> freeTime_;
    std::uint32_t occlusionTop_ = 0;
    std::uint32_t timeTop_ = 0;
    std::uint64_t querySequence_ = 0;
    float timestampPeriod_ = 1.0f;
    std::uint64_t timestampMask_ = ~0ull;

    VkCommandBuffer immediateCommands_ = VK_NULL_HANDLE;
    VkCommandBuffer pendingTransfer_ = VK_NULL_HANDLE;
    bool frameSubmitted_ = false;
    bool offscreen_ = false;
    VkFormat depthStencilFormat_ = VK_FORMAT_D24_UNORM_S8_UINT;

    VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;
    VulkanWindow mainWindow_;
    VulkanWindow* window_ = &mainWindow_;
    using SwapchainSlot = ct::Handle32<VulkanWindow*>;
    ct::SlotMap32<VulkanWindow*> swapchains_;
    VulkanMemory memory_;
    ct::Mutex preparedMutex_;
    ct::Mutex garbageMutex_;
    ct::Mutex textureSetMutex_;
    ct::Mutex viewMutex_;
    mutable ct::Mutex addressMutex_;
    // Buffers whose address was handed out since a shader last wrote through addresses.
    mutable ct::Vector<BufferHandle> addressed_;
    mutable ct::Atomic<std::uint32_t> addressedCount_{ 0 };
    std::uint32_t lastMainSegment_ = kMaxSegments;
    std::uint64_t transferValue_ = 0;
    std::uint32_t sharedFamilies_[3] = {};
    std::uint32_t sharedCount_ = 0;
    bool listsOpen_ = false;
    const char* frameThread_ = nullptr;
    bool asyncQueues_ = false;
    Recording main_;
    Segment segments_[kMaxSegments];
    std::uint32_t segmentCount_ = 0;
    std::uint32_t listEpoch_ = 1;
    std::uint32_t mainWaitCount_ = 0;
    std::uint32_t mainWaits_[kMaxListWaits] = {};
    VkQueue queues_[3] = {};
    std::uint32_t families_[3] = {};
    VkSemaphore timelines_[3] = {};
    std::uint64_t timelineValues_[3] = {};
    ct::Vector<PreparedTexture> prepared_;
};

} // namespace

Driver* createVulkanDriver(const DriverDesc& desc, DriverError* error)
{
    const VulkanPlatform* vulkan = desc.vulkan;
    if (!vulkan || !vulkan->instanceExtensions || !vulkan->framebufferSize)
    {
        *error = DriverError::MissingPlatform;
        return nullptr;
    }

    VulkanDriver* driver = new VulkanDriver(*vulkan, desc.log, desc.blobCache);
    *error = driver->init(desc.debug, desc.asyncQueues, desc.windowColorSpace);
    if (*error != DriverError::None)
    {
        delete driver;
        return nullptr;
    }
    return driver;
}

} // namespace prisma
