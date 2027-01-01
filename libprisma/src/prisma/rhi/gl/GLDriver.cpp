#include "prisma/rhi/Driver.h"
#include "prisma/rhi/Format.h"
#include "prisma/rhi/HandleCast.h"
#include "prisma/rhi/gl/GL.h"
#include "prisma/rhi/gl/GLState.h"

#include <ct/hashmap.hpp>
#include <ct/vector.hpp>

#include <ct/thread.hpp>

#ifdef __EMSCRIPTEN__
#include <emscripten/html5.h>
#endif

#include <atomic>
#include <stdio.h>
#include <string.h>

namespace prisma
{

namespace
{

struct GLBuffer
{
    enum
    {
        kVersions = 3
    };

    GLuint id = 0;
    std::uint32_t size = 0;
    BufferUsage usage = BufferUsage::Vertex;
    IndexFormat indexFormat = IndexFormat::UInt16;
    bool stream = false;
    std::uint32_t current = 0;
    std::uint64_t updatedFrame = ~0ull;
    // Nothing was ever written from here on, so new versions do not copy it.
    std::uint32_t writtenEnd = 0;
    // A bit per version whose updates go through a copy, see writeData.
    std::uint8_t staged = 0;
    GLuint versions[kVersions] = {};
    bool mapped = false;
    bool copyOnUnmap = false;
    // Set by replaceBuffer: no updates of parts until the whole buffer is written again.
    bool replaced = false;
    std::uint32_t mapOffset = 0;
    ct::Vector<unsigned char> mapCopy;
    // Small writes one after the other, not sent yet.
    std::uint32_t writeOffset = 0;
    ct::Vector<unsigned char> writes;
};

struct GLBinding
{
    BindingKind kind = BindingKind::UniformBlock;
    std::uint32_t slot = 0;
    char name[48] = {};
};

struct GLShader
{
    char name[64] = {};
    GLuint id = 0;
    GLuint innerId = 0;
    ShaderStage stage = ShaderStage::Vertex;
    std::uint32_t bindingCount = 0;
    GLBinding bindings[ShaderDesc::kMaxBindings];
    ct::Vector<char> source;
    ct::Vector<char> innerSource;
    // Content hashes of the source and the inner source, for the program binary keys.
    std::uint64_t textHash[4] = {};
};

// Two 64-bit hashes of the same bytes, as the key of a program binary between runs.
struct GLContentHash
{
    std::uint64_t first = 1469598103934665603ull;
    std::uint64_t second = 0x9E3779B97F4A7C15ull;

    void add(const void* data, std::size_t size)
    {
        const unsigned char* bytes = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; ++i)
        {
            first = (first ^ bytes[i]) * 1099511628211ull;
            second = (second + bytes[i] + 1) * 0xFF51AFD7ED558CCDull;
            second ^= second >> 29;
        }
    }
};

struct GLBlobKey
{
    char tag[8] = { 'p', 'r', 'i', 's', 'm', 'a', 'g', 'l' };
    std::uint64_t hash[2] = {};
};

const std::uint32_t kMaxMipViews = 16;

struct GLTexture
{
    GLuint id = 0;
    GLuint storage = 0;
    GLenum target = GL_TEXTURE_2D;
    TextureType type = TextureType::Texture2D;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::uint32_t mipLevels = 1;
    std::uint32_t samples = 1;
    TextureFormat format = TextureFormat::RGBA8;
    std::uint32_t usage = 0;
    GLuint mipViews[kMaxMipViews] = {};
    mutable bool mipRestricted = false;
    std::uint64_t viewFormats = 0;
    std::uint32_t requestedUsage = 0;
    std::uint64_t bytes = 0;
};

struct GLAttachment
{
    std::uint32_t texture = 0;
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
};

struct GLFramebuffer
{
    GLuint id = 0;
    GLAttachment colors[RenderPassDesc::kMaxColorTargets];
    std::uint32_t colorCount = 0;
    GLAttachment depth;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool stencil = false;
    TargetFormats formats;
};

const GLenum kStorageBufferOffsetAlignment = 0x90DF;
const GLenum kMaxComputeShaderStorageBlocks = 0x90DB;
const GLenum kMaxComputeImageUniforms = 0x91BD;
const GLenum kMaxComputeInvocations = 0x90EB;
const GLenum kMaxCombinedOutputResources = 0x8F39;
const GLenum kShaderStorageBarrierBit = 0x2000;
const GLbitfield kShaderReadBarriers = 0x1 | 0x2 | 0x4 | 0x8 | 0x20 | 0x40 | 0x1000 | 0x2000;
const GLbitfield kFramebufferBarrier = 0x400;
const GLenum kTextureMaxAnisotropy = 0x84FE;
const GLenum kMaxTextureMaxAnisotropy = 0x84FF;
const GLenum kGpuDisjoint = 0x8FBB;
const GLenum kMaxVertexAttribStride = 0x82E5;
static_assert(static_cast<int>(GLState::kMaxTextureUnits) >=
                      static_cast<int>(PipelineDesc::kMaxTextures),
        "the GL texture units must cover the texture slots of a pipeline");

bool sameAttachment(const GLAttachment& attachment, const RenderTarget& target)
{
    return attachment.texture == target.texture.bits() && attachment.mip == target.mip &&
           attachment.layer == target.layer;
}

std::uint32_t mipSize(std::uint32_t size, std::uint32_t mip)
{
    const std::uint32_t reduced = size >> mip;
    return reduced > 0 ? reduced : 1;
}

GLenum toGLTarget(TextureType type)
{
    switch (type)
    {
        case TextureType::Texture2D:
            return GL_TEXTURE_2D;
        case TextureType::Texture2DArray:
            return GL_TEXTURE_2D_ARRAY;
        case TextureType::TextureCube:
            return GL_TEXTURE_CUBE_MAP;
        case TextureType::Texture3D:
            return GL_TEXTURE_3D;
        case TextureType::TextureCubeArray:
            return GL_TEXTURE_CUBE_MAP_ARRAY;
    }
    return GL_TEXTURE_2D;
}

std::uint32_t layerCount(const GLTexture& texture, std::uint32_t mip)
{
    switch (texture.type)
    {
        case TextureType::Texture2D:
            return 1;
        case TextureType::Texture2DArray:
            return texture.depth;
        case TextureType::TextureCube:
            return 6;
        case TextureType::Texture3D:
            return mipSize(texture.depth, mip);
        case TextureType::TextureCubeArray:
            return texture.depth * 6;
    }
    return 1;
}

static_assert(static_cast<std::uint32_t>(TargetFormats::kMaxColors) ==
                      static_cast<std::uint32_t>(RenderPassDesc::kMaxColorTargets),
        "pipeline and render pass must agree on the colour target count");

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

bool validSamples(const TextureDesc& desc, std::uint32_t maxSamples, bool sampled)
{
    if (desc.samples == 1) return true;
    return (desc.samples == 2 || desc.samples == 4 || desc.samples == 8) &&
           desc.samples <= maxSamples && desc.type == TextureType::Texture2D &&
           desc.mipLevels == 1 && (desc.usage & kTextureRenderTarget) &&
           !(desc.usage & kTextureStorage) && (sampled || !(desc.usage & kTextureSampled)) &&
           !desc.data;
}

struct GLSampler
{
    GLuint id = 0;
};

struct GLFormat
{
    GLenum internal;
    GLenum format;
    GLenum type;
};

GLFormat toGLFormat(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::None:
            break;
        case TextureFormat::R8:
            return { GL_R8, GL_RED, GL_UNSIGNED_BYTE };
        case TextureFormat::RG8:
            return { GL_RG8, GL_RG, GL_UNSIGNED_BYTE };
        case TextureFormat::RGBA8:
            return { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE };
        case TextureFormat::RGBA8Srgb:
            return { GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE };
        case TextureFormat::RGB10A2:
            return { GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV };
        case TextureFormat::RGBA16F:
            return { GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT };
        case TextureFormat::R11G11B10F:
            return { GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV };
        case TextureFormat::R16F:
            return { GL_R16F, GL_RED, GL_HALF_FLOAT };
        case TextureFormat::RG16F:
            return { GL_RG16F, GL_RG, GL_HALF_FLOAT };
        case TextureFormat::R32F:
            return { GL_R32F, GL_RED, GL_FLOAT };
        case TextureFormat::RG32F:
            return { GL_RG32F, GL_RG, GL_FLOAT };
        case TextureFormat::RGBA32F:
            return { GL_RGBA32F, GL_RGBA, GL_FLOAT };
        case TextureFormat::R32UInt:
            return { GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT };
        case TextureFormat::RGBA32UInt:
            return { GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT };
        case TextureFormat::Depth32F:
            return { GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT };
        case TextureFormat::Depth24Stencil8:
            return { GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8 };
        case TextureFormat::BC1:
            return { 0x83F1, 0, 0 };
        case TextureFormat::BC1Srgb:
            return { 0x8C4D, 0, 0 };
        case TextureFormat::BC2:
            return { 0x83F2, 0, 0 };
        case TextureFormat::BC2Srgb:
            return { 0x8C4E, 0, 0 };
        case TextureFormat::BC3:
            return { 0x83F3, 0, 0 };
        case TextureFormat::BC3Srgb:
            return { 0x8C4F, 0, 0 };
        case TextureFormat::BC4:
            return { 0x8DBB, 0, 0 };
        case TextureFormat::BC5:
            return { 0x8DBD, 0, 0 };
        case TextureFormat::BC6H:
            return { 0x8E8F, 0, 0 };
        case TextureFormat::BC7:
            return { 0x8E8C, 0, 0 };
        case TextureFormat::BC7Srgb:
            return { 0x8E8D, 0, 0 };
        case TextureFormat::ETC2RGB8:
            return { 0x9274, 0, 0 };
        case TextureFormat::ETC2RGB8Srgb:
            return { 0x9275, 0, 0 };
        case TextureFormat::ETC2RGBA8:
            return { 0x9278, 0, 0 };
        case TextureFormat::ETC2RGBA8Srgb:
            return { 0x9279, 0, 0 };
        case TextureFormat::EACR11:
            return { 0x9270, 0, 0 };
        case TextureFormat::EACRG11:
            return { 0x9272, 0, 0 };
        case TextureFormat::ASTC4x4:
            return { 0x93B0, 0, 0 };
        case TextureFormat::ASTC4x4Srgb:
            return { 0x93D0, 0, 0 };
        case TextureFormat::ASTC6x6:
            return { 0x93B4, 0, 0 };
        case TextureFormat::ASTC6x6Srgb:
            return { 0x93D4, 0, 0 };
        case TextureFormat::ASTC8x8:
            return { 0x93B7, 0, 0 };
        case TextureFormat::ASTC8x8Srgb:
            return { 0x93D7, 0, 0 };
    }
    return { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE };
}

GLint toGLMinFilter(Filter filter, MipFilter mip)
{
    const bool linear = filter == Filter::Linear;
    switch (mip)
    {
        case MipFilter::None:
            return linear ? GL_LINEAR : GL_NEAREST;
        case MipFilter::Nearest:
            return linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST;
        case MipFilter::Linear:
            return linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR;
    }
    return GL_LINEAR;
}

GLint toGLAddress(AddressMode mode)
{
    switch (mode)
    {
        case AddressMode::Repeat:
            return GL_REPEAT;
        case AddressMode::MirroredRepeat:
            return GL_MIRRORED_REPEAT;
        case AddressMode::ClampToEdge:
            return GL_CLAMP_TO_EDGE;
    }
    return GL_REPEAT;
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

const std::uint32_t kQuerySlots = 4;
const GLenum kTimestamp = 0x8E28;

struct GLSwapchain
{
    GLPlatform platform;
    bool drawn = false;
};

struct GLReadback
{
    GLuint buffer = 0;
    GLsync sync = nullptr;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t bytes = 0;
    bool flip = false;
};

// The buffers of destroyed readbacks, kept for the next ones of the same size.
constexpr std::size_t kSpareReadbacks = 8;
constexpr std::uint64_t kSpareReadbackBytes = 64 * 1024 * 1024;

GLenum occlusionTarget(QueryType type)
{
#ifndef PRISMA_GLES
    if (type == QueryType::Samples) return GL_SAMPLES_PASSED;
#endif
    (void) type;
    return GL_ANY_SAMPLES_PASSED;
}

struct GLQuery
{
    QueryType type = QueryType::Occlusion;
    GLuint ids[kQuerySlots][2] = {};
    std::uint64_t sequence[kQuerySlots] = {};
    std::uint32_t next = 0;
    std::int32_t active = -1;
};

struct GLBlendTarget
{
    bool blend = false;
    GLenum func[4] = { GL_ONE, GL_ZERO, GL_ONE, GL_ZERO };
    GLenum equation[2] = { GL_FUNC_ADD, GL_FUNC_ADD };
    std::uint8_t mask = kColorAll;
};

// A program being linked on the shared context thread; the main thread finishes the pipeline
// once done is set.
template <typename Binding>
static bool allNamed(const Binding* bindings, std::uint32_t count)
{
    for (std::uint32_t i = 0; i < count; ++i)
        if (!bindings[i].name) return false;
    return true;
}

struct GLPendingLink
{
    enum : std::uint32_t
    {
        kRunning,
        kDone,
        kAbandoned
    };

    PipelineDesc desc;
    ComputePipelineDesc compute;
    bool isCompute = false;
    GLuint program = 0;
    std::atomic<std::uint32_t> state{ kRunning };
    bool byDriver = false; // compiled and linked by the driver's own threads
    ct::Vector<char> names;

    void keepNames(const PipelineDesc& source)
    {
        desc = source;
        desc.feedbackVaryings = nullptr;
        desc.feedbackVaryingCount = 0;
        std::size_t total = desc.debugName ? strlen(desc.debugName) + 1 : 0;
        for (std::uint32_t i = 0; i < desc.uniformBlockCount; ++i)
            total += strlen(desc.uniformBlocks[i].name) + 1;
        for (std::uint32_t i = 0; i < desc.textureCount; ++i)
            total += strlen(desc.textures[i].name) + 1;
        for (std::uint32_t i = 0; i < desc.storageBufferCount; ++i)
            total += strlen(desc.storageBuffers[i].name) + 1;
        names.resize(total);
        std::size_t used = 0;
        const auto keep = [&](const char*& name) {
            if (!name) return;
            const std::size_t length = strlen(name) + 1;
            memcpy(names.data() + used, name, length);
            name = names.data() + used;
            used += length;
        };
        keep(desc.debugName);
        for (std::uint32_t i = 0; i < desc.uniformBlockCount; ++i) keep(desc.uniformBlocks[i].name);
        for (std::uint32_t i = 0; i < desc.textureCount; ++i) keep(desc.textures[i].name);
        for (std::uint32_t i = 0; i < desc.storageBufferCount; ++i)
            keep(desc.storageBuffers[i].name);
    }

    void keepNames(const ComputePipelineDesc& source)
    {
        compute = source;
        isCompute = true;
        std::size_t total = compute.debugName ? strlen(compute.debugName) + 1 : 0;
        for (std::uint32_t i = 0; i < compute.uniformBlockCount; ++i)
            total += strlen(compute.uniformBlocks[i].name) + 1;
        for (std::uint32_t i = 0; i < compute.textureCount; ++i)
            total += strlen(compute.textures[i].name) + 1;
        for (std::uint32_t i = 0; i < compute.storageBufferCount; ++i)
            total += strlen(compute.storageBuffers[i].name) + 1;
        for (std::uint32_t i = 0; i < compute.storageTextureCount; ++i)
            total += strlen(compute.storageTextures[i].name) + 1;
        names.resize(total);
        std::size_t used = 0;
        const auto keep = [&](const char*& name) {
            if (!name) return;
            const std::size_t length = strlen(name) + 1;
            memcpy(names.data() + used, name, length);
            name = names.data() + used;
            used += length;
        };
        keep(compute.debugName);
        for (std::uint32_t i = 0; i < compute.uniformBlockCount; ++i)
            keep(compute.uniformBlocks[i].name);
        for (std::uint32_t i = 0; i < compute.textureCount; ++i) keep(compute.textures[i].name);
        for (std::uint32_t i = 0; i < compute.storageBufferCount; ++i)
            keep(compute.storageBuffers[i].name);
        for (std::uint32_t i = 0; i < compute.storageTextureCount; ++i)
            keep(compute.storageTextures[i].name);
    }

    bool done() const
    {
        if (!byDriver) return state.load(std::memory_order_acquire) == kDone;
        GLint complete = GL_TRUE;
#ifndef PRISMA_GLES
        glGetProgramiv(program, GL_COMPLETION_STATUS_KHR, &complete);
#endif
        return complete != GL_FALSE;
    }

    static void run(void* arg)
    {
        GLPendingLink* link = static_cast<GLPendingLink*>(arg);
        glLinkProgram(link->program);
        GLint linked = GL_FALSE;
        glGetProgramiv(link->program, GL_LINK_STATUS, &linked);
        glFinish();
        if (link->state.exchange(kDone, std::memory_order_acq_rel) == kAbandoned) delete link;
    }
};

// What a linked program depends on: its shaders, the captured outputs and the slots of the
// named bindings. Pipelines that only differ in fixed-function state share one program.
struct GLProgramKey
{
    ct::Vector<char> bytes;
    std::uint64_t hashed = 0;

    void add(const void* data, std::size_t size)
    {
        const char* text = static_cast<const char*>(data);
        for (std::size_t i = 0; i < size; ++i) bytes.push_back(text[i]);
    }

    void addName(const char* name)
    {
        if (name) add(name, strlen(name));
        bytes.push_back('\0');
    }

    void finish()
    {
        hashed = 1469598103934665603ull;
        for (std::size_t i = 0; i < bytes.size(); ++i)
            hashed = (hashed ^ static_cast<unsigned char>(bytes[i])) * 1099511628211ull;
    }

    bool operator==(const GLProgramKey& other) const
    {
        if (hashed != other.hashed || bytes.size() != other.bytes.size()) return false;
        return bytes.empty() || memcmp(bytes.data(), other.bytes.data(), bytes.size()) == 0;
    }

    std::uint64_t hash() const { return hashed; }
};

struct GLProgramUse
{
    GLProgramKey key;
    std::uint32_t pipelines = 0;
    bool linking = false; // shared from the start of the link, not yet checked
};

const std::uint32_t kMaxGLPushConstants = 64;

struct GLPipeline
{
    GLuint program = 0;
    GLPendingLink* pending = nullptr;
    GLuint vertexArray = 0;
    bool compute = false;
    bool vertexBinding = false;
    GLint patchVertices = 0;
    GLenum topology = GL_TRIANGLES;
    VertexBufferLayout vertexBuffers[PipelineDesc::kMaxVertexBuffers];
    std::uint32_t vertexBufferCount = 0;
    std::uint32_t attributeCount = 0;
    VertexAttribute attributes[PipelineDesc::kMaxAttributes];

    bool depthTest = false;
    bool depthWrite = true;
    GLenum depthFunc = GL_LESS;
    bool cull = false;
    GLenum cullFace = GL_BACK;
    GLenum frontFace = GL_CCW;
    bool independentBlend = false;
    GLBlendTarget targetBlend[TargetFormats::kMaxColors];
    bool blend = false;
    GLenum blendFunc[4] = { GL_ONE, GL_ZERO, GL_ONE, GL_ZERO };
    GLenum blendEquation[2] = { GL_FUNC_ADD, GL_FUNC_ADD };
    std::uint8_t colorMask = kColorAll;
    GLState::Stencil stencil;
    float depthBiasConstant = 0.0f;
    float depthBiasSlope = 0.0f;
    float depthBiasClamp = 0.0f;
    bool depthClamp = false;
    float minSampleShading = 0.0f;
    bool wireframe = false;
    bool alphaToCoverage = false;
    bool feedback = false;
    bool binary = false;
    std::uint32_t blockCount = 0;
    std::uint32_t blockSlots[PipelineDesc::kMaxUniformBlocks] = {};
    std::uint32_t blockSizes[PipelineDesc::kMaxUniformBlocks] = {};
    char blockNames[PipelineDesc::kMaxUniformBlocks][48] = {};
    mutable std::uint8_t blockWarned[PipelineDesc::kMaxUniformBlocks] = {};
    TargetFormats targets;
    std::uint32_t pushCount = 0;
    GLint pushLocations[kMaxGLPushConstants] = {};
    std::uint8_t pushSlots[kMaxGLPushConstants] = {};
    BindingKind pushKinds[kMaxGLPushConstants] = {};
};

struct GLVertexFormat
{
    GLint components;
    GLenum type;
    GLboolean normalized;
    bool integer;
};

GLVertexFormat toGLVertexFormat(VertexFormat format)
{
    switch (format)
    {
        case VertexFormat::Float1:
            return { 1, GL_FLOAT, GL_FALSE, false };
        case VertexFormat::Float2:
            return { 2, GL_FLOAT, GL_FALSE, false };
        case VertexFormat::Float3:
            return { 3, GL_FLOAT, GL_FALSE, false };
        case VertexFormat::Float4:
            return { 4, GL_FLOAT, GL_FALSE, false };
        case VertexFormat::Half2:
            return { 2, GL_HALF_FLOAT, GL_FALSE, false };
        case VertexFormat::Half4:
            return { 4, GL_HALF_FLOAT, GL_FALSE, false };
        case VertexFormat::UByte4Norm:
            return { 4, GL_UNSIGNED_BYTE, GL_TRUE, false };
        case VertexFormat::Byte4Norm:
            return { 4, GL_BYTE, GL_TRUE, false };
        case VertexFormat::UShort2Norm:
            return { 2, GL_UNSIGNED_SHORT, GL_TRUE, false };
        case VertexFormat::UShort4Norm:
            return { 4, GL_UNSIGNED_SHORT, GL_TRUE, false };
        case VertexFormat::Short2Norm:
            return { 2, GL_SHORT, GL_TRUE, false };
        case VertexFormat::Short4Norm:
            return { 4, GL_SHORT, GL_TRUE, false };
        case VertexFormat::Int1010102Norm:
            return { 4, GL_INT_2_10_10_10_REV, GL_TRUE, false };
        case VertexFormat::UByte4:
            return { 4, GL_UNSIGNED_BYTE, GL_FALSE, true };
        case VertexFormat::UShort4:
            return { 4, GL_UNSIGNED_SHORT, GL_FALSE, true };
        case VertexFormat::UInt1:
            return { 1, GL_UNSIGNED_INT, GL_FALSE, true };
        case VertexFormat::UInt2:
            return { 2, GL_UNSIGNED_INT, GL_FALSE, true };
        case VertexFormat::UInt3:
            return { 3, GL_UNSIGNED_INT, GL_FALSE, true };
        case VertexFormat::UInt4:
            return { 4, GL_UNSIGNED_INT, GL_FALSE, true };
    }
    return { 4, GL_FLOAT, GL_FALSE, false };
}

GLenum toGLShaderType(ShaderStage stage)
{
    switch (stage)
    {
        case ShaderStage::Vertex:
            return GL_VERTEX_SHADER;
        case ShaderStage::Fragment:
            return GL_FRAGMENT_SHADER;
        case ShaderStage::Geometry:
            return GL_GEOMETRY_SHADER;
        case ShaderStage::TessControl:
            return GL_TESS_CONTROL_SHADER;
        case ShaderStage::TessEval:
            return GL_TESS_EVALUATION_SHADER;
        case ShaderStage::Compute:
            return GL_COMPUTE_SHADER;
        case ShaderStage::Task:
        case ShaderStage::Mesh:
            break;
    }
    return GL_VERTEX_SHADER;
}

GLenum toGLTopology(Topology topology)
{
    switch (topology)
    {
        case Topology::Triangles:
            return GL_TRIANGLES;
        case Topology::TriangleStrip:
            return GL_TRIANGLE_STRIP;
        case Topology::Lines:
            return GL_LINES;
        case Topology::LineStrip:
            return GL_LINE_STRIP;
        case Topology::Points:
            return GL_POINTS;
        case Topology::LinesAdjacency:
            return GL_LINES_ADJACENCY;
        case Topology::LineStripAdjacency:
            return GL_LINE_STRIP_ADJACENCY;
        case Topology::TrianglesAdjacency:
            return GL_TRIANGLES_ADJACENCY;
        case Topology::TriangleStripAdjacency:
            return GL_TRIANGLE_STRIP_ADJACENCY;
        case Topology::Patches:
            return GL_PATCHES;
    }
    return GL_TRIANGLES;
}

GLenum toGLUpdate(BufferUpdate update)
{
    switch (update)
    {
        case BufferUpdate::Static:
            return GL_STATIC_DRAW;
        case BufferUpdate::Dynamic:
            return GL_DYNAMIC_DRAW;
        case BufferUpdate::Stream:
            return GL_STREAM_DRAW;
    }
    return GL_STATIC_DRAW;
}

GLenum toGLStencilOp(StencilOp op)
{
    switch (op)
    {
        case StencilOp::Keep:
            return GL_KEEP;
        case StencilOp::Zero:
            return GL_ZERO;
        case StencilOp::Replace:
            return GL_REPLACE;
        case StencilOp::IncrementClamp:
            return GL_INCR;
        case StencilOp::DecrementClamp:
            return GL_DECR;
        case StencilOp::Invert:
            return GL_INVERT;
        case StencilOp::IncrementWrap:
            return GL_INCR_WRAP;
        case StencilOp::DecrementWrap:
            return GL_DECR_WRAP;
    }
    return GL_KEEP;
}

GLenum toGLBlendOp(BlendOp op)
{
    switch (op)
    {
        case BlendOp::Add:
            return GL_FUNC_ADD;
        case BlendOp::Subtract:
            return GL_FUNC_SUBTRACT;
        case BlendOp::ReverseSubtract:
            return GL_FUNC_REVERSE_SUBTRACT;
        case BlendOp::Min:
            return GL_MIN;
        case BlendOp::Max:
            return GL_MAX;
    }
    return GL_FUNC_ADD;
}

GLenum toGLCompare(CompareOp op)
{
    switch (op)
    {
        case CompareOp::Never:
            return GL_NEVER;
        case CompareOp::Less:
            return GL_LESS;
        case CompareOp::Equal:
            return GL_EQUAL;
        case CompareOp::LessEqual:
            return GL_LEQUAL;
        case CompareOp::Greater:
            return GL_GREATER;
        case CompareOp::NotEqual:
            return GL_NOTEQUAL;
        case CompareOp::GreaterEqual:
            return GL_GEQUAL;
        case CompareOp::Always:
            return GL_ALWAYS;
    }
    return GL_LESS;
}

const GLenum kConstantColor = 0x8001;
const GLenum kOneMinusConstantColor = 0x8002;
const GLenum kSrc1Color = 0x88F9;
const GLenum kOneMinusSrc1Color = 0x88FA;
const GLenum kSrc1Alpha = 0x8589;
const GLenum kOneMinusSrc1Alpha = 0x88FB;

GLenum toGLBlendFactor(BlendFactor factor)
{
    switch (factor)
    {
        case BlendFactor::Zero:
            return GL_ZERO;
        case BlendFactor::One:
            return GL_ONE;
        case BlendFactor::SrcColor:
            return GL_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor:
            return GL_ONE_MINUS_SRC_COLOR;
        case BlendFactor::SrcAlpha:
            return GL_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha:
            return GL_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstColor:
            return GL_DST_COLOR;
        case BlendFactor::OneMinusDstColor:
            return GL_ONE_MINUS_DST_COLOR;
        case BlendFactor::DstAlpha:
            return GL_DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha:
            return GL_ONE_MINUS_DST_ALPHA;
        case BlendFactor::ConstantColor:
            return kConstantColor;
        case BlendFactor::OneMinusConstantColor:
            return kOneMinusConstantColor;
        case BlendFactor::SrcAlphaSaturate:
            return GL_SRC_ALPHA_SATURATE;
        case BlendFactor::Src1Color:
            return kSrc1Color;
        case BlendFactor::OneMinusSrc1Color:
            return kOneMinusSrc1Color;
        case BlendFactor::Src1Alpha:
            return kSrc1Alpha;
        case BlendFactor::OneMinusSrc1Alpha:
            return kOneMinusSrc1Alpha;
    }
    return GL_ONE;
}

class GLDriver final : public Driver
{
public:
    GLDriver(const GLPlatform& platform, void (*log)(const char*), bool debug, int major, int minor,
            bool webProfile, const BlobCache& blobs)
            : platform_(platform),
              log_(log),
              debug_(debug && glDebugMessageCallback != nullptr),
              webProfile_(webProfile),
              blobs_(blobs)
    {
#ifndef __EMSCRIPTEN__
        if (!webProfile_)
        {
            GLint formats = 0;
            glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
            caps_.pipelineCache = formats > 0;
        }
#endif
        programBinaries_ = caps_.pipelineCache && (blobs_.retrieve || blobs_.insert);
        for (const GLenum name: { GL_VENDOR, GL_RENDERER, GL_VERSION })
        {
            const char* text = reinterpret_cast<const char*>(glGetString(name));
            if (text) driverHash_.add(text, strlen(text) + 1);
        }
        if (debug_)
        {
            glEnable(GL_DEBUG_OUTPUT);
            glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
            glDebugMessageCallback(&GLDriver::debugMessage, this);
            glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION, 0,
                    nullptr, GL_FALSE);
        }

        GLint value = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &value);
        caps_.maxTextureSize = static_cast<std::uint32_t>(value);
        glGetIntegerv(GL_MAX_DRAW_BUFFERS, &value);
        caps_.maxColorTargets = static_cast<std::uint32_t>(value);
        glGetIntegerv(GL_MAX_SAMPLES, &value);
        caps_.maxSamples = value >= 8 ? 8 : value >= 4 ? 4 : value >= 2 ? 2 : 1;
        glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &value);
        caps_.uniformBufferOffsetAlignment = static_cast<std::uint32_t>(value);
        glGetIntegerv(GL_MAX_CUBE_MAP_TEXTURE_SIZE, &value);
        caps_.maxCubeTextureSize = static_cast<std::uint32_t>(value);
        glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &value);
        caps_.max3DTextureSize = static_cast<std::uint32_t>(value);
        glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &value);
        caps_.maxArrayLayers = static_cast<std::uint32_t>(value);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &value);
        editUnit_ = static_cast<std::uint32_t>(value) - 1 < GLState::kMaxTextureUnits - 1
                            ? static_cast<std::uint32_t>(value) - 1
                            : GLState::kMaxTextureUnits - 1;
        caps_.maxTextureBindings = editUnit_;
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &value);
        caps_.maxStageTextures = static_cast<std::uint32_t>(value) < caps_.maxTextureBindings
                                         ? static_cast<std::uint32_t>(value)
                                         : caps_.maxTextureBindings;
        glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS, &value);
        caps_.maxUniformBindings = static_cast<std::uint32_t>(value) < GLState::kMaxUniformSlots
                                           ? static_cast<std::uint32_t>(value)
                                           : GLState::kMaxUniformSlots;
        GLint vertexUniformBlocks = 0;
        GLint fragmentUniformBlocks = 0;
        glGetIntegerv(GL_MAX_VERTEX_UNIFORM_BLOCKS, &vertexUniformBlocks);
        glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_BLOCKS, &fragmentUniformBlocks);
        value = vertexUniformBlocks < fragmentUniformBlocks ? vertexUniformBlocks
                                                            : fragmentUniformBlocks;
        caps_.maxStageUniformBlocks =
                static_cast<std::uint32_t>(value) < PipelineDesc::kMaxUniformBlocks
                        ? static_cast<std::uint32_t>(value)
                        : PipelineDesc::kMaxUniformBlocks;
        glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &value);
        caps_.maxUniformBlockSize = static_cast<std::uint32_t>(value);
#ifdef PRISMA_GLES
        const bool anisotropy = glESExt::EXT_texture_filter_anisotropic;
#else
        const bool anisotropy = true;
#endif
        if (anisotropy) glGetFloatv(kMaxTextureMaxAnisotropy, &caps_.maxAnisotropy);
        if (caps_.maxAnisotropy < 1.0f) caps_.maxAnisotropy = 1.0f;
#ifdef PRISMA_GLES
        caps_.gles = true;
        caps_.compute = major > 3 || (major == 3 && minor >= 1);
#else
        caps_.compute = true;
#endif
        caps_.versionMajor = static_cast<std::uint32_t>(major);
        caps_.versionMinor = static_cast<std::uint32_t>(minor);
#ifdef __EMSCRIPTEN__
        caps_.maxVertexStride = 255;
#else
        value = 0;
        if (caps_.versionMajor > 4 || (caps_.versionMajor == 4 && caps_.versionMinor >= 4) ||
                (caps_.gles && caps_.versionMinor >= 1))
            glGetIntegerv(kMaxVertexAttribStride, &value);
        caps_.maxVertexStride = value > 0 ? static_cast<std::uint32_t>(value) : 2048;
#endif
        caps_.debugOutput = debug_;
        caps_.occlusionQueries = true;
#ifndef PRISMA_GLES
        caps_.sampleQueries = true;
#endif
        const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        const char* vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
        snprintf(caps_.deviceName, sizeof(caps_.deviceName), "%s", renderer ? renderer : "");
        snprintf(caps_.deviceVendor, sizeof(caps_.deviceVendor), "%s", vendor ? vendor : "");
        const char* const softwareNames[] = { "llvmpipe", "softpipe", "SwiftShader",
            "Software Rasterizer", "GDI Generic" };
        for (const char* name: softwareNames)
            if (strstr(caps_.deviceName, name)) caps_.softwareDevice = true;
#ifdef PRISMA_GLES
        caps_.textureBC = (hasExtension("EXT_texture_compression_s3tc") ||
                                  hasExtension("WEBGL_compressed_texture_s3tc")) &&
                          (hasExtension("EXT_texture_compression_s3tc_srgb") ||
                                  hasExtension("WEBGL_compressed_texture_s3tc_srgb")) &&
                          hasExtension("EXT_texture_compression_rgtc") &&
                          hasExtension("EXT_texture_compression_bptc");
#ifdef __EMSCRIPTEN__
        caps_.textureETC2 = hasExtension("WEBGL_compressed_texture_etc");
#else
        caps_.textureETC2 = true;
#endif
        caps_.textureASTC = major > 3 || (major == 3 && minor >= 2) ||
                            hasExtension("KHR_texture_compression_astc_ldr") ||
                            hasExtension("WEBGL_compressed_texture_astc");
#else
        caps_.textureBC = hasExtension("EXT_texture_compression_s3tc") &&
                          (hasExtension("EXT_texture_sRGB") ||
                                  hasExtension("EXT_texture_compression_s3tc_srgb"));
        caps_.textureETC2 = true;
        caps_.textureASTC = hasExtension("KHR_texture_compression_astc_ldr");
#endif
#ifdef PRISMA_GLES
        caps_.cubeArrays = major > 3 || (major == 3 && minor >= 2);
#ifndef __EMSCRIPTEN__
        caps_.sampledMultisample = major > 3 || (major == 3 && minor >= 1);
#endif
        copyImage_ = caps_.cubeArrays && glCopyImageSubData != nullptr;
#else
        caps_.cubeArrays = true;
        caps_.sampledMultisample = true;
        copyImage_ = true;
#endif
        caps_.compressedTextureCopy = copyImage_;
        caps_.indirectDraw = caps_.compute;
#ifdef PRISMA_GLES
#ifndef __EMSCRIPTEN__
        caps_.baseVertex = (major > 3 || (major == 3 && minor >= 2)) &&
                           glDrawElementsBaseVertex != nullptr &&
                           glDrawElementsInstancedBaseVertex != nullptr;
#endif
#else
        caps_.baseVertex = true;
        caps_.baseInstance = true;
        caps_.indirectCount = caps_.indirectDraw && glMultiDrawArraysIndirectCount != nullptr &&
                              glMultiDrawElementsIndirectCount != nullptr;
        caps_.textureViews = glTextureView != nullptr;
#endif
#ifdef PRISMA_GLES
        caps_.independentBlend = glBlendFuncSeparatei != nullptr && glColorMaski != nullptr &&
                                 (major > 3 || (major == 3 && minor >= 2));
#else
        caps_.independentBlend = true;
#endif
#ifdef PRISMA_GLES
        caps_.geometryShaders = major > 3 || (major == 3 && minor >= 2);
        caps_.tessellation = caps_.geometryShaders && glPatchParameteri != nullptr;
#else
        caps_.geometryShaders = true;
        caps_.tessellation = true;
#endif
        if (caps_.tessellation)
        {
            glGetIntegerv(GL_MAX_PATCH_VERTICES, &value);
            caps_.maxPatchControlPoints = static_cast<std::uint32_t>(value);
        }
        caps_.transformFeedback = true;
#ifdef PRISMA_GLES
        caps_.depthClamp = hasExtension("EXT_depth_clamp");
        caps_.sampleShading = glMinSampleShading != nullptr && (major > 3 || minor >= 2);
        caps_.dualSourceBlend = hasExtension("EXT_blend_func_extended");
#else
        caps_.wireframe = true;
        caps_.depthClamp = true;
        caps_.depthBiasClamp = glPolygonOffsetClamp != nullptr;
        caps_.sampleShading = glMinSampleShading != nullptr;
        caps_.dualSourceBlend = true;
#endif
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
        caps_.multipleWindows = true;
        if (webProfile_)
        {
            caps_.sampleQueries = false;
            caps_.compute = false;
            caps_.indirectDraw = false;
            caps_.indirectCount = false;
            caps_.textureViews = false;
            caps_.baseVertex = false;
            caps_.baseInstance = false;
            caps_.storageBuffersInGraphics = false;
            caps_.storageWritesInGraphics = false;
            caps_.storageWritesInVertexStages = false;
            caps_.geometryShaders = false;
            caps_.tessellation = false;
            caps_.cubeArrays = false;
            caps_.sampledMultisample = false;
            caps_.independentBlend = false;
            caps_.wireframe = false;
            caps_.depthClamp = false;
            caps_.depthBiasClamp = false;
            caps_.sampleShading = false;
            caps_.dualSourceBlend = false;
            const auto atMost = [](std::uint32_t& value, std::uint32_t limit) {
                if (value > limit) value = limit;
            };
            atMost(caps_.maxTextureSize, 2048);
            atMost(caps_.maxCubeTextureSize, 2048);
            atMost(caps_.max3DTextureSize, 256);
            atMost(caps_.maxArrayLayers, 256);
            atMost(caps_.maxStageTextures, 16);
            atMost(caps_.maxUniformBindings, 24);
            atMost(caps_.maxStageUniformBlocks, 12);
            atMost(caps_.maxUniformBlockSize, 16384);
            atMost(caps_.maxColorTargets, 4);
            atMost(caps_.maxSamples, 4);
            atMost(caps_.maxVertexStride, 255);
        }
#endif
        if (caps_.compute)
        {
            GLint vertexBlocks = 0;
            GLint fragmentBlocks = 0;
            glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &vertexBlocks);
            glGetIntegerv(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, &fragmentBlocks);
            caps_.storageBuffersInGraphics =
                    vertexBlocks >= static_cast<GLint>(PipelineDesc::kMaxStorageBuffers) &&
                    fragmentBlocks >= static_cast<GLint>(PipelineDesc::kMaxStorageBuffers);
            caps_.storageWritesInGraphics = caps_.storageBuffersInGraphics;
            caps_.storageWritesInVertexStages = caps_.storageWritesInGraphics;
            GLint computeBlocks = 0;
            glGetIntegerv(kMaxComputeShaderStorageBlocks, &computeBlocks);
            caps_.maxComputeStorageBuffers =
                    computeBlocks < static_cast<GLint>(ComputePipelineDesc::kMaxStorageBuffers)
                            ? static_cast<std::uint32_t>(computeBlocks)
                            : ComputePipelineDesc::kMaxStorageBuffers;
            GLint computeImages = 0;
            glGetIntegerv(kMaxComputeImageUniforms, &computeImages);
            caps_.maxComputeStorageTextures =
                    computeImages < static_cast<GLint>(ComputePipelineDesc::kMaxStorageTextures)
                            ? static_cast<std::uint32_t>(computeImages)
                            : ComputePipelineDesc::kMaxStorageTextures;
            glGetIntegerv(kMaxComputeInvocations, &value);
            caps_.maxComputeInvocations = static_cast<std::uint32_t>(value);
            glGetIntegerv(kMaxCombinedOutputResources, &value);
            caps_.maxComputeOutputResources = static_cast<std::uint32_t>(value);
            glGetIntegerv(kStorageBufferOffsetAlignment, &value);
            caps_.storageBufferOffsetAlignment = static_cast<std::uint32_t>(value);
        }
#ifdef PRISMA_GLES
        caps_.timerQueries = glESExt::EXT_disjoint_timer_query;
#else
        caps_.timerQueries = true;
#endif
#ifdef PRISMA_GLES
        caps_.floatColorTargets = glESExt::EXT_color_buffer_float;
        caps_.halfFloatColorTargets = glESExt::EXT_color_buffer_half_float;
        caps_.floatLinearFiltering = hasExtension("OES_texture_float_linear");
#else
        caps_.floatColorTargets = true;
        caps_.halfFloatColorTargets = true;
        caps_.floatLinearFiltering = true;
#endif

#ifdef PRISMA_GLES
        vertexBinding_ = caps_.compute && glBindVertexBuffer != nullptr &&
                         glVertexAttribFormat != nullptr && glVertexAttribIFormat != nullptr &&
                         glVertexAttribBinding != nullptr && glVertexBindingDivisor != nullptr;
#else
        vertexBinding_ = true;
#endif
        glGenVertexArrays(1, &scratchVertexArray_);
#ifndef PRISMA_GLES
        glEnable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
        glEnable(GL_PROGRAM_POINT_SIZE);
        if (compilesInBackground()) glMaxShaderCompilerThreadsKHR(kCompilerThreads);
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
        glProvokingVertex(GL_FIRST_VERTEX_CONVENTION);
#endif
    }

    ~GLDriver() override
    {
        if (debug_) glDebugMessageCallback(nullptr, nullptr);
        for (GLPipeline& pipeline: pipelines_)
        {
            waitForLink(pipeline);
            if (pipeline.compute) glDeleteProgram(pipeline.program);
            else releaseProgram(pipeline.program);
            glDeleteVertexArrays(1, &pipeline.vertexArray);
        }
        for (GLShader& shader: shaders_) glDeleteShader(shader.id);
        if (emptyFragment_ != 0) glDeleteShader(emptyFragment_);
        for (std::size_t i = 0; i < framebuffers_.size(); ++i)
            glDeleteFramebuffers(1, &framebuffers_[i].id);
        for (GLTexture& texture: textures_)
        {
            if (texture.target == GL_RENDERBUFFER) glDeleteRenderbuffers(1, &texture.id);
            else
            {
                for (GLuint view: texture.mipViews)
                    if (view) glDeleteTextures(1, &view);
                glDeleteTextures(1, &texture.id);
            }
        }
        for (GLSampler& sampler: samplers_) glDeleteSamplers(1, &sampler.id);
        if (copyFramebuffers_[0]) glDeleteFramebuffers(2, copyFramebuffers_);
        glDeleteBuffers(2, staging_);
        if (clearFramebuffer_) glDeleteFramebuffers(1, &clearFramebuffer_);
        for (GLQuery& query: queries_) glDeleteQueries(kQuerySlots * 2, &query.ids[0][0]);
        for (GLReadback& readback: readbacks_)
        {
            if (readback.sync) glDeleteSync(readback.sync);
            glDeleteBuffers(1, &readback.buffer);
        }
        for (GLReadback& readback: spareReadbacks_)
        {
            if (readback.sync) glDeleteSync(readback.sync);
            glDeleteBuffers(1, &readback.buffer);
        }
        for (GLBuffer& buffer: buffers_)
            for (GLuint id: buffer.versions)
                if (id) glDeleteBuffers(1, &id);
        glDeleteVertexArrays(1, &scratchVertexArray_);
    }

    DriverType type() const override { return DriverType::OpenGL; }
    const Caps& caps() const override { return caps_; }

    BufferHandle createBuffer(const BufferDesc& desc) override
    {
        if (desc.size == 0) return BufferHandle();
        if ((desc.usage == BufferUsage::Storage || desc.usage == BufferUsage::Indirect) &&
                !caps_.compute)
        {
            log("createBuffer: storage and indirect buffers are not supported");
            return BufferHandle();
        }

        GLBuffer buffer;
        buffer.size = desc.size;
        buffer.writtenEnd = desc.data ? desc.size : 0;
        buffer.usage = desc.usage;
        buffer.indexFormat = desc.indexFormat;
        glGenBuffers(1, &buffer.id);
        buffer.versions[0] = buffer.id;
        usedBytes_ += buffer.size;
        buffer.stream = desc.update == BufferUpdate::Stream && desc.usage != BufferUsage::Storage &&
                        desc.usage != BufferUsage::Indirect;
        // Shaders and indirect draws reach these through targets other than their own.
        if (desc.usage == BufferUsage::Storage || desc.usage == BufferUsage::Indirect)
            buffer.staged = 1;
#ifdef __EMSCRIPTEN__
        buffer.copyOnUnmap = true;
#endif
        const GLenum target = bindForEdit(buffer);
        glBufferData(target, desc.size, desc.data, toGLUpdate(desc.update));
        label(GL_BUFFER, buffer.id, desc.debugName);
        return handleCast<BufferHandle>(buffers_.insert(buffer));
    }

    bool beginCompute(const ComputePipelineDesc& desc, GLPipeline& pipeline)
    {
        const GLShader* shader = shaders_.get(handleCast<ShaderSlot>(desc.shader));
        if (!caps_.compute || !shader || shader->stage != ShaderStage::Compute ||
                desc.uniformBlockCount > ComputePipelineDesc::kMaxUniformBlocks ||
                desc.textureCount > ComputePipelineDesc::kMaxTextures ||
                desc.storageBufferCount > caps_.maxComputeStorageBuffers ||
                desc.storageTextureCount > caps_.maxComputeStorageTextures ||
                !allNamed(desc.uniformBlocks, desc.uniformBlockCount) ||
                !allNamed(desc.textures, desc.textureCount) ||
                !allNamed(desc.storageBuffers, desc.storageBufferCount) ||
                !allNamed(desc.storageTextures, desc.storageTextureCount) ||
                !bindingsFit(desc, caps_) ||
                !specializationFits(desc.specializationConstants, desc.specializationConstantCount))
        {
            log("createComputePipeline: compute not supported, invalid shader, too many bindings "
                "or specialization constants, or a binding without a name");
            return false;
        }

        pipeline.compute = true;
        const GLBlobKey key = programBinaries_ ? blobKey(computeKey(desc, *shader)) : GLBlobKey();
        if (programBinaries_ && blobs_.retrieve) pipeline.program = loadProgram(key);
        pipeline.binary = pipeline.program != 0;
        if (!pipeline.binary)
        {
            const GLuint id = specializeShader(*shader, false, desc.specializationConstants,
                    desc.specializationConstantCount, desc.debugName);
            if (!id) return false;
            pipeline.program = glCreateProgram();
            retrievable(pipeline.program);
            glAttachShader(pipeline.program, id);
            if (id != shader->id) glDeleteShader(id);
        }
        return true;
    }

    bool finishCompute(const ComputePipelineDesc& desc, GLPipeline& pipeline)
    {
        const GLShader* shader = shaders_.get(handleCast<ShaderSlot>(desc.shader));
        if (!shader)
        {
            log("createComputePipeline: the shader was destroyed before the pipeline was linked");
            glDeleteProgram(pipeline.program);
            return false;
        }
        GLint linked = GL_FALSE;
        glGetProgramiv(pipeline.program, GL_LINK_STATUS, &linked);
        if (!pipeline.binary) detachShaders(pipeline.program, !linked);
        if (!linked)
        {
            reportShader(*shader, desc.debugName);
            char message[1024];
            glGetProgramInfoLog(pipeline.program, sizeof(message), nullptr, message);
            log(message);
            glDeleteProgram(pipeline.program);
            return false;
        }
        if (!pipeline.binary && programBinaries_ && blobs_.insert)
            storeProgram(blobKey(computeKey(desc, *shader)), pipeline.program);
        label(GL_PROGRAM, pipeline.program, desc.debugName);

        for (std::uint32_t i = 0; i < desc.uniformBlockCount; ++i)
        {
            const GLuint index =
                    glGetUniformBlockIndex(pipeline.program, desc.uniformBlocks[i].name);
            if (index == GL_INVALID_INDEX)
            {
                log("createComputePipeline: uniform block not found in the shader");
                continue;
            }
            glUniformBlockBinding(pipeline.program, index, desc.uniformBlocks[i].slot);
        }
        state_.useProgram(pipeline.program);
        for (std::uint32_t i = 0; i < desc.textureCount; ++i)
        {
            const GLint location = glGetUniformLocation(pipeline.program, desc.textures[i].name);
            if (location < 0)
            {
                log("createComputePipeline: texture not found in the shader");
                continue;
            }
            glUniform1i(location, static_cast<GLint>(desc.textures[i].slot));
        }
        bool mapped = mapStorageBuffers(pipeline.program, desc.storageBuffers,
                desc.storageBufferCount, true);
        for (std::uint32_t i = 0; mapped && i < desc.storageTextureCount; ++i)
            mapped = mapStorageTexture(pipeline.program, desc.storageTextures[i].name,
                    desc.storageTextures[i].slot, true);
        mapped = mapped && applyBindings(pipeline, *shader);
        if (!mapped)
        {
            state_.programDeleted(pipeline.program);
            glDeleteProgram(pipeline.program);
            return false;
        }
        return true;
    }

    PipelineHandle createComputePipeline(const ComputePipelineDesc& desc) override
    {
        GLPipeline pipeline;
        if (!beginCompute(desc, pipeline)) return PipelineHandle();
        if (!pipeline.binary) glLinkProgram(pipeline.program);
        if (!finishCompute(desc, pipeline)) return PipelineHandle();
        return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
    }

    PipelineHandle createComputePipelineDeferred(const ComputePipelineDesc& desc) override
    {
        if (!compilesInBackground()) return createComputePipeline(desc);
        GLPipeline pipeline;
        if (!beginCompute(desc, pipeline)) return PipelineHandle();
        if (pipeline.binary)
        {
            if (!finishCompute(desc, pipeline)) return PipelineHandle();
            return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
        }
        GLPendingLink* link = new GLPendingLink();
        link->keepNames(desc);
        link->program = pipeline.program;
        link->byDriver = true;
        glLinkProgram(pipeline.program);
        pipeline.pending = link;
        return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
    }

    void updateBuffer(BufferHandle handle, std::uint32_t offset, const void* data,
            std::uint32_t size) override
    {
        if (passActive_)
        {
            log("updateBuffer: not allowed inside a render pass");
            return;
        }
        GLBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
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
        settleBarriers(GL_ALL_BARRIER_BITS);
        const std::uint32_t kSmallWrite = 4096;
        if (!buffer->stream && size <= kSmallWrite)
        {
            if (buffer->writes.size() && buffer->writeOffset + buffer->writes.size() != offset)
                sendWrites(*buffer);
            if (!buffer->writes.size())
            {
                buffer->writeOffset = offset;
                writtenBuffers_.push_back(handleCast<BufferSlot>(handle));
            }
            const std::size_t used = buffer->writes.size();
            buffer->writes.resize(used + size);
            memcpy(buffer->writes.data() + used, data, size);
            return;
        }
        sendWrites(*buffer);
        if (buffer->stream && buffer->updatedFrame != frameNumber_)
            rotateStreamBuffer(buffer, offset, size);
        if (offset + size > buffer->writtenEnd) buffer->writtenEnd = offset + size;
        writeData(*buffer, offset, data, size);
    }

    void replaceBuffer(BufferHandle handle, const void* data, std::uint32_t size) override
    {
        if (passActive_)
        {
            log("replaceBuffer: not allowed inside a render pass");
            return;
        }
        GLBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->mapped || !data || size > buffer->size)
        {
            log("replaceBuffer: invalid buffer handle or size, or the buffer is mapped");
            return;
        }
        buffer->replaced = true;
        // Small writes not sent yet are all replaced or undefined now.
        buffer->writes.clear();
        if (size == 0) return;
        settleBarriers(GL_ALL_BARRIER_BITS);
        if (buffer->stream && buffer->updatedFrame != frameNumber_)
            rotateStreamBuffer(buffer, 0, size, true);
        buffer->writtenEnd = size;
        writeData(*buffer, 0, data, size);
    }

    void* mapBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        GLBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (passActive_ || !buffer || buffer->mapped || size == 0 ||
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
        if (buffer->copyOnUnmap)
        {
            buffer->mapCopy.resize(size);
            buffer->mapOffset = offset;
            buffer->mapped = true;
            buffer->replaced = false;
            return buffer->mapCopy.data();
        }
        if (buffer->stream && buffer->updatedFrame != frameNumber_)
            rotateStreamBuffer(buffer, offset, size);
        if (offset + size > buffer->writtenEnd) buffer->writtenEnd = offset + size;
        const GLenum target = bindForEdit(*buffer);
        void* pointer = glMapBufferRange(target, offset, size,
                GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_RANGE_BIT);
        if (!pointer)
        {
            log("mapBuffer: glMapBufferRange failed");
            return nullptr;
        }
        buffer->mapped = true;
        buffer->replaced = false;
        return pointer;
    }

    void unmapBuffer(BufferHandle handle) override
    {
        GLBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || !buffer->mapped)
        {
            log("unmapBuffer: the buffer is not mapped");
            return;
        }
        buffer->mapped = false;
        if (buffer->copyOnUnmap)
        {
            settleWrites(GL_ALL_BARRIER_BITS);
            writeData(*buffer, buffer->mapOffset, buffer->mapCopy.data(),
                    static_cast<std::uint32_t>(buffer->mapCopy.size()));
            buffer->mapCopy.clear();
        }
        else if (glUnmapBuffer(bindForEdit(*buffer)) == GL_FALSE)
            log("unmapBuffer: the contents of the buffer were lost");
    }

    ShaderHandle createShader(const ShaderDesc& desc) override
    {
        for (std::uint32_t i = 0; i < desc.bindingCount && desc.bindings; ++i)
            if (desc.bindings[i].kind == BindingKind::Bindless)
            {
                log("createShader: the shader reads the bindless set, which needs Caps::bindless");
                return ShaderHandle();
            }
        if (!desc.source && (desc.hlsl || desc.dxil))
        {
            log("createShader: HLSL and DXIL shaders need the Direct3D 12 backend");
            return ShaderHandle();
        }
        if (!desc.source)
        {
            log("createShader: no source for this OpenGL version");
            return ShaderHandle();
        }
        if (desc.bindingCount > ShaderDesc::kMaxBindings)
        {
            log("createShader: too many bindings");
            return ShaderHandle();
        }

        if (desc.stage == ShaderStage::Task || desc.stage == ShaderStage::Mesh)
        {
            log("createShader: task and mesh shaders need Caps::meshShaders");
            return ShaderHandle();
        }
        if (desc.stage == ShaderStage::Compute && !caps_.compute)
        {
            log("createShader: compute shaders are not supported");
            return ShaderHandle();
        }
        if ((desc.stage == ShaderStage::Geometry && !caps_.geometryShaders) ||
                ((desc.stage == ShaderStage::TessControl || desc.stage == ShaderStage::TessEval) &&
                        !caps_.tessellation))
        {
            log("createShader: geometry and tessellation shaders are not supported");
            return ShaderHandle();
        }
        GLShader shader;
        shader.stage = desc.stage;
        snprintf(shader.name, sizeof shader.name, "%s", desc.debugName ? desc.debugName : "");
        const bool wait = !compilesInBackground();
        hashText(desc.source, shader.textHash);
        if (desc.innerSource) hashText(desc.innerSource, shader.textHash + 2);
        const GLenum type = toGLShaderType(desc.stage);
        shader.id = compileShader(type, desc.source, desc.debugName, wait);
        if (!shader.id) return ShaderHandle();
        if (desc.innerSource &&
                (desc.stage == ShaderStage::Vertex || desc.stage == ShaderStage::TessEval))
        {
            shader.innerId = compileShader(type, desc.innerSource, desc.debugName, wait);
            if (!shader.innerId)
            {
                glDeleteShader(shader.id);
                return ShaderHandle();
            }
        }
        for (std::uint32_t i = 0; i < desc.bindingCount; ++i)
        {
            GLBinding& binding = shader.bindings[shader.bindingCount];
            if (!desc.bindings[i].name || strlen(desc.bindings[i].name) >= sizeof(binding.name))
            {
                log("createShader: a binding has no name, or its name is too long");
                glDeleteShader(shader.id);
                if (shader.innerId) glDeleteShader(shader.innerId);
                return ShaderHandle();
            }
            if (desc.bindings[i].kind >= BindingKind::PushFloat &&
                    desc.bindings[i].kind <= BindingKind::PushUInt &&
                    desc.bindings[i].slot >= kMaxPushConstantSize / 4)
            {
                log("createShader: a push constant is past kMaxPushConstantSize");
                glDeleteShader(shader.id);
                if (shader.innerId) glDeleteShader(shader.innerId);
                return ShaderHandle();
            }
            binding.kind = desc.bindings[i].kind;
            binding.slot = desc.bindings[i].slot;
            strcpy(binding.name, desc.bindings[i].name);
            ++shader.bindingCount;
            if (binding.kind >= BindingKind::SpecFloat && shader.source.empty())
            {
                keepText(shader.source, desc.source);
                if (shader.innerId) keepText(shader.innerSource, desc.innerSource);
            }
        }
        return handleCast<ShaderHandle>(shaders_.insert(shader));
    }

    TextureHandle createTexture(const TextureDesc& desc) override
    {
        const std::uint32_t largest = desc.width > desc.height ? desc.width : desc.height;
        if (desc.format == TextureFormat::None || desc.width == 0 || desc.height == 0 ||
                desc.depth == 0 || !textureFits(desc, caps_) ||
                (isCube(desc.type) && desc.width != desc.height) ||
                (desc.type == TextureType::TextureCubeArray && !caps_.cubeArrays))
        {
            log("createTexture: invalid format or size, or cube map arrays are not supported");
            return TextureHandle();
        }
        // GL cannot share memory: an alias follows the same rules with memory of its own.
        const GLTexture* alias =
                desc.alias.valid() ? textures_.get(handleCast<TextureSlot>(desc.alias)) : nullptr;
        if (desc.alias.valid() && (!alias || !validAlias(desc, alias->usage)))
        {
            log("createTexture: alias must be a render target or storage texture without views, "
                "and the texture a render target or storage texture without data, mipmap "
                "generation or view formats");
            return TextureHandle();
        }
        if (!supportedFormat(desc))
        {
            log("createTexture: compressed format not supported, or used as a render target or "
                "as a 3D texture");
            return TextureHandle();
        }
        if (!validSamples(desc, caps_.maxSamples, caps_.sampledMultisample))
        {
            log("createTexture: a multisampled texture must be a 2D render target, with one mip, "
                "no storage use, no data and a supported sample count, and may be sampled "
                "only with Caps::sampledMultisample");
            return TextureHandle();
        }
        if (!validTransient(desc))
        {
            log("createTexture: a transient texture is a render target only, with one mip and no "
                "data");
            return TextureHandle();
        }

        if ((desc.usage & kTextureRenderTarget) && !floatTargetSupported(desc.format, caps_))
        {
            log("createTexture: floating point render targets are not supported");
            return TextureHandle();
        }
        std::uint64_t viewFormats = 0;
        if (!viewFormatMask(desc, &viewFormats) ||
                (desc.viewFormatCount && (!caps_.textureViews || (desc.usage & kTextureTransient))))
        {
            log("createTexture: texture views are not supported, or too many view formats, or one "
                "that cannot view this format");
            return TextureHandle();
        }
        bool storable = false;
        for (std::uint32_t f = 0; f < 64; ++f)
            if ((viewFormats & (1ull << f)) &&
                    isStorageFormat(static_cast<TextureFormat>(f), caps_.gles))
                storable = true;
        if ((desc.usage & kTextureStorage) && (!caps_.compute || desc.samples != 1 || !storable))
        {
            log("createTexture: this format cannot be used as a storage texture");
            return TextureHandle();
        }

        GLTexture texture;
        texture.viewFormats = viewFormats;
        texture.requestedUsage = desc.usage;
        texture.type = desc.type;
        texture.target = toGLTarget(desc.type);
        texture.width = desc.width;
        texture.height = desc.height;
        texture.depth = desc.type == TextureType::Texture2D || desc.type == TextureType::TextureCube
                                ? 1
                                : desc.depth;
        texture.format = desc.format;
        texture.usage = usageFor(texture, desc.format);

        const std::uint32_t volume = desc.type == TextureType::Texture3D ? texture.depth : 1;
        const std::uint32_t fullChain = fullMipCount(largest > volume ? largest : volume, 1);
        texture.mipLevels = desc.mipLevels == 0 ? fullChain : desc.mipLevels;
        if (texture.mipLevels > fullChain) texture.mipLevels = fullChain;

        const GLFormat format = toGLFormat(desc.format);
        const bool renderbuffer = desc.samples > 1 && !(desc.usage & kTextureSampled);
        if (desc.samples > 1)
        {
            GLint supported = 0;
            glGetInternalformativ(renderbuffer ? GL_RENDERBUFFER : GL_TEXTURE_2D_MULTISAMPLE,
                    format.internal, GL_SAMPLES, 1, &supported);
            if (supported < static_cast<GLint>(desc.samples))
            {
                log("createTexture: sample count not supported for this format");
                return TextureHandle();
            }
            texture.samples = desc.samples;
            texture.mipLevels = 1;
        }
#ifndef __EMSCRIPTEN__
        if (desc.samples > 1 && !renderbuffer)
        {
            texture.target = GL_TEXTURE_2D_MULTISAMPLE;
            glGenTextures(1, &texture.id);
            bindForEdit(texture);
            // Fixed sample positions, so that it can share a pass with a renderbuffer.
            glTexStorage2DMultisample(texture.target, static_cast<GLsizei>(desc.samples),
                    format.internal, static_cast<GLsizei>(desc.width),
                    static_cast<GLsizei>(desc.height), GL_TRUE);
            label(GL_TEXTURE, texture.id, desc.debugName);
            texture.storage = texture.id;
            countTexture(texture);
            return handleCast<TextureHandle>(textures_.insert(texture));
        }
#endif
        if (renderbuffer)
        {
            texture.target = GL_RENDERBUFFER;
            glGenRenderbuffers(1, &texture.id);
            glBindRenderbuffer(GL_RENDERBUFFER, texture.id);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, static_cast<GLsizei>(desc.samples),
                    format.internal, static_cast<GLsizei>(desc.width),
                    static_cast<GLsizei>(desc.height));
            label(GL_RENDERBUFFER, texture.id, desc.debugName);
            countTexture(texture);
            return handleCast<TextureHandle>(textures_.insert(texture));
        }
        glGenTextures(1, &texture.id);
        bindForEdit(texture);
        if (desc.type != TextureType::Texture2D && desc.type != TextureType::TextureCube)
            glTexStorage3D(texture.target, static_cast<GLsizei>(texture.mipLevels), format.internal,
                    static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height),
                    static_cast<GLsizei>(desc.type == TextureType::TextureCubeArray
                                                 ? texture.depth * 6
                                                 : texture.depth));
        else
            glTexStorage2D(texture.target, static_cast<GLsizei>(texture.mipLevels), format.internal,
                    static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height));

        if (desc.data && !isDepthFormat(desc.format))
        {
            const std::uint32_t images =
                    desc.type == TextureType::Texture3D ? 1 : layerCount(texture, 0);
            const std::size_t imageBytes = levelBytes(desc.format, desc.width, desc.height);
            for (std::uint32_t i = 0; i < images; ++i)
                uploadLevel(texture, 0, i, static_cast<const char*>(desc.data) + i * imageBytes);
            if (desc.generateMipmaps && texture.mipLevels > 1 &&
                    canGenerateMipmaps(desc.format, caps_.floatLinearFiltering))
                buildMipmaps(texture);
        }
        label(GL_TEXTURE, texture.id, desc.debugName);
        texture.storage = texture.id;
        countTexture(texture);
        return handleCast<TextureHandle>(textures_.insert(texture));
    }

    // The memory the driver created, counted by the driver itself: GL tells no budget.
    MemoryUsage memoryUsage() const override
    {
        MemoryUsage usage;
        usage.usage = usedBytes_;
        return usage;
    }

    void countTexture(GLTexture& texture)
    {
        texture.bytes = 0;
        for (std::uint32_t mip = 0; mip < texture.mipLevels; ++mip)
            texture.bytes += static_cast<std::uint64_t>(levelBytes(texture.format,
                                     mipSize(texture.width, mip), mipSize(texture.height, mip))) *
                             layerCount(texture, mip) * texture.samples;
        usedBytes_ += texture.bytes;
    }

    std::uint32_t usageFor(const GLTexture& texture, TextureFormat format) const
    {
        std::uint32_t usage = texture.requestedUsage;
        if (!isStorageFormat(format, caps_.gles)) usage &= ~kTextureStorage;
        return usage;
    }

    TextureHandle createTextureView(TextureHandle handle, TextureFormat format,
            const char* debugName) override
    {
        const GLTexture* source = textures_.get(handleCast<TextureSlot>(handle));
        if (!caps_.textureViews || !source || source->samples > 1 ||
                !(source->viewFormats & formatBit(format)))
        {
            log("createTextureView: not supported, invalid texture, or a format not in its "
                "viewFormats");
            return TextureHandle();
        }
#ifdef PRISMA_GLES
        (void) debugName;
        return TextureHandle();
#else
        settleWrites(GL_ALL_BARRIER_BITS);
        GLTexture view = *source;
        view.bytes = 0;
        for (GLuint& mip: view.mipViews) mip = 0;
        view.mipRestricted = false;
        view.format = format;
        view.usage = usageFor(view, format);
        const std::uint32_t layers =
                source->type == TextureType::Texture3D ? 1 : layerCount(*source, 0);
        glGenTextures(1, &view.id);
        glTextureView(view.id, source->target, source->id, toGLFormat(format).internal, 0,
                source->mipLevels, 0, layers);
        label(GL_TEXTURE, view.id, debugName);
        return handleCast<TextureHandle>(textures_.insert(view));
#endif
    }

    void updateTexture(TextureHandle handle, std::uint32_t mip, std::uint32_t layer,
            const void* data) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        const GLTexture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (passActive_ || !texture || !data || isDepthFormat(texture->format) ||
                texture->samples > 1 || (texture->usage & kTextureTransient) || mip >= texture->mipLevels ||
                (texture->type != TextureType::Texture3D && layer >= layerCount(*texture, mip)))
        {
            log("updateTexture: invalid handle, mip or layer, or called inside a render pass");
            return;
        }
        uploadLevel(*texture, mip, layer, data);
    }

    void updateTextureRegion(TextureHandle handle, const TextureRegion& region,
            const void* data) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        const GLTexture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (passActive_ || !texture || !data || isDepthFormat(texture->format) ||
                texture->samples > 1 || (texture->usage & kTextureTransient) || region.mip >= texture->mipLevels ||
                static_cast<std::uint64_t>(region.layer) + region.depth >
                        layerCount(*texture, region.mip) ||
                !validRegion(texture->format, mipSize(texture->width, region.mip),
                        mipSize(texture->height, region.mip), region))
        {
            log("updateTextureRegion: invalid handle, mip, layer or rectangle, or called inside a "
                "render pass");
            return;
        }
        UploadLayout layout = uploadLayout(texture->format, region);
        const char* bytes = static_cast<const char*>(data);
        const bool tight = tightLayout(layout);
        if (!tight && isCompressedFormat(texture->format))
        {
            uploadScratch_.resize(layout.rowBytes * layout.rows * region.depth);
            char* packed = reinterpret_cast<char*>(uploadScratch_.data());
            for (std::uint32_t z = 0; z < region.depth; ++z)
                for (std::uint32_t row = 0; row < layout.rows; ++row)
                    memcpy(packed + (z * layout.rows + row) * layout.rowBytes,
                            bytes + z * layout.imagePitch + row * layout.rowPitch,
                            layout.rowBytes);
            bytes = packed;
            layout.imagePitch = layout.rowBytes * layout.rows;
        }
        else if (!tight)
        {
            glPixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(region.rowLength));
            glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, static_cast<GLint>(region.imageHeight));
        }
        if (texture->type == TextureType::TextureCube)
            for (std::uint32_t face = 0; face < region.depth; ++face)
                upload(*texture, region.mip, region.layer + face, region.x, region.y,
                        region.width, region.height, 1, bytes + face * layout.imagePitch);
        else
            upload(*texture, region.mip, region.layer, region.x, region.y, region.width,
                    region.height, region.depth, bytes);
        if (!tight && !isCompressedFormat(texture->format))
        {
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
        }
    }

    void generateMipmaps(TextureHandle handle) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        const GLTexture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (passActive_ || !texture || texture->samples > 1 || (texture->usage & kTextureTransient) || 
                !canGenerateMipmaps(texture->format, caps_.floatLinearFiltering))
        {
            log("generateMipmaps: invalid handle, a format that cannot be filtered, or called "
                "inside a render pass");
            return;
        }
        if (texture->mipLevels < 2) return;
        bindForEdit(*texture);
        buildMipmaps(*texture);
    }

    void copyTexture(const TextureCopy& copy) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        const GLTexture* source = textures_.get(handleCast<TextureSlot>(copy.source));
        const GLTexture* destination = textures_.get(handleCast<TextureSlot>(copy.destination));
        if (passActive_ || !validCopy(source, destination, copy,
                                   source ? layerCount(*source, copy.sourceMip) : 0,
                                   destination ? layerCount(*destination, copy.destinationMip) : 0) ||
                ((source->usage | destination->usage) & kTextureTransient) ||
                (source->storage && source->storage == destination->storage &&
                        copy.sourceMip == copy.destinationMip &&
                        copy.sourceLayer == copy.destinationLayer))
        {
            log("copyTexture: invalid textures, formats or rectangles, or called inside a render "
                "pass");
            return;
        }
        const GLint sourceX = static_cast<GLint>(copy.sourceX);
        const GLint sourceY = static_cast<GLint>(copy.sourceY);
        const GLint destinationX = static_cast<GLint>(copy.destinationX);
        const GLint destinationY = static_cast<GLint>(copy.destinationY);
        const GLsizei width = static_cast<GLsizei>(copy.width);
        const GLsizei height = static_cast<GLsizei>(copy.height);
        if (copyImage_)
        {
            glCopyImageSubData(source->id, source->target, static_cast<GLint>(copy.sourceMip),
                    sourceX, sourceY, static_cast<GLint>(copy.sourceLayer), destination->id,
                    destination->target, static_cast<GLint>(copy.destinationMip), destinationX,
                    destinationY, static_cast<GLint>(copy.destinationLayer), width, height, 1);
            return;
        }
        if (isCompressedFormat(source->format))
        {
            log("copyTexture: compressed textures cannot be copied on this OpenGL ES version");
            return;
        }

        const bool depth = isDepthFormat(source->format);
        const bool stencil = source->format == TextureFormat::Depth24Stencil8;
        const GLenum point = stencil ? GL_DEPTH_STENCIL_ATTACHMENT
                             : depth ? GL_DEPTH_ATTACHMENT
                                     : GL_COLOR_ATTACHMENT0;
        const GLbitfield mask = stencil ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT
                                : depth ? GL_DEPTH_BUFFER_BIT
                                        : GL_COLOR_BUFFER_BIT;
        RenderTarget from;
        from.mip = copy.sourceMip;
        from.layer = copy.sourceLayer;
        RenderTarget to;
        to.mip = copy.destinationMip;
        to.layer = copy.destinationLayer;
        if (!copyFramebuffers_[0]) glGenFramebuffers(2, copyFramebuffers_);
        state_.bindFramebuffer(copyFramebuffers_[0]);
        attach(point, *source, from);
        state_.bindFramebuffer(copyFramebuffers_[1]);
        attach(point, *destination, to);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, copyFramebuffers_[0]);
        state_.scissorTest(false);
        writeAllColors();
        state_.depthMask(true);
        state_.stencilWriteMask(0xFF);
        glBlitFramebuffer(sourceX, sourceY, sourceX + width, sourceY + height, destinationX,
                destinationY, destinationX + width, destinationY + height, mask, GL_NEAREST);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, point, GL_TEXTURE_2D, 0, 0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, point, GL_TEXTURE_2D, 0, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, copyFramebuffers_[1]);
    }

    void copyBuffer(BufferHandle sourceHandle, std::uint32_t sourceOffset,
            BufferHandle destinationHandle, std::uint32_t destinationOffset,
            std::uint32_t size) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        const GLBuffer* source = buffers_.get(handleCast<BufferSlot>(sourceHandle));
        GLBuffer* destination = buffers_.get(handleCast<BufferSlot>(destinationHandle));
        if (passActive_ || !source || !destination ||
                !validBufferCopy(true, source == destination, source->usage == BufferUsage::Index,
                        destination->usage == BufferUsage::Index, source->size, sourceOffset,
                        destination->size, destinationOffset, size))
        {
            log("copyBuffer: invalid buffers or ranges, index and other buffers mixed, or called "
                "inside a render pass");
            return;
        }
        glBindBuffer(GL_COPY_READ_BUFFER, source->id);
        glBindBuffer(GL_COPY_WRITE_BUFFER, destination->id);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, sourceOffset,
                destinationOffset, size);
        markStaged(*destination);
        if (destinationOffset + size > destination->writtenEnd)
            destination->writtenEnd = destinationOffset + size;
    }

    void fillBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size,
            std::uint32_t value) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        GLBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (passActive_ || !buffer || size == 0 || offset % 4 != 0 || size % 4 != 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size)
        {
            log("fillBuffer: invalid buffer, offset or size not a multiple of four or out of "
                "range, or called inside a render pass");
            return;
        }
        if (buffer->stream && buffer->updatedFrame != frameNumber_)
            rotateStreamBuffer(buffer, offset, size);
        if (offset + size > buffer->writtenEnd) buffer->writtenEnd = offset + size;
#ifdef PRISMA_GLES
        std::uint32_t words[256];
        for (std::uint32_t& word: words) word = value;
        for (std::uint32_t done = 0; done < size;)
        {
            const std::uint32_t bytes = size - done < sizeof(words) ? size - done : sizeof(words);
            writeData(*buffer, offset + done, words, bytes);
            done += bytes;
        }
#else
        glClearNamedBufferSubData(buffer->id, GL_R32UI, offset, size, GL_RED_INTEGER,
                GL_UNSIGNED_INT, &value);
        markStaged(*buffer);
#endif
        if (caps_.compute) glMemoryBarrier(kShaderStorageBarrierBit);
    }

    void clearDepth(TextureHandle handle, float depth) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        const GLTexture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (passActive_ || !texture || !isDepthFormat(texture->format) || texture->samples > 1 ||
                !(texture->usage & kTextureRenderTarget) || (texture->usage & kTextureTransient))
        {
            log("clearDepth: not a depth render target, or called inside a render pass");
            return;
        }
        const bool stencil = texture->format == TextureFormat::Depth24Stencil8;
        const GLenum point = stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT;
        const GLbitfield mask =
                stencil ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT : GL_DEPTH_BUFFER_BIT;
        if (!clearFramebuffer_)
        {
            glGenFramebuffers(1, &clearFramebuffer_);
            state_.bindFramebuffer(clearFramebuffer_);
            const GLenum none = GL_NONE;
            glDrawBuffers(1, &none);
        }
        state_.bindFramebuffer(clearFramebuffer_);
        state_.scissorTest(false);
        state_.depthMask(true);
        state_.clearDepth(depth);
        state_.stencilWriteMask(0xFF);
        state_.clearStencil(0);
#ifdef PRISMA_GLES
        // a whole texture is attached from OpenGL ES 3.2 on
        const bool layered = caps_.versionMajor > 3 ||
                             (caps_.versionMajor == 3 && caps_.versionMinor >= 2);
#else
        const bool layered = true;
#endif
        const std::uint32_t layers = layerCount(*texture, 0);
        if (layered && layers > 1)
        {
            attachWhole(point, texture->id);
            glClear(mask);
        }
        else
        {
            for (std::uint32_t layer = 0; layer < layers; ++layer)
            {
                RenderTarget target;
                target.layer = layer;
                attach(point, *texture, target);
                glClear(mask);
            }
        }
        glFramebufferTexture2D(GL_FRAMEBUFFER, point, GL_TEXTURE_2D, 0, 0);
    }

    SamplerHandle createSampler(const SamplerDesc& desc) override
    {
        GLSampler sampler;
        glGenSamplers(1, &sampler.id);
        glSamplerParameteri(sampler.id, GL_TEXTURE_MIN_FILTER,
                toGLMinFilter(desc.minFilter, desc.mipFilter));
        glSamplerParameteri(sampler.id, GL_TEXTURE_MAG_FILTER,
                desc.magFilter == Filter::Linear ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(sampler.id, GL_TEXTURE_WRAP_S, toGLAddress(desc.addressU));
        glSamplerParameteri(sampler.id, GL_TEXTURE_WRAP_T, toGLAddress(desc.addressV));
        glSamplerParameteri(sampler.id, GL_TEXTURE_WRAP_R, toGLAddress(desc.addressW));
        if (desc.compare)
        {
            glSamplerParameteri(sampler.id, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
            glSamplerParameteri(sampler.id, GL_TEXTURE_COMPARE_FUNC,
                    static_cast<GLint>(toGLCompare(desc.compareOp)));
        }
        if (desc.maxAnisotropy > 1.0f && caps_.maxAnisotropy > 1.0f)
            glSamplerParameterf(sampler.id, kTextureMaxAnisotropy,
                    desc.maxAnisotropy < caps_.maxAnisotropy ? desc.maxAnisotropy
                                                             : caps_.maxAnisotropy);
        label(GL_SAMPLER, sampler.id, desc.debugName);
        return handleCast<SamplerHandle>(samplers_.insert(sampler));
    }

    // Validates desc and attaches its shaders to a new program, which is left to be linked.
    bool beginPipeline(const PipelineDesc& desc, GLPipeline& pipeline, GLuint shared = 0,
            bool wait = true)
    {
        const GLShader* vertex = shaders_.get(handleCast<ShaderSlot>(desc.vertexShader));
        const GLShader* fragment = shaders_.get(handleCast<ShaderSlot>(desc.fragmentShader));
        const GLShader* geometry =
                desc.geometryShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.geometryShader))
                        : nullptr;
        const GLShader* control =
                desc.tessControlShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.tessControlShader))
                        : nullptr;
        const GLShader* evaluation =
                desc.tessEvalShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.tessEvalShader))
                        : nullptr;
        const bool patches = desc.topology == Topology::Patches;
        if (desc.independentBlend && !caps_.independentBlend)
        {
            log("createPipeline: a blend state for each target is not supported");
            return false;
        }
        const bool badGeometry =
                (desc.geometryShader.valid() &&
                        (!geometry || geometry->stage != ShaderStage::Geometry)) ||
                (isAdjacency(desc.topology) && !geometry) ||
                (desc.tessControlShader.valid() &&
                        (!control || control->stage != ShaderStage::TessControl)) ||
                (desc.tessEvalShader.valid() &&
                        (!evaluation || evaluation->stage != ShaderStage::TessEval)) ||
                patches != (control && evaluation) ||
                (control != nullptr) != (evaluation != nullptr) ||
                (patches && (desc.patchControlPoints == 0 ||
                                    desc.patchControlPoints > caps_.maxPatchControlPoints));
        if (!allNamed(desc.uniformBlocks, desc.uniformBlockCount <= PipelineDesc::kMaxUniformBlocks
                                                  ? desc.uniformBlockCount
                                                  : 0) ||
                !allNamed(desc.textures,
                        desc.textureCount <= PipelineDesc::kMaxTextures ? desc.textureCount : 0) ||
                !allNamed(desc.storageBuffers, desc.storageBufferCount <=
                                                               PipelineDesc::kMaxStorageBuffers
                                                       ? desc.storageBufferCount
                                                       : 0) ||
                (desc.feedbackVaryingCount > 0 && !desc.feedbackVaryings))
        {
            log("createPipeline: a uniform block, texture, storage buffer or feedback output has "
                "no name");
            return false;
        }
        if (!bindingsFit(desc, caps_))
        {
            log("createPipeline: more textures or uniform blocks, or higher slots, than the "
                "device allows");
            return false;
        }
        if (!vertex || (desc.fragmentShader.valid() && !fragment) || badGeometry ||
                desc.attributeCount > PipelineDesc::kMaxAttributes ||
                desc.uniformBlockCount > PipelineDesc::kMaxUniformBlocks ||
                desc.textureCount > PipelineDesc::kMaxTextures ||
                desc.storageBufferCount > PipelineDesc::kMaxStorageBuffers ||
                (desc.storageBufferCount > 0 && !caps_.storageBuffersInGraphics) ||
                desc.targets.colorCount > TargetFormats::kMaxColors ||
                !vertexLayoutFits(desc, caps_) || !rasterFits(desc, caps_))
        {
            log("createPipeline: invalid shader handle, too many attributes or uniform blocks, or "
                "a depth clamp, bias clamp, sample shading or dual-source blend the device lacks");
            return false;
        }
        if (!specializationFits(desc.specializationConstants, desc.specializationConstantCount))
        {
            log("createPipeline: too many specialization constants, or one id given twice");
            return false;
        }

        if (shared)
        {
            pipeline.program = shared;
            pipeline.feedback = desc.feedbackVaryingCount > 0;
            return true;
        }
        if (programBinaries_ && blobs_.retrieve)
        {
            pipeline.program = loadProgram(blobKey(programKey(desc, true)));
            if (pipeline.program)
            {
                pipeline.binary = true;
                pipeline.feedback = desc.feedbackVaryingCount > 0;
                return true;
            }
        }
        const bool extraStages = geometry || control;
        const GLShader* stages[5] = { vertex, fragment, geometry, control, evaluation };
        const bool inner[5] = { extraStages && vertex->innerId != 0, false, false, false,
            evaluation && geometry && evaluation->innerId != 0 };
        GLuint ids[5] = {};
        GLuint plain[5] = {};
        for (std::uint32_t i = 0; i < 5; ++i)
        {
            if (!stages[i]) continue;
            plain[i] = inner[i] ? stages[i]->innerId : stages[i]->id;
            ids[i] = specializeShader(*stages[i], inner[i], desc.specializationConstants,
                    desc.specializationConstantCount, desc.debugName, wait);
            if (ids[i]) continue;
            for (std::uint32_t j = 0; j < i; ++j)
                if (ids[j] != plain[j]) glDeleteShader(ids[j]);
            return false;
        }
        pipeline.program = glCreateProgram();
        retrievable(pipeline.program);
        if (!fragment) ids[1] = plain[1] = emptyFragmentShader();
        for (std::uint32_t i = 0; i < 5; ++i)
        {
            if (!ids[i]) continue;
            glAttachShader(pipeline.program, ids[i]);
            if (ids[i] != plain[i]) glDeleteShader(ids[i]);
        }
        if (desc.feedbackVaryingCount > 0)
        {
            glTransformFeedbackVaryings(pipeline.program,
                    static_cast<GLsizei>(desc.feedbackVaryingCount), desc.feedbackVaryings,
                    GL_INTERLEAVED_ATTRIBS);
            pipeline.feedback = true;
        }
        return true;
    }

    // Everything after the link: checks it and sets up the bindings and the vertex array.
    bool finishPipeline(const PipelineDesc& desc, GLPipeline& pipeline, bool shared = false)
    {
        const GLShader* vertex = shaders_.get(handleCast<ShaderSlot>(desc.vertexShader));
        const GLShader* fragment = shaders_.get(handleCast<ShaderSlot>(desc.fragmentShader));
        const GLShader* geometry =
                desc.geometryShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.geometryShader))
                        : nullptr;
        const GLShader* control =
                desc.tessControlShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.tessControlShader))
                        : nullptr;
        const GLShader* evaluation =
                desc.tessEvalShader.valid()
                        ? shaders_.get(handleCast<ShaderSlot>(desc.tessEvalShader))
                        : nullptr;
        if (!vertex || (desc.fragmentShader.valid() && !fragment) ||
                (desc.geometryShader.valid() && !geometry) ||
                (desc.tessControlShader.valid() && !control) ||
                (desc.tessEvalShader.valid() && !evaluation))
        {
            log("createPipeline: a shader was destroyed before the pipeline was linked");
            if (!shared) glDeleteProgram(pipeline.program);
            return false;
        }
        const bool patches = desc.topology == Topology::Patches;
        GLint linked = GL_FALSE;
        glGetProgramiv(pipeline.program, GL_LINK_STATUS, &linked);
        if (!shared) detachShaders(pipeline.program, !linked);
        if (!linked)
        {
            for (const GLShader* stage: { vertex, fragment, geometry, control, evaluation })
                if (stage) reportShader(*stage, desc.debugName);
            char message[1024];
            glGetProgramInfoLog(pipeline.program, sizeof(message), nullptr, message);
            log(message);
            if (!shared) glDeleteProgram(pipeline.program);
            return false;
        }
        if (!shared && !pipeline.binary && programBinaries_ && blobs_.insert)
            storeProgram(blobKey(programKey(desc, true)), pipeline.program);

        pipeline.topology = toGLTopology(desc.topology);
        pipeline.patchVertices = patches ? static_cast<GLint>(desc.patchControlPoints) : 0;
        pipeline.vertexBufferCount = desc.vertexBufferCount;
        for (std::uint32_t i = 0; i < desc.vertexBufferCount; ++i)
            pipeline.vertexBuffers[i] = desc.vertexBuffers[i];
        pipeline.attributeCount = desc.attributeCount;
        pipeline.targets = desc.targets;
        pipeline.depthTest = desc.depthTest;
        pipeline.depthWrite = desc.depthWrite;
        pipeline.depthFunc = toGLCompare(desc.depthCompare);
        pipeline.cull = desc.cullMode != CullMode::None;
        pipeline.cullFace = desc.cullMode == CullMode::Front ? GL_FRONT : GL_BACK;
        pipeline.frontFace = desc.frontFace == FrontFace::Clockwise ? GL_CW : GL_CCW;
        pipeline.independentBlend = desc.independentBlend;
        for (std::uint32_t i = 0; i < TargetFormats::kMaxColors; ++i)
        {
            const BlendState& state = desc.targetBlend[i];
            GLBlendTarget& target = pipeline.targetBlend[i];
            target.blend = state.blend;
            target.func[0] = toGLBlendFactor(state.srcColor);
            target.func[1] = toGLBlendFactor(state.dstColor);
            target.func[2] = toGLBlendFactor(state.srcAlpha);
            target.func[3] = toGLBlendFactor(state.dstAlpha);
            target.equation[0] = toGLBlendOp(state.colorBlendOp);
            target.equation[1] = toGLBlendOp(state.alphaBlendOp);
            target.mask = state.colorMask;
        }
        pipeline.blend = desc.blend;
        pipeline.blendFunc[0] = toGLBlendFactor(desc.srcColor);
        pipeline.blendFunc[1] = toGLBlendFactor(desc.dstColor);
        pipeline.blendFunc[2] = toGLBlendFactor(desc.srcAlpha);
        pipeline.blendFunc[3] = toGLBlendFactor(desc.dstAlpha);
        pipeline.blendEquation[0] = toGLBlendOp(desc.colorBlendOp);
        pipeline.blendEquation[1] = toGLBlendOp(desc.alphaBlendOp);
        pipeline.colorMask = desc.colorMask;
        pipeline.stencil.enabled = desc.stencilTest;
        const StencilFace* faces[2] = { &desc.stencilFront, &desc.stencilBack };
        for (int face = 0; face < 2; ++face)
        {
            pipeline.stencil.compare[face] = toGLCompare(faces[face]->compare);
            pipeline.stencil.failOp[face] = toGLStencilOp(faces[face]->failOp);
            pipeline.stencil.depthFailOp[face] = toGLStencilOp(faces[face]->depthFailOp);
            pipeline.stencil.passOp[face] = toGLStencilOp(faces[face]->passOp);
        }
        pipeline.stencil.readMask = desc.stencilReadMask;
        pipeline.stencil.writeMask = desc.stencilWriteMask;
        pipeline.depthBiasConstant = desc.depthBiasConstant;
        pipeline.depthBiasSlope = desc.depthBiasSlope;
        pipeline.depthBiasClamp = desc.depthBiasClamp;
        pipeline.depthClamp = desc.depthClamp;
        pipeline.minSampleShading = desc.minSampleShading;
        pipeline.wireframe = desc.wireframe && caps_.wireframe;
        pipeline.alphaToCoverage = desc.alphaToCoverage;

        // The constants may turn off what a binding is for, and the driver then removes it.
        const bool specialized = desc.specializationConstantCount > 0;
        for (std::uint32_t i = 0; i < desc.uniformBlockCount; ++i)
        {
            const UniformBlockBinding& block = desc.uniformBlocks[i];
            const GLuint index = glGetUniformBlockIndex(pipeline.program, block.name);
            if (index == GL_INVALID_INDEX)
            {
                if (!specialized) log("createPipeline: uniform block not found in the shaders");
                continue;
            }
            glUniformBlockBinding(pipeline.program, index, block.slot);
            GLint dataSize = 0;
            glGetActiveUniformBlockiv(pipeline.program, index, GL_UNIFORM_BLOCK_DATA_SIZE,
                    &dataSize);
            pipeline.blockSlots[pipeline.blockCount] = block.slot;
            pipeline.blockSizes[pipeline.blockCount] = static_cast<std::uint32_t>(dataSize);
            snprintf(pipeline.blockNames[pipeline.blockCount], sizeof pipeline.blockNames[0], "%s",
                    block.name);
            ++pipeline.blockCount;
        }
        {
            GLint active = 0;
            glGetProgramiv(pipeline.program, GL_ACTIVE_UNIFORM_BLOCKS, &active);
            for (GLint b = 0; b < active; ++b)
            {
                char name[128] = {};
                glGetActiveUniformBlockName(pipeline.program, static_cast<GLuint>(b), sizeof name,
                        nullptr, name);
                bool declared = false;
                for (std::uint32_t i = 0; i < desc.uniformBlockCount && !declared; ++i)
                    declared = strcmp(desc.uniformBlocks[i].name, name) == 0;
                // Or by a shader that says where its blocks are.
                for (const GLShader* shader: { vertex, fragment, geometry, control, evaluation })
                    for (std::uint32_t i = 0; shader && i < shader->bindingCount && !declared; ++i)
                        declared = shader->bindings[i].kind == BindingKind::UniformBlock &&
                                   strcmp(shader->bindings[i].name, name) == 0;
                if (!declared)
                {
                    char message[256];
                    snprintf(message, sizeof message,
                            "createPipeline: %s: the shaders use uniform block %s that the "
                            "pipeline does not declare",
                            desc.debugName ? desc.debugName : "pipeline", name);
                    log(message);
                }
            }
        }

        if (desc.textureCount > 0) state_.useProgram(pipeline.program);
        for (std::uint32_t i = 0; i < desc.textureCount; ++i)
        {
            const TextureBinding& binding = desc.textures[i];
            const GLint location = glGetUniformLocation(pipeline.program, binding.name);
            if (location < 0)
            {
                if (specialized) continue;
                char message[256];
                snprintf(message, sizeof(message),
                        "createPipeline: texture %s not found in the shaders of %s", binding.name,
                        desc.debugName ? desc.debugName : "?");
                log(message);
                continue;
            }
            glUniform1i(location, static_cast<GLint>(binding.slot));
        }
        if (!mapStorageBuffers(pipeline.program, desc.storageBuffers, desc.storageBufferCount,
                    true) ||
                !applyBindings(pipeline, *vertex) ||
                (fragment && !applyBindings(pipeline, *fragment)) ||
                (geometry && !applyBindings(pipeline, *geometry)) ||
                (control && !applyBindings(pipeline, *control)) ||
                (evaluation && !applyBindings(pipeline, *evaluation)))
        {
            if (!shared)
            {
                state_.programDeleted(pipeline.program);
                glDeleteProgram(pipeline.program);
            }
            return false;
        }
        glGenVertexArrays(1, &pipeline.vertexArray);
        state_.bindVertexArray(pipeline.vertexArray);
        label(GL_PROGRAM, pipeline.program, desc.debugName);
        pipeline.vertexBinding = vertexBinding_;
        for (std::uint32_t i = 0; i < desc.attributeCount; ++i)
            if (desc.attributes[i].offset > 2047) pipeline.vertexBinding = false;
        for (std::uint32_t i = 0; i < desc.attributeCount; ++i)
        {
            const VertexAttribute& attribute = desc.attributes[i];
            pipeline.attributes[i] = attribute;
            glEnableVertexAttribArray(attribute.location);
            if (!pipeline.vertexBinding)
            {
                glVertexAttribDivisor(attribute.location,
                        desc.vertexBuffers[attribute.buffer].step == VertexStep::Instance ? 1 : 0);
                continue;
            }
            const GLVertexFormat format = toGLVertexFormat(attribute.format);
            if (format.integer)
                glVertexAttribIFormat(attribute.location, format.components, format.type,
                        attribute.offset);
            else
                glVertexAttribFormat(attribute.location, format.components, format.type,
                        format.normalized, attribute.offset);
            glVertexAttribBinding(attribute.location, attribute.buffer);
        }
        for (std::uint32_t i = 0; pipeline.vertexBinding && i < desc.vertexBufferCount; ++i)
            glVertexBindingDivisor(i, desc.vertexBuffers[i].step == VertexStep::Instance ? 1 : 0);
        return true;
    }

    PipelineHandle createPipeline(const PipelineDesc& desc) override
    {
        GLProgramKey key = programKey(desc);
        const GLuint* cached = programs_.find(key);
        const GLuint shared = cached ? *cached : 0;
        GLPipeline pipeline;
        if (!beginPipeline(desc, pipeline, shared)) return PipelineHandle();
        if (!shared && !pipeline.binary) glLinkProgram(pipeline.program);
        if (!finishPipeline(desc, pipeline, shared != 0)) return PipelineHandle();
        keepProgram(key, pipeline.program);
        return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
    }

    // content: the shaders by the hashes of their text instead of their handles, a key that
    // holds between runs.
    GLProgramKey programKey(const PipelineDesc& desc, bool content = false) const
    {
        GLProgramKey key;
        const ShaderHandle stages[5] = { desc.vertexShader, desc.fragmentShader,
            desc.geometryShader, desc.tessControlShader, desc.tessEvalShader };
        for (const ShaderHandle& stage: stages)
        {
            if (!content)
            {
                key.add(&stage, sizeof stage);
                continue;
            }
            const GLShader* shader =
                    stage.valid() ? shaders_.get(handleCast<ShaderSlot>(stage)) : nullptr;
            const std::uint64_t none[4] = {};
            key.add(shader ? shader->textHash : none, sizeof none);
        }
        key.add(&desc.feedbackVaryingCount, sizeof desc.feedbackVaryingCount);
        for (std::uint32_t i = 0; desc.feedbackVaryings && i < desc.feedbackVaryingCount; ++i)
            key.addName(desc.feedbackVaryings[i]);
        key.add(&desc.uniformBlockCount, sizeof desc.uniformBlockCount);
        for (std::uint32_t i = 0; i < desc.uniformBlockCount && i < PipelineDesc::kMaxUniformBlocks;
                ++i)
        {
            key.add(&desc.uniformBlocks[i].slot, sizeof desc.uniformBlocks[i].slot);
            key.addName(desc.uniformBlocks[i].name);
        }
        key.add(&desc.textureCount, sizeof desc.textureCount);
        for (std::uint32_t i = 0; i < desc.textureCount && i < PipelineDesc::kMaxTextures; ++i)
        {
            key.add(&desc.textures[i].slot, sizeof desc.textures[i].slot);
            key.addName(desc.textures[i].name);
        }
        key.add(&desc.storageBufferCount, sizeof desc.storageBufferCount);
        for (std::uint32_t i = 0;
                i < desc.storageBufferCount && i < PipelineDesc::kMaxStorageBuffers; ++i)
        {
            key.add(&desc.storageBuffers[i].slot, sizeof desc.storageBuffers[i].slot);
            key.addName(desc.storageBuffers[i].name);
        }
        key.add(&desc.specializationConstantCount, sizeof desc.specializationConstantCount);
        for (std::uint32_t i = 0;
                i < desc.specializationConstantCount && i < kMaxSpecializationConstants; ++i)
        {
            key.add(&desc.specializationConstants[i].id, sizeof desc.specializationConstants[i].id);
            key.add(&desc.specializationConstants[i].u, sizeof desc.specializationConstants[i].u);
        }
        key.finish();
        return key;
    }

    void keepProgram(const GLProgramKey& key, GLuint program)
    {
        GLProgramUse* use = programUses_.find(program);
        if (use)
        {
            ++use->pipelines;
            return;
        }
        if (programs_.contains(key)) return;
        programs_.put(key, program);
        GLProgramUse added;
        added.key = key;
        added.pipelines = 1;
        programUses_.put(program, added);
    }

    void releaseProgram(GLuint program)
    {
        if (!program) return;
        GLProgramUse* use = programUses_.find(program);
        if (use && --use->pipelines > 0) return;
        if (use)
        {
            programs_.erase(use->key);
            programUses_.erase(program);
        }
        state_.programDeleted(program);
        glDeleteProgram(program);
    }

    static bool compilesInBackground()
    {
#if defined(PRISMA_GLES) || defined(__EMSCRIPTEN__)
        return false;
#else
        return glExt::KHR_parallel_shader_compile;
#endif
    }

    PipelineHandle createPipelineDeferred(const PipelineDesc& desc) override
    {
        const bool byDriver = compilesInBackground();
        const GLProgramKey key = programKey(desc);
        const GLuint* cached = programs_.find(key);
        const GLuint shared = cached ? *cached : 0;
        if ((!byDriver && !platform_.runShared) || (shared && !programUses_.find(shared)->linking))
            return createPipeline(desc);
        GLPipeline pipeline;
        if (!beginPipeline(desc, pipeline, shared, !byDriver)) return PipelineHandle();
        if (pipeline.binary)
        {
            if (!finishPipeline(desc, pipeline)) return PipelineHandle();
            keepProgram(key, pipeline.program);
            return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
        }
        GLPendingLink* link = new GLPendingLink();
        link->keepNames(desc);
        link->program = pipeline.program;
        link->byDriver = byDriver;
        if (byDriver)
        {
            if (!shared) glLinkProgram(pipeline.program);
            keepProgram(key, pipeline.program);
            if (!shared) programUses_.find(pipeline.program)->linking = true;
            pipeline.pending = link;
            return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
        }
        // The other context only sees the program and its shaders once they are flushed.
        glFlush();
        if (!platform_.runShared(platform_.user, GLPendingLink::run, link))
        {
            delete link;
            glLinkProgram(pipeline.program);
            if (!finishPipeline(desc, pipeline)) return PipelineHandle();
            return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
        }
        pipeline.pending = link;
        return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
    }

    // The part of a shared link that is done once, by the first pipeline to see it finished.
    void finishLink(const PipelineDesc& desc, GLuint program)
    {
        GLProgramUse* use = programUses_.find(program);
        if (!use || !use->linking) return;
        use->linking = false;
        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        detachShaders(program, !linked);
        if (linked && programBinaries_ && blobs_.insert)
            storeProgram(blobKey(programKey(desc, true)), program);
    }

    PipelineStatus pipelineStatus(PipelineHandle handle) override
    {
        GLPipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(handle));
        if (!pipeline || !pipeline->program) return PipelineStatus::Failed;
        GLPendingLink* link = pipeline->pending;
        if (!link) return PipelineStatus::Ready;
        if (!link->done()) return PipelineStatus::Pending;
        pipeline->pending = nullptr;
        if (link->isCompute)
        {
            const bool made = finishCompute(link->compute, *pipeline);
            delete link;
            if (made) return PipelineStatus::Ready;
            pipeline->program = 0;
            return PipelineStatus::Failed;
        }
        if (link->byDriver) finishLink(link->desc, pipeline->program);
        const bool finished = finishPipeline(link->desc, *pipeline, link->byDriver);
        if (finished && !link->byDriver) keepProgram(programKey(link->desc), pipeline->program);
        if (!finished && link->byDriver) releaseProgram(pipeline->program);
        delete link;
        if (finished) return PipelineStatus::Ready;
        pipeline->program = 0;
        return PipelineStatus::Failed;
    }

    void makeCurrent(const GLPlatform& platform)
    {
        if (platform.makeCurrent(platform.user) || contextWarned_) return;
        contextWarned_ = true;
        log("OpenGL: the context could not be made current");
    }

    bool deviceLost() const override
    {
        if (contextLost_) return true;
#ifdef __EMSCRIPTEN__
        contextLost_ = emscripten_is_webgl_context_lost(emscripten_webgl_get_current_context());
#else
        contextLost_ = glGetGraphicsResetStatus && glGetGraphicsResetStatus() != GL_NO_ERROR;
#endif
        return contextLost_;
    }

    void waitForLink(GLPipeline& pipeline)
    {
        GLPendingLink* link = pipeline.pending;
        if (!link) return;
        pipeline.pending = nullptr;
        if (link->byDriver)
        {
            // Deleting the program is safe at any time.
            delete link;
            return;
        }
        const std::uint64_t start = ct::Thread::monotonic_ms();
        while (!link->done() && ct::Thread::monotonic_ms() - start < kLinkWaitMs)
            ct::Thread::yield();
        if (link->state.exchange(GLPendingLink::kAbandoned, std::memory_order_acq_rel) ==
                GLPendingLink::kDone)
            delete link;
        else
            log("a deferred pipeline link did not finish; its job will free it");
    }

    void destroy(BufferHandle handle) override
    {
        const BufferSlot slot = handleCast<BufferSlot>(handle);
        const GLBuffer* buffer = buffers_.get(slot);
        if (!buffer) return;
        for (GLuint id: buffer->versions)
        {
            if (!id) continue;
            usedBytes_ -= buffer->size;
            glDeleteBuffers(1, &id);
            state_.bufferDeleted(id);
        }
        buffers_.erase(slot);
    }

    void destroy(ShaderHandle handle) override
    {
        const ShaderSlot slot = handleCast<ShaderSlot>(handle);
        const GLShader* shader = shaders_.get(slot);
        if (!shader) return;
        glDeleteShader(shader->id);
        if (shader->innerId) glDeleteShader(shader->innerId);
        shaders_.erase(slot);
    }

    void destroy(PipelineHandle handle) override
    {
        const PipelineSlot slot = handleCast<PipelineSlot>(handle);
        GLPipeline* pipeline = pipelines_.get(slot);
        if (!pipeline) return;
        waitForLink(*pipeline);
        if (pipeline->compute)
        {
            glDeleteProgram(pipeline->program);
            state_.programDeleted(pipeline->program);
        }
        else
            releaseProgram(pipeline->program);
        glDeleteVertexArrays(1, &pipeline->vertexArray);
        state_.vertexArrayDeleted(pipeline->vertexArray);
        pipelines_.erase(slot);
    }

    void destroy(TextureHandle handle) override
    {
        const TextureSlot slot = handleCast<TextureSlot>(handle);
        const GLTexture* texture = textures_.get(slot);
        if (!texture) return;
        if (passActive_)
        {
            deferredTextures_.push_back(handle);
            return;
        }
        for (std::size_t i = framebuffers_.size(); i > 0; --i)
        {
            if (!framebufferUses(framebuffers_[i - 1], handle.bits())) continue;
            glDeleteFramebuffers(1, &framebuffers_[i - 1].id);
            state_.framebufferDeleted(framebuffers_[i - 1].id);
            framebuffers_.erase(framebuffers_.begin() + (i - 1));
        }
        usedBytes_ -= texture->bytes;
        if (texture->target == GL_RENDERBUFFER) glDeleteRenderbuffers(1, &texture->id);
        else
        {
            for (GLuint view: texture->mipViews)
            {
                if (!view) continue;
                glDeleteTextures(1, &view);
                state_.textureDeleted(view);
            }
            glDeleteTextures(1, &texture->id);
            state_.textureDeleted(texture->id);
        }
        textures_.erase(slot);
    }

    void destroy(SamplerHandle handle) override
    {
        const SamplerSlot slot = handleCast<SamplerSlot>(handle);
        const GLSampler* sampler = samplers_.get(slot);
        if (!sampler) return;
        glDeleteSamplers(1, &sampler->id);
        state_.samplerDeleted(sampler->id);
        samplers_.erase(slot);
    }

    AccelerationStructureHandle createAccelerationStructure(
            const AccelerationStructureDesc&) override
    {
        log("createAccelerationStructure: ray queries need Caps::rayQuery");
        return AccelerationStructureHandle();
    }

    void destroy(AccelerationStructureHandle) override {}

    void buildTopLevel(AccelerationStructureHandle, const RayInstance*, std::uint32_t) override
    {
        log("buildTopLevel: ray queries need Caps::rayQuery");
    }

    void refitBottomLevel(AccelerationStructureHandle) override
    {
        log("refitBottomLevel: ray queries need Caps::rayQuery");
    }

    void bindAccelerationStructure(std::uint32_t, AccelerationStructureHandle) override
    {
        log("bindAccelerationStructure: ray queries need Caps::rayQuery");
    }

    QueryHandle createQuery(QueryType type) override
    {
        if (type == QueryType::Time && !caps_.timerQueries) return QueryHandle();
        if (type == QueryType::Samples && !caps_.sampleQueries) return QueryHandle();
        GLQuery query;
        query.type = type;
        glGenQueries(kQuerySlots * 2, &query.ids[0][0]);
        return handleCast<QueryHandle>(queries_.insert(query));
    }

    void destroy(QueryHandle handle) override
    {
        const QuerySlot slot = handleCast<QuerySlot>(handle);
        GLQuery* query = queries_.get(slot);
        if (!query) return;
        if (query->active >= 0 && query->type != QueryType::Time)
        {
            glEndQuery(occlusionTarget(query->type));
            occlusionActive_ = false;
            openOcclusion_ = QueryHandle();
        }
        glDeleteQueries(kQuerySlots * 2, &query->ids[0][0]);
        queries_.erase(slot);
    }

    void beginQuery(QueryHandle handle) override
    {
        GLQuery* query = queries_.get(handleCast<QuerySlot>(handle));
        if (!query || query->active >= 0 ||
                (query->type != QueryType::Time && (!passActive_ || occlusionActive_)))
        {
            log("beginQuery: invalid or already open query, or an occlusion query outside a "
                "render pass");
            return;
        }
        const std::uint32_t slot = query->next;
        query->next = (slot + 1) % kQuerySlots;
        query->active = static_cast<std::int32_t>(slot);
        query->sequence[slot] = 0;
        if (query->type != QueryType::Time)
        {
            glBeginQuery(occlusionTarget(query->type), query->ids[slot][0]);
            occlusionActive_ = true;
            openOcclusion_ = handle;
        }
        else
            writeTimestamp(query->ids[slot][0]);
    }

    void endQuery(QueryHandle handle) override
    {
        GLQuery* query = queries_.get(handleCast<QuerySlot>(handle));
        if (!query || query->active < 0)
        {
            log("endQuery: the query is not open");
            return;
        }
        const std::uint32_t slot = static_cast<std::uint32_t>(query->active);
        query->active = -1;
        query->sequence[slot] = ++querySequence_;
        if (query->type != QueryType::Time)
        {
            glEndQuery(occlusionTarget(query->type));
            occlusionActive_ = false;
            openOcclusion_ = QueryHandle();
        }
        else
            writeTimestamp(query->ids[slot][1]);
    }

    bool queryResult(QueryHandle handle, std::uint64_t* result, bool wait) override
    {
        GLQuery* query = queries_.get(handleCast<QuerySlot>(handle));
        if (!query || !result) return false;

#ifdef __EMSCRIPTEN__
        wait = false;
#endif
        const int last = query->type != QueryType::Time ? 0 : 1;
        int best = -1;
        for (std::uint32_t slot = 0; slot < kQuerySlots; ++slot)
        {
            if (query->sequence[slot] == 0) continue;
            GLuint available = 0;
            if (!wait)
                glGetQueryObjectuiv(query->ids[slot][last], GL_QUERY_RESULT_AVAILABLE, &available);
            if ((wait || available) && (best < 0 || query->sequence[slot] > query->sequence[best]))
                best = static_cast<int>(slot);
        }
        if (best < 0) return false;

        if (query->type != QueryType::Time)
        {
            GLuint passed = 0;
            glGetQueryObjectuiv(query->ids[best][0], GL_QUERY_RESULT, &passed);
            *result = query->type == QueryType::Samples ? passed : (passed ? 1 : 0);
        }
        else
        {
            const std::uint64_t start = readTimestamp(query->ids[best][0]);
            const std::uint64_t end = readTimestamp(query->ids[best][1]);
#ifdef PRISMA_GLES
            GLint disjoint = 0;
            glGetIntegerv(kGpuDisjoint, &disjoint);
            if (disjoint)
            {
                query->sequence[best] = 0;
                return false;
            }
#endif
            *result = end - start;
        }
        query->sequence[best] = 0;
        return true;
    }

    void beginFrame() override
    {
        if (frameOpen_) present();
        frameOpen_ = true;
        if (!surfacesUsed_) return;
        makeCurrent(platform_);
        currentSurface_ = SwapchainHandle();
    }

    void beginRenderPass(const RenderPassDesc& desc) override
    {
        settleWrites(kFramebufferBarrier);
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        if (computeActive_)
        {
            log("beginRenderPass: a compute pass is still open");
            return;
        }
        passActive_ = false;
        passOffscreen_ = desc.colorCount > 0 || desc.depth.texture.valid();
        passColorCount_ = desc.colorCount;
        passHasDepth_ = true;
        passStencil_ = false;
        passColorStore_ = desc.colorStore;
        passDepthStore_ = desc.depthStore;

        if (passOffscreen_)
        {
            passTransient_ = 0;
            for (std::uint32_t i = 0;
                    i <= desc.colorCount && desc.colorCount <= RenderPassDesc::kMaxColorTargets; ++i)
            {
                const bool isDepth = i == desc.colorCount;
                const GLTexture* texture = textures_.get(
                        handleCast<TextureSlot>(isDepth ? desc.depth.texture : desc.colors[i].texture));
                const GLTexture* resolve = textures_.get(handleCast<TextureSlot>(
                        isDepth ? desc.depthResolve.texture : desc.resolves[i].texture));
                if ((texture && transientLoad(desc, texture->usage, isDepth)) ||
                        (resolve && (resolve->usage & kTextureTransient)))
                {
                    log("beginRenderPass: a transient render target cannot be loaded or resolved "
                        "into");
                    return;
                }
                if (texture && (texture->usage & kTextureTransient))
                    passTransient_ |= isDepth ? kTransientDepth : 1u << i;
            }
            const GLFramebuffer* found = findFramebuffer(desc);
            if (!found) found = createFramebuffer(desc);
            if (!found)
            {
                log("beginRenderPass: invalid or unsupported render targets");
                return;
            }
            const GLFramebuffer framebuffer = *found;
            if (!prepareResolves(desc, framebuffer))
            {
                log("beginRenderPass: invalid resolve targets");
                return;
            }
            state_.bindFramebuffer(framebuffer.id);
            width = framebuffer.width;
            height = framebuffer.height;
            passHasDepth_ = desc.depth.texture.valid();
            passStencil_ = framebuffer.stencil;
            passFormats_ = framebuffer.formats;
        }
        else
        {
            const GLPlatform* surface = useSurface(desc.swapchain, true);
            if (!surface)
            {
                log("beginRenderPass: invalid swapchain");
                return;
            }
            surface->framebufferSize(surface->user, &width, &height);
            passTransient_ = 0;
            state_.bindFramebuffer(0);
            passFormats_ = TargetFormats();
            passStencil_ = true;
        }
        passActive_ = true;
        pipeline_ = PipelineHandle();
        for (std::uint32_t i = 0; i < PipelineDesc::kMaxVertexBuffers; ++i)
        {
            vertexBuffers_[i] = BufferHandle();
            vertexOffsets_[i] = 0;
        }
        indexBuffer_ = BufferHandle();
        vertexDirty_ = true;
        indexDirty_ = true;
        state_.framebufferSrgb(passOffscreen_);
        stencilReference_ = 0;
        const float noColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        state_.blendColor(noColor);
        passWidth_ = width;
        passHeight_ = height;
        state_.viewport(0, 0, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height));
        state_.depthRange(0.0f, 1.0f);
        state_.scissorTest(false);

        // NVIDIA checks the last program against the bound textures on clears too.
        state_.useProgram(0);

        GLbitfield mask = 0;
        if (desc.colorLoad == LoadOp::Clear && !passOffscreen_)
        {
            writeAllColors();
            state_.clearColor(desc.clearColor);
            mask |= GL_COLOR_BUFFER_BIT;
        }
        if (desc.colorLoad == LoadOp::Clear && passOffscreen_ && desc.colorCount > 0)
        {
            writeAllColors();
            for (std::uint32_t i = 0; i < passFormats_.colorCount; ++i)
            {
                if (isUIntFormat(passFormats_.colors[i]))
                {
                    GLuint values[4];
                    for (int c = 0; c < 4; ++c)
                        values[c] = static_cast<GLuint>(desc.clearColor[c]);
                    glClearBufferuiv(GL_COLOR, static_cast<GLint>(i), values);
                }
                else
                    glClearBufferfv(GL_COLOR, static_cast<GLint>(i), desc.clearColor);
            }
        }
        if (desc.depthLoad == LoadOp::Clear && passHasDepth_)
        {
            state_.depthMask(true);
            state_.clearDepth(desc.clearDepth);
            mask |= GL_DEPTH_BUFFER_BIT;
        }
        if (desc.stencilLoad == LoadOp::Clear && passHasDepth_ && passStencil_)
        {
            state_.stencilWriteMask(0xFF);
            state_.clearStencil(desc.clearStencil);
            mask |= GL_STENCIL_BUFFER_BIT;
        }
        if (mask) glClear(mask);
    }

    void setViewport(const Viewport& viewport) override
    {
        if (!passActive_) return;
        const std::int32_t width = static_cast<std::int32_t>(viewport.width + 0.5f);
        const std::int32_t height = static_cast<std::int32_t>(viewport.height + 0.5f);
        const std::int32_t x = static_cast<std::int32_t>(viewport.x + 0.5f);
        const std::int32_t top = static_cast<std::int32_t>(viewport.y + 0.5f);
        state_.viewport(x, static_cast<std::int32_t>(passHeight_) - (top + height), width, height);
        state_.depthRange(viewport.minDepth, viewport.maxDepth);
    }

    void setScissor(const Rect& rect) override
    {
        if (!passActive_) return;
        const bool whole = rect.x <= 0 && rect.y <= 0 &&
                           rect.x + static_cast<std::int64_t>(rect.width) >= passWidth_ &&
                           rect.y + static_cast<std::int64_t>(rect.height) >= passHeight_;
        state_.scissorTest(!whole);
        if (whole) return;
        const std::int32_t height = static_cast<std::int32_t>(rect.height);
        state_.scissor(rect.x, static_cast<std::int32_t>(passHeight_) - (rect.y + height),
                static_cast<std::int32_t>(rect.width), height);
    }

    void setStencilReference(std::uint32_t reference) override { stencilReference_ = reference; }

    void setBlendConstants(const float color[4]) override
    {
        if (passActive_ && color) state_.blendColor(color);
    }

    void bindPipeline(PipelineHandle handle) override
    {
        const GLPipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(handle));
        if (pipeline && pipeline->pending)
        {
            log("bindPipeline: the pipeline is still being built");
            handle = PipelineHandle();
        }
        pipeline_ = handle;
        vertexDirty_ = true;
        indexDirty_ = true;
    }

    void bindVertexBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset) override
    {
        if (slot >= PipelineDesc::kMaxVertexBuffers)
        {
            log("bindVertexBuffer: slot out of range");
            return;
        }
        vertexBuffers_[slot] = handle;
        vertexOffsets_[slot] = offset;
        vertexDirty_ = true;
    }

    void bindIndexBuffer(BufferHandle handle) override
    {
        indexBuffer_ = handle;
        indexDirty_ = true;
    }

    void bindUniformBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) override
    {
        const GLBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->usage != BufferUsage::Uniform || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size ||
                slot >= caps_.maxUniformBindings ||
                offset % caps_.uniformBufferOffsetAlignment != 0 ||
                size > caps_.maxUniformBlockSize)
        {
            log("bindUniformBuffer: invalid buffer handle, range, alignment or slot");
            return;
        }
        state_.bindUniformBufferRange(slot, buffer->id, offset, size);
        uniformBindings_[slot] = { handle, offset, size };
    }

    void setPushConstants(std::uint32_t offset, const void* data, std::uint32_t size) override
    {
        if (!data || offset % 4 != 0 || size % 4 != 0 || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > kMaxPushConstantSize)
        {
            log("setPushConstants: offset and size must be multiples of 4 inside "
                "kMaxPushConstantSize");
            return;
        }
        memcpy(reinterpret_cast<std::uint8_t*>(pushData_) + offset, data, size);
        pushProgram_ = 0;
    }

    void uploadPushConstants(const GLPipeline& pipeline)
    {
        if (pipeline.pushCount == 0 || pushProgram_ == pipeline.program) return;
        for (std::uint32_t i = 0; i < pipeline.pushCount; ++i)
        {
            const std::uint32_t word = pushData_[pipeline.pushSlots[i]];
            switch (pipeline.pushKinds[i])
            {
                case BindingKind::PushFloat:
                {
                    float value;
                    memcpy(&value, &word, sizeof(value));
                    glUniform1f(pipeline.pushLocations[i], value);
                    break;
                }
                case BindingKind::PushInt:
                    glUniform1i(pipeline.pushLocations[i], static_cast<GLint>(word));
                    break;
                default:
                    glUniform1ui(pipeline.pushLocations[i], word);
                    break;
            }
        }
        pushProgram_ = pipeline.program;
    }

    void bindTexture(std::uint32_t slot, TextureHandle textureHandle,
            SamplerHandle samplerHandle) override
    {
        const GLTexture* texture = textures_.get(handleCast<TextureSlot>(textureHandle));
        const GLSampler* sampler = samplers_.get(handleCast<SamplerSlot>(samplerHandle));
        if (!texture || !sampler || texture->target == GL_RENDERBUFFER ||
                (texture->usage & kTextureTransient) ||
                slot >= caps_.maxTextureBindings)
        {
            log("bindTexture: invalid texture handle, sampler handle or slot");
            return;
        }
        restoreMipRange(*texture);
        state_.bindTexture(slot, texture->target, texture->id);
        state_.bindSampler(slot, sampler->id);
    }

    void bindTextureMip(std::uint32_t slot, TextureHandle textureHandle, std::uint32_t mip,
            SamplerHandle samplerHandle) override
    {
        GLTexture* texture = textures_.get(handleCast<TextureSlot>(textureHandle));
        const GLSampler* sampler = samplers_.get(handleCast<SamplerSlot>(samplerHandle));
        if (!texture || !sampler || texture->samples > 1 || isDepthFormat(texture->format) ||
                (texture->usage & kTextureTransient) || mip >= texture->mipLevels || mip >= kMaxMipViews ||
                slot >= caps_.maxTextureBindings)
        {
            log("bindTextureMip: invalid texture handle, mip, sampler handle or slot");
            return;
        }
#ifdef PRISMA_GLES
        state_.bindTexture(slot, texture->target, texture->id);
        state_.activeTexture(slot);
        glTexParameteri(texture->target, GL_TEXTURE_BASE_LEVEL, static_cast<GLint>(mip));
        glTexParameteri(texture->target, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(mip));
        if (!texture->mipRestricted)
        {
            texture->mipRestricted = true;
            restrictedTextures_.push_back(textureHandle);
        }
#else
        state_.bindTexture(slot, texture->target, mipView(*texture, mip));
#endif
        state_.bindSampler(slot, sampler->id);
    }

    void draw(std::uint32_t vertexCount, std::uint32_t firstVertex, std::uint32_t instanceCount,
            std::uint32_t firstInstance) override
    {
        if (firstInstance && !caps_.baseInstance)
        {
            log("draw: a first instance other than 0 is not supported on this device");
            return;
        }
        const GLPipeline* pipeline = prepareDraw(
                static_cast<std::uint64_t>(firstVertex) + vertexCount, instanceCount, firstInstance);
        if (!pipeline) return;
#ifndef PRISMA_GLES
        if (firstInstance)
            glDrawArraysInstancedBaseInstance(pipeline->topology, static_cast<GLint>(firstVertex),
                    static_cast<GLsizei>(vertexCount), static_cast<GLsizei>(instanceCount),
                    firstInstance);
        else
#endif
        if (instanceCount == 1)
            glDrawArrays(pipeline->topology, static_cast<GLint>(firstVertex),
                    static_cast<GLsizei>(vertexCount));
        else
            glDrawArraysInstanced(pipeline->topology, static_cast<GLint>(firstVertex),
                    static_cast<GLsizei>(vertexCount), static_cast<GLsizei>(instanceCount));
    }

    void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex,
            std::uint32_t instanceCount, std::int32_t baseVertex,
            std::uint32_t firstInstance) override
    {
        if ((baseVertex && !caps_.baseVertex) || (firstInstance && !caps_.baseInstance))
        {
            log("drawIndexed: a base vertex or first instance other than 0 is not supported on "
                "this device");
            return;
        }
        const GLPipeline* pipeline = prepareDraw(0, instanceCount, firstInstance);
        if (!pipeline) return;

        const GLBuffer* indices = buffers_.get(handleCast<BufferSlot>(indexBuffer_));
        if (!indices || indices->usage != BufferUsage::Index)
        {
            log("drawIndexed: no valid index buffer bound");
            return;
        }
        if (indexDirty_)
        {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices->id);
            indexDirty_ = false;
        }

        const bool wide = indices->indexFormat == IndexFormat::UInt32;
        const std::uint64_t indexSize = wide ? 4 : 2;
        const std::uint64_t offset = static_cast<std::uint64_t>(firstIndex) * indexSize;
        if (offset + static_cast<std::uint64_t>(indexCount) * indexSize > indices->size)
        {
            log("drawIndexed: index range is outside the index buffer");
            return;
        }
        const GLenum type = wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
        const void* start = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(offset));
#ifndef PRISMA_GLES
        if (firstInstance)
        {
            glDrawElementsInstancedBaseVertexBaseInstance(pipeline->topology,
                    static_cast<GLsizei>(indexCount), type, start,
                    static_cast<GLsizei>(instanceCount), baseVertex, firstInstance);
            return;
        }
#endif
#ifndef __EMSCRIPTEN__
        if (baseVertex)
        {
            if (instanceCount == 1)
                glDrawElementsBaseVertex(pipeline->topology, static_cast<GLsizei>(indexCount),
                        type, start, baseVertex);
            else
                glDrawElementsInstancedBaseVertex(pipeline->topology,
                        static_cast<GLsizei>(indexCount), type, start,
                        static_cast<GLsizei>(instanceCount), baseVertex);
            return;
        }
#endif
        if (instanceCount == 1)
            glDrawElements(pipeline->topology, static_cast<GLsizei>(indexCount), type,
                    reinterpret_cast<const void*>(static_cast<std::uintptr_t>(offset)));
        else
            glDrawElementsInstanced(pipeline->topology, static_cast<GLsizei>(indexCount), type,
                    reinterpret_cast<const void*>(static_cast<std::uintptr_t>(offset)), static_cast<GLsizei>(instanceCount));
    }

    void drawIndirect(BufferHandle handle, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride) override
    {
        const GLBuffer* arguments =
                indirectBuffer(handle, offset, drawCount, stride, sizeof(DrawIndirectCommand));
        if (!arguments) return;
        const GLPipeline* pipeline = prepareDraw(0, 1);
        if (!pipeline) return;

        const std::size_t step = stride ? stride : sizeof(DrawIndirectCommand);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, arguments->id);
#ifdef PRISMA_GLES
        for (std::uint32_t i = 0; i < drawCount; ++i)
            glDrawArraysIndirect(pipeline->topology,
                    reinterpret_cast<const void*>(offset + i * step));
#else
        glMultiDrawArraysIndirect(pipeline->topology,
                reinterpret_cast<const void*>(static_cast<std::size_t>(offset)),
                static_cast<GLsizei>(drawCount), static_cast<GLsizei>(step));
#endif
    }

    void drawIndexedIndirect(BufferHandle handle, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride) override
    {
        const GLBuffer* arguments = indirectBuffer(handle, offset, drawCount, stride,
                sizeof(DrawIndexedIndirectCommand));
        if (!arguments) return;
        const GLPipeline* pipeline = prepareDraw(0, 1);
        if (!pipeline) return;

        const GLBuffer* indices = buffers_.get(handleCast<BufferSlot>(indexBuffer_));
        if (!indices || indices->usage != BufferUsage::Index)
        {
            log("drawIndexedIndirect: no valid index buffer bound");
            return;
        }
        if (indexDirty_)
        {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices->id);
            indexDirty_ = false;
        }
        const GLenum type =
                indices->indexFormat == IndexFormat::UInt32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
        const std::size_t step = stride ? stride : sizeof(DrawIndexedIndirectCommand);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, arguments->id);
#ifdef PRISMA_GLES
        for (std::uint32_t i = 0; i < drawCount; ++i)
            glDrawElementsIndirect(pipeline->topology, type,
                    reinterpret_cast<const void*>(offset + i * step));
#else
        glMultiDrawElementsIndirect(pipeline->topology, type,
                reinterpret_cast<const void*>(static_cast<std::size_t>(offset)),
                static_cast<GLsizei>(drawCount), static_cast<GLsizei>(step));
#endif
    }

    void drawIndirectCount(BufferHandle handle, std::uint32_t offset, BufferHandle count,
            std::uint32_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride) override
    {
        const GLBuffer* counts = countBuffer(count, countOffset);
        const GLBuffer* arguments = counts ? indirectBuffer(handle, offset, maxDrawCount, stride,
                                                     sizeof(DrawIndirectCommand))
                                           : nullptr;
        if (!arguments) return;
        const GLPipeline* pipeline = prepareDraw(0, 1);
        if (!pipeline) return;
#ifndef PRISMA_GLES
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, arguments->id);
        glBindBuffer(GL_PARAMETER_BUFFER, counts->id);
        glMultiDrawArraysIndirectCount(pipeline->topology,
                reinterpret_cast<const void*>(static_cast<std::size_t>(offset)),
                static_cast<GLintptr>(countOffset), static_cast<GLsizei>(maxDrawCount),
                static_cast<GLsizei>(stride ? stride : sizeof(DrawIndirectCommand)));
#endif
    }

    void drawIndexedIndirectCount(BufferHandle handle, std::uint32_t offset, BufferHandle count,
            std::uint32_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride) override
    {
        const GLBuffer* counts = countBuffer(count, countOffset);
        const GLBuffer* arguments = counts ? indirectBuffer(handle, offset, maxDrawCount, stride,
                                                     sizeof(DrawIndexedIndirectCommand))
                                           : nullptr;
        if (!arguments) return;
        const GLPipeline* pipeline = prepareDraw(0, 1);
        if (!pipeline) return;
        const GLBuffer* indices = buffers_.get(handleCast<BufferSlot>(indexBuffer_));
        if (!indices || indices->usage != BufferUsage::Index)
        {
            log("drawIndexedIndirectCount: no valid index buffer bound");
            return;
        }
        if (indexDirty_)
        {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices->id);
            indexDirty_ = false;
        }
#ifndef PRISMA_GLES
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, arguments->id);
        glBindBuffer(GL_PARAMETER_BUFFER, counts->id);
        glMultiDrawElementsIndirectCount(pipeline->topology,
                indices->indexFormat == IndexFormat::UInt32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                reinterpret_cast<const void*>(static_cast<std::size_t>(offset)),
                static_cast<GLintptr>(countOffset), static_cast<GLsizei>(maxDrawCount),
                static_cast<GLsizei>(stride ? stride : sizeof(DrawIndexedIndirectCommand)));
#endif
    }

    void drawMesh(std::uint32_t, std::uint32_t, std::uint32_t) override
    {
        log("drawMesh: mesh shaders need Caps::meshShaders");
    }

    void drawMeshIndirect(BufferHandle, std::uint32_t, std::uint32_t, std::uint32_t) override
    {
        log("drawMeshIndirect: mesh shaders need Caps::meshShaders");
    }

    void drawFeedback(BufferHandle output, std::uint32_t offset, std::uint32_t size,
            std::uint32_t vertexCount) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        const GLPipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(pipeline_));
        GLBuffer* out = buffers_.get(handleCast<BufferSlot>(output));
        if (passActive_ || !pipeline || !pipeline->feedback || !out || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > out->size || vertexCount == 0)
        {
            log("drawFeedback: needs a feedback pipeline, a valid output range and no open render "
                "pass");
            return;
        }
        const GLBuffer* buffers[PipelineDesc::kMaxVertexBuffers] = {};
        for (std::uint32_t i = 0; i < pipeline->vertexBufferCount; ++i)
        {
            buffers[i] = buffers_.get(handleCast<BufferSlot>(vertexBuffers_[i]));
            if (!buffers[i] || buffers[i] == out)
            {
                log("drawFeedback: a vertex buffer the pipeline needs is not bound, or is the "
                    "output");
                return;
            }
            const VertexBufferLayout& layout = pipeline->vertexBuffers[i];
            if (vertexOffsets_[i] + static_cast<std::uint64_t>(vertexCount) * layout.stride >
                    buffers[i]->size)
            {
                log("drawFeedback: vertex range is outside the vertex buffer");
                return;
            }
        }
        state_.useProgram(pipeline->program);
        uploadPushConstants(*pipeline);
        applyVertexInput(*pipeline, buffers);
        state_.bindArrayBuffer(0);
        glBindBuffer(GL_COPY_READ_BUFFER, 0);
        glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
        glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, out->id, offset, size);
        glEnable(GL_RASTERIZER_DISCARD);
        glBeginTransformFeedback(GL_POINTS);
        glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(vertexCount));
        glEndTransformFeedback();
        glDisable(GL_RASTERIZER_DISCARD);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
        markStaged(*out);
    }

    void beginComputePass() override
    {
        if (passActive_ || computeActive_ || !caps_.compute)
        {
            log("beginComputePass: compute not supported, or another pass is still open");
            return;
        }
        computeActive_ = true;
        pipeline_ = PipelineHandle();
    }

    void bindStorageBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) override
    {
        const GLBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->usage != BufferUsage::Storage || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size ||
                slot >= PipelineDesc::kMaxStorageBuffers ||
                offset % caps_.storageBufferOffsetAlignment != 0)
        {
            log("bindStorageBuffer: invalid buffer handle, range, alignment or slot");
            return;
        }
        glBindBufferRange(GL_SHADER_STORAGE_BUFFER, slot, buffer->id, offset, size);
        storageBindings_[slot] = { handle, offset, size };
        if (passActive_) storageUsedInPass_ = true;
    }

    void bindStorageTexture(std::uint32_t slot, TextureHandle handle, std::uint32_t mip,
            StorageAccess access) override
    {
        const GLTexture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (!texture || !(texture->usage & kTextureStorage) || mip >= texture->mipLevels ||
                slot >= ComputePipelineDesc::kMaxStorageTextures)
        {
            log("bindStorageTexture: invalid slot or mip, or the texture was not created with "
                "kTextureStorage");
            return;
        }
        const GLenum mode = access == StorageAccess::Read    ? GL_READ_ONLY
                            : access == StorageAccess::Write ? GL_WRITE_ONLY
                                                             : GL_READ_WRITE;
        glBindImageTexture(slot, texture->id, static_cast<GLint>(mip),
                texture->type != TextureType::Texture2D ? GL_TRUE : GL_FALSE, 0, mode,
                toGLFormat(texture->format).internal);
    }

    void dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) override
    {
        if (!prepareDispatch()) return;
        glDispatchCompute(x, y, z);
        pendingBarriers_ = GL_ALL_BARRIER_BITS;
    }

    void dispatchIndirect(BufferHandle handle, std::uint32_t offset) override
    {
        const GLBuffer* arguments = buffers_.get(handleCast<BufferSlot>(handle));
        if (!arguments ||
                (arguments->usage != BufferUsage::Indirect &&
                        arguments->usage != BufferUsage::Storage) ||
                offset % 4 != 0 ||
                static_cast<std::uint64_t>(offset) + sizeof(DispatchIndirectCommand) >
                        arguments->size)
        {
            log("dispatchIndirect: invalid buffer or offset");
            return;
        }
        if (!prepareDispatch()) return;
        glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER, arguments->id);
        glDispatchComputeIndirect(offset);
        pendingBarriers_ = GL_ALL_BARRIER_BITS;
    }

    void endComputePass() override
    {
        computeActive_ = false;
        restoreMipRanges();
    }

    void endRenderPass() override
    {
        if (!passActive_) return;
        if (occlusionActive_)
        {
            log("endRenderPass: an occlusion query is still open");
            endQuery(openOcclusion_);
        }
        passActive_ = false;
        restoreMipRanges();
        if (storageUsedInPass_ && caps_.compute) pendingBarriers_ = GL_ALL_BARRIER_BITS;
        storageUsedInPass_ = false;
        if (passOffscreen_) resolvePass();

        GLenum attachments[RenderPassDesc::kMaxColorTargets + 1];
        GLsizei count = 0;
        if (passColorStore_ == StoreOp::Discard && !passOffscreen_) attachments[count++] = GL_COLOR;
        for (std::uint32_t i = 0; passOffscreen_ && i < passColorCount_; ++i)
            if (passColorStore_ == StoreOp::Discard || (passTransient_ & (1u << i)))
                attachments[count++] = GL_COLOR_ATTACHMENT0 + i;
        if ((passDepthStore_ == StoreOp::Discard || (passTransient_ & kTransientDepth)) &&
                passHasDepth_)
        {
            if (!passOffscreen_) attachments[count++] = GL_DEPTH;
            else
                attachments[count++] =
                        passStencil_ ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT;
        }
        if (count > 0) glInvalidateFramebuffer(GL_FRAMEBUFFER, count, attachments);
        for (std::size_t i = 0; i < deferredTextures_.size(); ++i) destroy(deferredTextures_[i]);
        deferredTextures_.clear();
    }

#ifndef __EMSCRIPTEN__
    void pushDebugGroup(const char* name) override
    {
        if (!glPushDebugGroup || !glPopDebugGroup || !name) return;
        glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, -1, name);
        ++openGroups_;
    }

    void popDebugGroup() override
    {
        if (!openGroups_) return;
        glPopDebugGroup();
        --openGroups_;
    }
#endif

    void endFrame() override {}

    void present() override
    {
        settleWrites(0);
        leaveSurface();
        if (currentSurface_.valid() || surfacesUsed_)
        {
            makeCurrent(platform_);
            currentSurface_ = SwapchainHandle();
        }
        if (!mainSwapped_) platform_.swapBuffers(platform_.user);
        glFlush();
        mainSwapped_ = false;
        mainDrawn_ = false;
        frameOpen_ = false;
        ++frameNumber_;
    }

    SwapchainHandle createSwapchain(const SwapchainDesc& desc) override
    {
        if (!caps_.multipleWindows || !desc.gl.makeCurrent || !desc.gl.swapBuffers ||
                !desc.gl.framebufferSize)
        {
            log("createSwapchain: several windows are not supported, or platform functions are "
                "missing");
            return SwapchainHandle();
        }
        GLSwapchain swapchain;
        swapchain.platform = desc.gl;
        surfacesUsed_ = true;
        makeCurrent(platform_);
        currentSurface_ = SwapchainHandle();
        return handleCast<SwapchainHandle>(swapchains_.insert(swapchain));
    }

    void destroy(SwapchainHandle handle) override
    {
        const SwapchainSlot slot = handleCast<SwapchainSlot>(handle);
        if (!swapchains_.contains(slot)) return;
        swapchains_.erase(slot);
        makeCurrent(platform_);
        currentSurface_ = SwapchainHandle();
    }

    void leaveSurface()
    {
        GLSwapchain* current = swapchains_.get(handleCast<SwapchainSlot>(currentSurface_));
        if (current && current->drawn)
        {
            current->platform.swapBuffers(current->platform.user);
            current->drawn = false;
        }
        if (!currentSurface_.valid() && mainDrawn_)
        {
            platform_.swapBuffers(platform_.user);
            mainDrawn_ = false;
            mainSwapped_ = true;
        }
    }

    const GLPlatform* useSurface(SwapchainHandle handle, bool draw)
    {
        const GLPlatform* surface = &platform_;
        GLSwapchain* swapchain = nullptr;
        if (handle.valid())
        {
            swapchain = swapchains_.get(handleCast<SwapchainSlot>(handle));
            if (!swapchain) return nullptr;
            surface = &swapchain->platform;
        }
        if (!(currentSurface_ == handle))
        {
            leaveSurface();
            makeCurrent(*surface);
            currentSurface_ = handle;
        }
        if (draw && swapchain) swapchain->drawn = true;
        if (draw && !swapchain) mainDrawn_ = true;
        return surface;
    }

    bool readPixels(const RenderTarget& source, const Rect& rect, void* rgba) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        if (!rgba || !readRows(source, rect, rgba, 0)) return false;
        if (!source.texture.valid())
            flipRows(static_cast<unsigned char*>(rgba), rect.width, rect.height);
        return true;
    }

    ReadbackHandle requestReadback(const RenderTarget& source, const Rect& rect) override
    {
        settleWrites(GL_ALL_BARRIER_BITS);
        const std::uint64_t bytes = static_cast<std::uint64_t>(rect.width) * rect.height * 4;
        if (bytes == 0 || bytes > 0xFFFFFFFFull)
        {
            log("requestReadback: empty or too large rectangle");
            return ReadbackHandle();
        }
        GLReadback readback;
        readback.width = rect.width;
        readback.height = rect.height;
        readback.bytes = static_cast<std::uint32_t>(bytes);
        readback.flip = !source.texture.valid();
        readbackBuffer(readback.bytes, readback);
        if (!readRows(source, rect, nullptr, readback.buffer))
        {
            glDeleteBuffers(1, &readback.buffer);
            return ReadbackHandle();
        }
        readback.sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        glFlush();
        return handleCast<ReadbackHandle>(readbacks_.insert(readback));
    }

    ReadbackHandle requestBufferReadback(BufferHandle sourceHandle, std::uint32_t offset,
            std::uint32_t size) override
    {
        const GLBuffer* source = buffers_.get(handleCast<BufferSlot>(sourceHandle));
        if (passActive_ || !source || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > source->size)
        {
            log("requestBufferReadback: invalid buffer or range, or called inside a render pass");
            return ReadbackHandle();
        }
        // Sending pending writes binds buffers, so before the binding of the target.
        settleWrites(GL_ALL_BARRIER_BITS);
        GLReadback readback;
        readback.bytes = size;
        readbackBuffer(size, readback);
        glBindBuffer(GL_COPY_WRITE_BUFFER, readback.buffer);
        copyFrom(*source, offset, size);
        readback.sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        glFlush();
        return handleCast<ReadbackHandle>(readbacks_.insert(readback));
    }

    bool readBuffer(BufferHandle sourceHandle, std::uint32_t offset, std::uint32_t size,
            void* data) override
    {
        GLBuffer* source = buffers_.get(handleCast<BufferSlot>(sourceHandle));
        if (passActive_ || !source || !data || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > source->size)
        {
            log("readBuffer: invalid buffer or range, or called inside a render pass");
            return false;
        }
        settleWrites(GL_ALL_BARRIER_BITS);
        glBindBuffer(GL_COPY_READ_BUFFER, source->id);
        // Reading a uniform buffer through another target is enough to lose its next update.
        if (source->usage == BufferUsage::Uniform) markStaged(*source);
#ifdef __EMSCRIPTEN__
        glGetBufferSubData(GL_COPY_READ_BUFFER, offset, size, data);
#else
        const void* mapped = glMapBufferRange(GL_COPY_READ_BUFFER, offset, size, GL_MAP_READ_BIT);
        if (!mapped) return false;
        memcpy(data, mapped, size);
        glUnmapBuffer(GL_COPY_READ_BUFFER);
#endif
        return true;
    }

    void copyFrom(const GLBuffer& source, std::uint32_t offset, std::uint32_t size)
    {
        glBindBuffer(GL_COPY_READ_BUFFER, source.id);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, offset, 0, size);
    }

    bool readbackResult(ReadbackHandle handle, void* rgba) override
    {
        GLReadback* readback = readbacks_.get(handleCast<ReadbackSlot>(handle));
        if (!readback || !rgba) return false;
        if (readback->sync)
        {
            const GLenum status = glClientWaitSync(readback->sync, 0, 0);
            if (status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED) return false;
            glDeleteSync(readback->sync);
            readback->sync = nullptr;
        }
        const GLsizeiptr bytes = readback->bytes;
        glBindBuffer(GL_PIXEL_PACK_BUFFER, readback->buffer);
#ifdef __EMSCRIPTEN__
        glGetBufferSubData(GL_PIXEL_PACK_BUFFER, 0, bytes, rgba);
#else
        const void* pixels = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, bytes, GL_MAP_READ_BIT);
        if (!pixels)
        {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            return false;
        }
        memcpy(rgba, pixels, static_cast<std::size_t>(bytes));
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
#endif
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        if (readback->flip && readback->height > 0)
            flipRows(static_cast<unsigned char*>(rgba), readback->width, readback->height);
        return true;
    }

    void destroy(ReadbackHandle handle) override
    {
        const ReadbackSlot slot = handleCast<ReadbackSlot>(handle);
        const GLReadback* readback = readbacks_.get(slot);
        if (!readback) return;
        spareReadbacks_.push_back(*readback);
        readbacks_.erase(slot);
        std::uint64_t bytes = 0;
        for (const GLReadback& spare: spareReadbacks_) bytes += spare.bytes;
        while (spareReadbacks_.size() > kSpareReadbacks || bytes > kSpareReadbackBytes)
        {
            const GLReadback& oldest = spareReadbacks_[0];
            bytes -= oldest.bytes;
            if (oldest.sync) glDeleteSync(oldest.sync);
            glDeleteBuffers(1, &oldest.buffer);
            spareReadbacks_.erase(spareReadbacks_.begin());
        }
    }

    // A spare buffer of this size that the GPU no longer writes, or a new one.
    void readbackBuffer(std::uint32_t bytes, GLReadback& readback)
    {
        for (std::size_t i = 0; i < spareReadbacks_.size(); ++i)
        {
            const GLReadback& spare = spareReadbacks_[i];
            if (spare.bytes != bytes) continue;
            if (spare.sync)
            {
                const GLenum status = glClientWaitSync(spare.sync, 0, 0);
                if (status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED) continue;
                glDeleteSync(spare.sync);
            }
            readback.buffer = spare.buffer;
            spareReadbacks_.erase(spareReadbacks_.begin() + i);
            return;
        }
        glGenBuffers(1, &readback.buffer);
        glBindBuffer(GL_COPY_WRITE_BUFFER, readback.buffer);
        glBufferData(GL_COPY_WRITE_BUFFER, bytes, nullptr, GL_STREAM_READ);
    }

    static void flipRows(unsigned char* pixels, std::uint32_t width, std::uint32_t height)
    {
        const std::size_t rowBytes = static_cast<std::size_t>(width) * 4;
        for (std::uint32_t top = 0, bottom = height - 1; top < bottom; ++top, --bottom)
            for (std::size_t i = 0; i < rowBytes; ++i)
            {
                const unsigned char swapped = pixels[top * rowBytes + i];
                pixels[top * rowBytes + i] = pixels[bottom * rowBytes + i];
                pixels[bottom * rowBytes + i] = swapped;
            }
    }

    bool readRows(const RenderTarget& source, const Rect& rect, void* rgba, GLuint packBuffer)
    {
        if (passActive_ || rect.width == 0 || rect.height == 0 || rect.x < 0 || rect.y < 0)
        {
            log("readPixels: invalid rectangle, or called inside a render pass");
            return false;
        }

        std::uint32_t width = 0;
        std::uint32_t height = 0;
        GLuint temporary = 0;
        if (!source.texture.valid())
        {
            const GLPlatform* surface = useSurface(source.swapchain, false);
            if (!surface)
            {
                log("readPixels: invalid swapchain");
                return false;
            }
            surface->framebufferSize(surface->user, &width, &height);
            state_.bindFramebuffer(0);
        }
        else
        {
            const GLTexture* texture = textures_.get(handleCast<TextureSlot>(source.texture));
            if (!texture || texture->samples > 1 || (texture->usage & kTextureTransient) || 
                    (texture->format != TextureFormat::RGBA8 &&
                            texture->format != TextureFormat::RGBA8Srgb) ||
                    source.mip >= texture->mipLevels ||
                    source.layer >= layerCount(*texture, source.mip))
            {
                log("readPixels: the texture must be RGBA8 and the mip and layer must exist");
                return false;
            }
            width = mipSize(texture->width, source.mip);
            height = mipSize(texture->height, source.mip);
            glGenFramebuffers(1, &temporary);
            state_.bindFramebuffer(temporary);
            attach(GL_COLOR_ATTACHMENT0, *texture, source);
        }

        const bool inside = static_cast<std::uint64_t>(rect.x) + rect.width <= width &&
                            static_cast<std::uint64_t>(rect.y) + rect.height <= height;
        if (inside)
        {
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            if (packBuffer) glBindBuffer(GL_PIXEL_PACK_BUFFER, packBuffer);
            const GLint row = source.texture.valid()
                                      ? rect.y
                                      : static_cast<GLint>(height) -
                                                (rect.y + static_cast<GLint>(rect.height));
            glReadPixels(rect.x, row, static_cast<GLsizei>(rect.width),
                    static_cast<GLsizei>(rect.height), GL_RGBA, GL_UNSIGNED_BYTE,
                    packBuffer ? nullptr : rgba);
            if (packBuffer) glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        }
        else
            log("readPixels: the rectangle is outside the source");

        if (temporary)
        {
            state_.bindFramebuffer(0);
            glDeleteFramebuffers(1, &temporary);
            state_.framebufferDeleted(temporary);
        }
        return inside;
    }

private:
    using BufferSlot = ct::Handle32<GLBuffer>;
    using ShaderSlot = ct::Handle32<GLShader>;
    using PipelineSlot = ct::Handle32<GLPipeline>;
    using TextureSlot = ct::Handle32<GLTexture>;
    using SamplerSlot = ct::Handle32<GLSampler>;
    using QuerySlot = ct::Handle32<GLQuery>;
    using ReadbackSlot = ct::Handle32<GLReadback>;
    using SwapchainSlot = ct::Handle32<GLSwapchain>;

    static void writeTimestamp(GLuint id)
    {
#ifdef PRISMA_GLES
        glQueryCounterEXT(id, kTimestamp);
#else
        glQueryCounter(id, kTimestamp);
#endif
    }

    static std::uint64_t readTimestamp(GLuint id)
    {
        GLuint64 value = 0;
#ifdef PRISMA_GLES
        glGetQueryObjectui64vEXT(id, GL_QUERY_RESULT, &value);
#else
        glGetQueryObjectui64v(id, GL_QUERY_RESULT, &value);
#endif
        return value;
    }

    static bool framebufferUses(const GLFramebuffer& framebuffer, std::uint32_t texture)
    {
        if (framebuffer.depth.texture == texture) return true;
        for (std::uint32_t i = 0; i < framebuffer.colorCount; ++i)
            if (framebuffer.colors[i].texture == texture) return true;
        return false;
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

    static void hashText(const char* text, std::uint64_t* hash)
    {
        GLContentHash content;
        content.add(text, strlen(text));
        hash[0] = content.first;
        hash[1] = content.second;
    }

    GLBlobKey blobKey(const GLProgramKey& key) const
    {
        GLContentHash content = driverHash_;
        content.add(key.bytes.data(), key.bytes.size());
        GLBlobKey blob;
        blob.hash[0] = content.first;
        blob.hash[1] = content.second;
        return blob;
    }

    GLProgramKey computeKey(const ComputePipelineDesc& desc, const GLShader& shader) const
    {
        GLProgramKey key;
        key.add(shader.textHash, sizeof shader.textHash);
        const auto names = [&key](const auto* bindings, std::uint32_t count)
        {
            key.add(&count, sizeof count);
            for (std::uint32_t i = 0; i < count; ++i)
            {
                key.add(&bindings[i].slot, sizeof bindings[i].slot);
                key.addName(bindings[i].name);
            }
        };
        names(desc.uniformBlocks, desc.uniformBlockCount);
        names(desc.textures, desc.textureCount);
        names(desc.storageBuffers, desc.storageBufferCount);
        names(desc.storageTextures, desc.storageTextureCount);
        key.add(&desc.specializationConstantCount, sizeof desc.specializationConstantCount);
        for (std::uint32_t i = 0; i < desc.specializationConstantCount; ++i)
        {
            key.add(&desc.specializationConstants[i].id, sizeof desc.specializationConstants[i].id);
            key.add(&desc.specializationConstants[i].u, sizeof desc.specializationConstants[i].u);
        }
        return key;
    }

    // Errors left by earlier calls, of the driver or of the application, so that the next
    // glGetError answers for the call that follows.
    static void clearErrors()
    {
        for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i)
        {
        }
    }

    void retrievable(GLuint program)
    {
#ifndef __EMSCRIPTEN__
        if (programBinaries_ && blobs_.insert)
            glProgramParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
#else
        (void) program;
#endif
    }

    // A program linked in an earlier run, or 0 when there is none or the driver no longer takes
    // it (after a driver update, for one).
    GLuint loadProgram(const GLBlobKey& key)
    {
#ifndef __EMSCRIPTEN__
        if (blobBuffer_.size() < 65536) blobBuffer_.resize(65536);
        std::size_t size = blobs_.retrieve(blobs_.user, &key, sizeof key, blobBuffer_.data(),
                blobBuffer_.size());
        if (size > blobBuffer_.size())
        {
            blobBuffer_.resize(size);
            size = blobs_.retrieve(blobs_.user, &key, sizeof key, blobBuffer_.data(), size);
        }
        if (size <= sizeof(GLenum) || size > blobBuffer_.size()) return 0;
        GLenum format;
        memcpy(&format, blobBuffer_.data(), sizeof format);
        clearErrors();
        const GLuint program = glCreateProgram();
        glProgramBinary(program, format, blobBuffer_.data() + sizeof format,
                static_cast<GLsizei>(size - sizeof format));
        const GLenum error = glGetError();
        GLint linked = GL_FALSE;
        if (error == GL_NO_ERROR) glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked) return program;
        glDeleteProgram(program);
#else
        (void) key;
#endif
        return 0;
    }

    void storeProgram(const GLBlobKey& key, GLuint program)
    {
#ifndef __EMSCRIPTEN__
        GLint length = 0;
        glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &length);
        if (length <= 0) return;
        const std::size_t size = sizeof(GLenum) + static_cast<std::size_t>(length);
        if (blobBuffer_.size() < size) blobBuffer_.resize(size);
        GLenum format = 0;
        clearErrors();
        glGetProgramBinary(program, length, &length, &format, blobBuffer_.data() + sizeof format);
        if (glGetError() != GL_NO_ERROR || length <= 0) return;
        memcpy(blobBuffer_.data(), &format, sizeof format);
        blobs_.insert(blobs_.user, &key, sizeof key, blobBuffer_.data(),
                sizeof format + static_cast<std::size_t>(length));
#else
        (void) key;
        (void) program;
#endif
    }

    void detachShaders(GLuint program, bool logErrors)
    {
        GLuint shaders[5];
        GLsizei count = 0;
        glGetAttachedShaders(program, 5, &count, shaders);
        for (GLsizei i = 0; i < count; ++i)
        {
            if (logErrors) logCompileError(shaders[i]);
            glDetachShader(program, shaders[i]);
        }
    }

    static void keepText(ct::Vector<char>& text, const char* source)
    {
        const std::size_t length = strlen(source) + 1;
        text.resize(length);
        memcpy(text.data(), source, length);
    }

    GLuint compileShader(GLenum type, const char* source, const char* name, bool wait = true)
    {
        return compileShader(type, 1, &source, nullptr, name, wait);
    }

    // Asks only when a link failed: the answer waits for the compile.
    void reportShader(const GLShader& shader, const char* pipeline)
    {
        for (const GLuint id: { shader.id, shader.innerId })
        {
            if (!id) continue;
            GLint compiled = GL_FALSE;
            glGetShaderiv(id, GL_COMPILE_STATUS, &compiled);
            if (compiled) continue;
            char message[1200];
            int used = snprintf(message, sizeof message, "shader '%s' of pipeline '%s': ",
                    shader.name, pipeline ? pipeline : "");
            if (used < 0 || used > 200) used = 200;
            glGetShaderInfoLog(id, static_cast<GLsizei>(sizeof message) - used, nullptr,
                    message + used);
            log(message);
        }
    }

    // The shader compiled again with the pipeline's values for its constant_id constants, defined
    // after the #version line ahead of the defaults the cross compiler wrote; the plain shader when
    // none of the values is for it, 0 when the compile fails.
    GLuint specializeShader(const GLShader& shader, bool inner,
            const SpecializationConstant* constants, std::uint32_t count, const char* name,
            bool wait = true)
    {
        const GLuint plain = inner ? shader.innerId : shader.id;
        const ct::Vector<char>& text = inner ? shader.innerSource : shader.source;
        if (count == 0 || text.empty()) return plain;
        char defines[kMaxSpecializationConstants * 64];
        int used = 0;
        for (std::uint32_t i = 0; i < count; ++i)
            for (std::uint32_t j = 0; j < shader.bindingCount; ++j)
            {
                const GLBinding& binding = shader.bindings[j];
                if (binding.kind < BindingKind::SpecFloat || binding.slot != constants[i].id)
                    continue;
                char value[32];
                specializationText(binding.kind, constants[i], value);
                used += snprintf(defines + used, sizeof(defines) - static_cast<std::size_t>(used),
                        "#define SPIRV_CROSS_CONSTANT_ID_%u %s\n", constants[i].id, value);
                break;
            }
        if (used == 0) return plain;
        const char* source = text.data();
        const char* line = strchr(source, '\n');
        const char* rest = line ? line + 1 : source + strlen(source);
        const char* parts[3] = { source, defines, rest };
        const GLint lengths[3] = { static_cast<GLint>(rest - source), used, -1 };
        return compileShader(toGLShaderType(shader.stage), 3, parts, lengths, name, wait);
    }

    static void specializationText(BindingKind kind, const SpecializationConstant& constant,
            char (&text)[32])
    {
        switch (kind)
        {
            case BindingKind::SpecFloat:
                if ((constant.u & 0x7F800000u) == 0x7F800000u)
                    snprintf(text, sizeof(text), "uintBitsToFloat(0x%08Xu)", constant.u);
                else
                {
                    snprintf(text, sizeof(text), "%.9g", static_cast<double>(constant.f));
                    if (!strpbrk(text, ".eE")) strcat(text, ".0");
                }
                break;
            case BindingKind::SpecInt:
                if (constant.i == INT32_MIN) strcpy(text, "(-2147483647 - 1)");
                else
                    snprintf(text, sizeof(text), "%d", constant.i);
                break;
            case BindingKind::SpecUInt:
                snprintf(text, sizeof(text), "%uu", constant.u);
                break;
            default:
                strcpy(text, constant.u ? "true" : "false");
                break;
        }
    }

    bool logCompileError(GLuint shader)
    {
        GLint compiled = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled) return false;
        char message[1024];
        glGetShaderInfoLog(shader, sizeof(message), nullptr, message);
        log(message);
        return true;
    }

    // Without wait a failure only shows when the program is linked.
    GLuint compileShader(GLenum type, GLsizei count, const char** parts, const GLint* lengths,
            const char* name, bool wait = true)
    {
        const GLuint id = glCreateShader(type);
        label(GL_SHADER, id, name);
        glShaderSource(id, count, parts, lengths);
        glCompileShader(id);
        if (!wait || !logCompileError(id)) return id;
        glDeleteShader(id);
        return 0;
    }

    bool mapStorageTexture(GLuint program, const char* name, std::uint32_t slot, bool required)
    {
        const GLint location = glGetUniformLocation(program, name);
        if (location < 0)
        {
            if (required) log("createComputePipeline: storage texture not found in the shader");
            return true;
        }
#ifdef PRISMA_GLES
        GLint unit = -1;
        glGetUniformiv(program, location, &unit);
        if (unit != static_cast<GLint>(slot))
        {
            log("createComputePipeline: on OpenGL ES a storage texture must declare "
                "layout(binding = slot)");
            return false;
        }
#else
        glUniform1i(location, static_cast<GLint>(slot));
#endif
        return true;
    }

    bool applyBindings(GLPipeline& pipeline, const GLShader& shader)
    {
        const GLuint program = pipeline.program;
        pushProgram_ = 0;
        if (shader.bindingCount == 0) return true;
        state_.useProgram(program);
        for (std::uint32_t i = 0; i < shader.bindingCount; ++i)
        {
            const GLBinding& binding = shader.bindings[i];
            switch (binding.kind)
            {
                case BindingKind::UniformBlock:
                {
                    const GLuint index = glGetUniformBlockIndex(program, binding.name);
                    if (index != GL_INVALID_INDEX)
                        glUniformBlockBinding(program, index, binding.slot);
                    break;
                }
                case BindingKind::Texture:
                {
                    const GLint location = glGetUniformLocation(program, binding.name);
                    if (location >= 0) glUniform1i(location, static_cast<GLint>(binding.slot));
                    break;
                }
                case BindingKind::StorageBuffer:
                {
                    StorageBinding block;
                    block.name = binding.name;
                    block.slot = binding.slot;
                    if (!caps_.compute || !mapStorageBuffers(program, &block, 1, false))
                        return false;
                    break;
                }
                case BindingKind::StorageTexture:
                    if (!caps_.compute ||
                            !mapStorageTexture(program, binding.name, binding.slot, false))
                        return false;
                    break;
                case BindingKind::SpecFloat:
                case BindingKind::SpecInt:
                case BindingKind::SpecUInt:
                case BindingKind::SpecBool:
                case BindingKind::Bindless:
                case BindingKind::AccelerationStructure:
                    break;
                case BindingKind::PushFloat:
                case BindingKind::PushInt:
                case BindingKind::PushUInt:
                {
                    const GLint location = glGetUniformLocation(program, binding.name);
                    bool known = location < 0;
                    for (std::uint32_t j = 0; j < pipeline.pushCount && !known; ++j)
                        known = pipeline.pushLocations[j] == location;
                    if (known || pipeline.pushCount >= kMaxGLPushConstants) break;
                    pipeline.pushLocations[pipeline.pushCount] = location;
                    pipeline.pushSlots[pipeline.pushCount] =
                            static_cast<std::uint8_t>(binding.slot);
                    pipeline.pushKinds[pipeline.pushCount] = binding.kind;
                    ++pipeline.pushCount;
                    break;
                }
            }
        }
        return true;
    }

    bool mapStorageBuffers(GLuint program, const StorageBinding* blocks, std::uint32_t count,
            bool required)
    {
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const GLuint index =
                    glGetProgramResourceIndex(program, GL_SHADER_STORAGE_BLOCK, blocks[i].name);
            if (index == GL_INVALID_INDEX)
            {
                if (required) log("createPipeline: storage block not found in the shaders");
                continue;
            }
#ifdef PRISMA_GLES
            const GLenum property = GL_BUFFER_BINDING;
            GLint binding = -1;
            glGetProgramResourceiv(program, GL_SHADER_STORAGE_BLOCK, index, 1, &property, 1,
                    nullptr, &binding);
            if (binding != static_cast<GLint>(blocks[i].slot))
            {
                log("createPipeline: on OpenGL ES a storage block must declare "
                    "layout(binding = slot)");
                return false;
            }
#else
            glShaderStorageBlockBinding(program, index, blocks[i].slot);
#endif
        }
        return true;
    }

    const GLBuffer* indirectBuffer(BufferHandle handle, std::uint32_t offset,
            std::uint32_t drawCount, std::uint32_t stride, std::uint32_t commandSize)
    {
        const GLBuffer* arguments = buffers_.get(handleCast<BufferSlot>(handle));
        const bool usable = caps_.indirectDraw && arguments &&
                            (arguments->usage == BufferUsage::Indirect ||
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

    const GLBuffer* countBuffer(BufferHandle handle, std::uint32_t offset)
    {
        const GLBuffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!caps_.indirectCount || !buffer ||
                (buffer->usage != BufferUsage::Indirect && buffer->usage != BufferUsage::Storage) ||
                offset % 4 != 0 || static_cast<std::uint64_t>(offset) + 4 > buffer->size)
        {
            log("drawIndirectCount: not supported, or invalid count buffer or offset");
            return nullptr;
        }
        return buffer;
    }

    const GLPipeline* prepareDispatch()
    {
        settleWrites(kShaderReadBarriers);
        const GLPipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(pipeline_));
        if (!computeActive_ || !pipeline || !pipeline->compute)
        {
            log("dispatch: no active compute pass or no compute pipeline bound in this pass");
            return nullptr;
        }
        state_.useProgram(pipeline->program);
        uploadPushConstants(*pipeline);
        return pipeline;
    }

    static bool hasExtension(const char* name)
    {
        GLint count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        for (GLint i = 0; i < count; ++i)
        {
            const char* extension = reinterpret_cast<const char*>(
                    glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            if (!extension) continue;
            if (strcmp(extension, name) == 0) return true;
            if (strncmp(extension, "GL_", 3) == 0 && strcmp(extension + 3, name) == 0) return true;
        }
        return false;
    }

    void uploadLevel(const GLTexture& texture, std::uint32_t mip, std::uint32_t layer,
            const void* data)
    {
        const bool volume = texture.type == TextureType::Texture3D;
        upload(texture, mip, volume ? 0 : layer, 0, 0, mipSize(texture.width, mip),
                mipSize(texture.height, mip), volume ? mipSize(texture.depth, mip) : 1, data);
    }

    void upload(const GLTexture& texture, std::uint32_t mip, std::uint32_t layer, std::uint32_t x,
            std::uint32_t y, std::uint32_t regionWidth, std::uint32_t regionHeight,
            std::uint32_t slices, const void* data)
    {
        const GLFormat format = toGLFormat(texture.format);
        const bool compressed = isCompressedFormat(texture.format);
        const bool flat =
                texture.type == TextureType::Texture2D || texture.type == TextureType::TextureCube;
        const GLenum target = texture.type == TextureType::TextureCube
                                      ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + layer
                                      : texture.target;
        const GLsizei bytes = static_cast<GLsizei>(
                levelBytes(texture.format, regionWidth, regionHeight) * slices);
        const GLint level = static_cast<GLint>(mip);
        const GLint left = static_cast<GLint>(x);
        const GLint bottom = static_cast<GLint>(y);
        const GLint front = static_cast<GLint>(layer);
        const GLsizei width = static_cast<GLsizei>(regionWidth);
        const GLsizei height = static_cast<GLsizei>(regionHeight);
        const GLsizei depth = static_cast<GLsizei>(slices);

        bindForEdit(texture);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        if (flat && compressed)
            glCompressedTexSubImage2D(target, level, left, bottom, width, height, format.internal,
                    bytes, data);
        else if (flat)
            glTexSubImage2D(target, level, left, bottom, width, height, format.format, format.type,
                    data);
        else if (compressed)
            glCompressedTexSubImage3D(target, level, left, bottom, front, width, height, depth,
                    format.internal, bytes, data);
        else
            glTexSubImage3D(target, level, left, bottom, front, width, height, depth, format.format,
                    format.type, data);
    }

    const GLFramebuffer* findFramebuffer(const RenderPassDesc& desc) const
    {
        for (std::size_t i = 0; i < framebuffers_.size(); ++i)
        {
            const GLFramebuffer& framebuffer = framebuffers_[i];
            if (framebuffer.colorCount != desc.colorCount ||
                    !sameAttachment(framebuffer.depth, desc.depth))
                continue;
            bool same = true;
            for (std::uint32_t c = 0; c < desc.colorCount; ++c)
                if (!sameAttachment(framebuffer.colors[c], desc.colors[c])) same = false;
            if (same) return &framebuffer;
        }
        return nullptr;
    }

    const GLTexture* attachable(const RenderTarget& target, bool depth) const
    {
        const GLTexture* texture = textures_.get(handleCast<TextureSlot>(target.texture));
        if (!texture || !(texture->usage & kTextureRenderTarget) ||
                isDepthFormat(texture->format) != depth || target.mip >= texture->mipLevels ||
                target.layer >= layerCount(*texture, target.mip))
            return nullptr;
        return texture;
    }

    bool prepareResolves(const RenderPassDesc& desc, const GLFramebuffer& pass)
    {
        passFramebuffer_ = pass.id;
        depthResolve_ = 0;
        for (std::uint32_t i = 0; i < RenderPassDesc::kMaxColorTargets; ++i) colorResolves_[i] = 0;
        for (std::uint32_t i = 0; i <= desc.colorCount; ++i)
        {
            const bool isDepth = i == desc.colorCount;
            const RenderTarget& target = isDepth ? desc.depthResolve : desc.resolves[i];
            if (!target.texture.valid()) continue;

            const GLTexture* texture = attachable(target, isDepth);
            const TextureFormat format = isDepth ? pass.formats.depth : pass.formats.colors[i];
            if (!texture || pass.formats.samples < 2 || texture->samples != 1 ||
                    texture->format != format ||
                    mipSize(texture->width, target.mip) != pass.width ||
                    mipSize(texture->height, target.mip) != pass.height)
                return false;

            RenderPassDesc single;
            if (isDepth) single.depth = target;
            else
            {
                single.colors[0] = target;
                single.colorCount = 1;
            }
            const GLFramebuffer* framebuffer = findFramebuffer(single);
            if (!framebuffer) framebuffer = createFramebuffer(single);
            if (!framebuffer) return false;
            if (isDepth) depthResolve_ = framebuffer->id;
            else
                colorResolves_[i] = framebuffer->id;
        }
        return true;
    }

    void resolvePass()
    {
        bool any = depthResolve_ != 0;
        for (std::uint32_t i = 0; i < passColorCount_; ++i) any = any || colorResolves_[i] != 0;
        if (!any) return;

        state_.scissorTest(false);
        writeAllColors();
        state_.depthMask(true);
        state_.stencilWriteMask(0xFF);
        const GLint width = static_cast<GLint>(passWidth_);
        const GLint height = static_cast<GLint>(passHeight_);
        for (std::uint32_t i = 0; i < passColorCount_; ++i)
        {
            if (!colorResolves_[i]) continue;
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, colorResolves_[i]);
            glReadBuffer(GL_COLOR_ATTACHMENT0 + i);
            glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT,
                    GL_NEAREST);
        }
        if (depthResolve_)
        {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depthResolve_);
            glBlitFramebuffer(0, 0, width, height, 0, 0, width, height,
                    passStencil_ ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT
                                 : GL_DEPTH_BUFFER_BIT,
                    GL_NEAREST);
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, passFramebuffer_);
    }

    // every layer of a texture at once; WebGL has no such call
    static void attachWhole(GLenum point, GLuint texture)
    {
#ifdef __EMSCRIPTEN__
        (void) point;
        (void) texture;
#else
        glFramebufferTexture(GL_FRAMEBUFFER, point, texture, 0);
#endif
    }

    static void attach(GLenum point, const GLTexture& texture, const RenderTarget& target)
    {
        if (texture.target == GL_RENDERBUFFER)
        {
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, point, GL_RENDERBUFFER, texture.id);
            return;
        }
        const GLint mip = static_cast<GLint>(target.mip);
        switch (texture.type)
        {
            case TextureType::Texture2D:
                glFramebufferTexture2D(GL_FRAMEBUFFER, point, texture.target, texture.id, mip);
                break;
            case TextureType::TextureCube:
                glFramebufferTexture2D(GL_FRAMEBUFFER, point,
                        GL_TEXTURE_CUBE_MAP_POSITIVE_X + target.layer, texture.id, mip);
                break;
            case TextureType::Texture2DArray:
            case TextureType::Texture3D:
            case TextureType::TextureCubeArray:
                glFramebufferTextureLayer(GL_FRAMEBUFFER, point, texture.id, mip,
                        static_cast<GLint>(target.layer));
                break;
        }
    }

    const GLFramebuffer* createFramebuffer(const RenderPassDesc& desc)
    {
        if (desc.colorCount > RenderPassDesc::kMaxColorTargets ||
                desc.colorCount > caps_.maxColorTargets)
            return nullptr;

        GLFramebuffer framebuffer;
        framebuffer.colorCount = desc.colorCount;
        framebuffer.formats.window = false;
        framebuffer.formats.colorCount = desc.colorCount;

        const GLTexture* colors[RenderPassDesc::kMaxColorTargets] = {};
        for (std::uint32_t i = 0; i < desc.colorCount; ++i)
        {
            colors[i] = attachable(desc.colors[i], false);
            if (!colors[i] || (i > 0 && colors[i]->samples != colors[0]->samples)) return nullptr;
            framebuffer.formats.samples = colors[i]->samples;
            framebuffer.colors[i].texture = desc.colors[i].texture.bits();
            framebuffer.colors[i].mip = desc.colors[i].mip;
            framebuffer.colors[i].layer = desc.colors[i].layer;
            framebuffer.formats.colors[i] = colors[i]->format;
            const std::uint32_t width = mipSize(colors[i]->width, desc.colors[i].mip);
            const std::uint32_t height = mipSize(colors[i]->height, desc.colors[i].mip);
            if (i > 0 && (width != framebuffer.width || height != framebuffer.height))
                return nullptr;
            framebuffer.width = width;
            framebuffer.height = height;
        }

        const GLTexture* depth = nullptr;
        if (desc.depth.texture.valid())
        {
            depth = attachable(desc.depth, true);
            if (!depth || (desc.colorCount > 0 && depth->samples != colors[0]->samples))
                return nullptr;
            framebuffer.formats.samples = depth->samples;
            framebuffer.depth.texture = desc.depth.texture.bits();
            framebuffer.depth.mip = desc.depth.mip;
            framebuffer.depth.layer = desc.depth.layer;
            const std::uint32_t width = mipSize(depth->width, desc.depth.mip);
            const std::uint32_t height = mipSize(depth->height, desc.depth.mip);
            if (desc.colorCount > 0 && (width != framebuffer.width || height != framebuffer.height))
                return nullptr;
            framebuffer.width = width;
            framebuffer.height = height;
            framebuffer.stencil = depth->format == TextureFormat::Depth24Stencil8;
            framebuffer.formats.depth = depth->format;
        }

        glGenFramebuffers(1, &framebuffer.id);
        state_.bindFramebuffer(framebuffer.id);
        GLenum drawBuffers[RenderPassDesc::kMaxColorTargets] = { GL_NONE, GL_NONE, GL_NONE,
            GL_NONE };
        for (std::uint32_t i = 0; i < desc.colorCount; ++i)
        {
            attach(GL_COLOR_ATTACHMENT0 + i, *colors[i], desc.colors[i]);
            drawBuffers[i] = GL_COLOR_ATTACHMENT0 + i;
        }
        if (depth)
            attach(framebuffer.stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, *depth,
                    desc.depth);
        glDrawBuffers(desc.colorCount > 0 ? static_cast<GLsizei>(desc.colorCount) : 1, drawBuffers);

        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            state_.bindFramebuffer(0);
            glDeleteFramebuffers(1, &framebuffer.id);
            state_.framebufferDeleted(framebuffer.id);
            return nullptr;
        }
        framebuffers_.push_back(framebuffer);
        return &framebuffers_[framebuffers_.size() - 1];
    }

    // discard: the rest of the contents is not kept.
    void rotateStreamBuffer(GLBuffer* buffer, std::uint32_t offset, std::uint32_t size,
            bool discard = false)
    {
        const std::uint32_t next = (buffer->current + 1) % GLBuffer::kVersions;
        const std::uint32_t end = offset + size;
        const bool whole = discard || (offset == 0 && size == buffer->size);
        const bool created = buffer->versions[next] == 0;
        if (created)
        {
            glGenBuffers(1, &buffer->versions[next]);
            usedBytes_ += buffer->size;
        }
        if (created || whole)
        {
            GLenum target = GL_COPY_WRITE_BUFFER;
            if (buffer->usage == BufferUsage::Index)
            {
                state_.bindVertexArray(scratchVertexArray_);
                target = GL_ELEMENT_ARRAY_BUFFER;
            }
            glBindBuffer(target, buffer->versions[next]);
            glBufferData(target, buffer->size, nullptr, GL_STREAM_DRAW);
        }
        if (created || whole) buffer->staged &= static_cast<std::uint8_t>(~(1u << next));
        if (!whole && (offset > 0 || end < buffer->writtenEnd))
            buffer->staged |= static_cast<std::uint8_t>(1u << next);
        glBindBuffer(GL_COPY_WRITE_BUFFER, buffer->versions[next]);
        if (!whole)
        {
            glBindBuffer(GL_COPY_READ_BUFFER, buffer->versions[buffer->current]);
            if (offset > 0)
                glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0, offset);
            if (end < buffer->writtenEnd)
                glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, end, end,
                        buffer->writtenEnd - end);
        }
        buffer->current = next;
        buffer->id = buffer->versions[next];
        buffer->updatedFrame = frameNumber_;
        rebindRotated(buffer);
    }

    void rebindRotated(const GLBuffer* buffer)
    {
        for (std::uint32_t slot = 0; slot < GLState::kMaxUniformSlots; ++slot)
        {
            const RangeBinding& binding = uniformBindings_[slot];
            if (binding.buffer.valid() &&
                    buffers_.get(handleCast<BufferSlot>(binding.buffer)) == buffer)
                state_.bindUniformBufferRange(slot, buffer->id, binding.offset, binding.size);
        }
        for (std::uint32_t slot = 0; slot < PipelineDesc::kMaxStorageBuffers; ++slot)
        {
            const RangeBinding& binding = storageBindings_[slot];
            if (binding.buffer.valid() &&
                    buffers_.get(handleCast<BufferSlot>(binding.buffer)) == buffer)
                glBindBufferRange(GL_SHADER_STORAGE_BUFFER, slot, buffer->id, binding.offset,
                        binding.size);
        }
        vertexDirty_ = true;
        indexDirty_ = true;
    }

#ifndef PRISMA_GLES
    GLuint mipView(GLTexture& texture, std::uint32_t mip)
    {
        if (texture.mipViews[mip]) return texture.mipViews[mip];
        const std::uint32_t layers =
                texture.type == TextureType::Texture3D ? 1 : layerCount(texture, 0);
        glGenTextures(1, &texture.mipViews[mip]);
        glTextureView(texture.mipViews[mip], texture.target, texture.id,
                toGLFormat(texture.format).internal, mip, 1, 0, layers);
        return texture.mipViews[mip];
    }
#endif

    void markStaged(GLBuffer& buffer)
    {
        buffer.staged |= static_cast<std::uint8_t>(1u << buffer.current);
    }

    // Some drivers lose a glBufferSubData on storage that a copy or a shader wrote, or that was
    // bound or read through another target. Such storage is written with a copy.
    void writeData(GLBuffer& buffer, std::uint32_t offset, const void* data, std::uint32_t size)
    {
        if (!(buffer.staged & (1u << buffer.current)))
        {
            const GLenum target = bindForEdit(buffer);
            glBufferSubData(target, offset, size, data);
            return;
        }
        // WebGL copies index data only between index buffers.
        const bool index = buffer.usage == BufferUsage::Index;
        GLuint& staging = staging_[index ? 1 : 0];
        if (!staging)
        {
            glGenBuffers(1, &staging);
            if (index)
            {
                state_.bindVertexArray(scratchVertexArray_);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, staging);
            }
        }
        glBindBuffer(GL_COPY_READ_BUFFER, staging);
        // New storage each time: a copy still in flight keeps the old one.
        glBufferData(GL_COPY_READ_BUFFER, size, data, GL_STREAM_DRAW);
        glBindBuffer(GL_COPY_WRITE_BUFFER, buffer.id);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, offset, size);
    }

    // Shader writes are made visible lazily: a dispatch, or a pass that wrote storage, leaves
    // every barrier pending, and each later use issues only the bits it reads through.
    void sendWrites(GLBuffer& buffer)
    {
        if (!buffer.writes.size()) return;
        writeData(buffer, buffer.writeOffset, buffer.writes.data(),
                static_cast<std::uint32_t>(buffer.writes.size()));
        buffer.writes.clear();
    }

    void settleWrites(GLbitfield uses)
    {
        if (writtenBuffers_.size())
        {
            for (std::size_t i = 0; i < writtenBuffers_.size(); ++i)
                if (GLBuffer* buffer = buffers_.get(writtenBuffers_[i])) sendWrites(*buffer);
            writtenBuffers_.clear();
        }
        settleBarriers(uses);
    }

    void settleBarriers(GLbitfield uses)
    {
        if (!(pendingBarriers_ & uses)) return;
        // What is left of GL_ALL_BARRIER_BITS has undefined bits, and GL refuses the whole call.
        const GLbitfield bits = uses == GL_ALL_BARRIER_BITS ? uses : pendingBarriers_ & uses;
        glMemoryBarrier(bits);
        pendingBarriers_ &= ~bits;
    }

    void restoreMipRange(const GLTexture& texture)
    {
        if (!texture.mipRestricted) return;
        texture.mipRestricted = false;
        state_.bindTexture(editUnit_, texture.target, texture.id);
        state_.activeTexture(editUnit_);
        glTexParameteri(texture.target, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(texture.target, GL_TEXTURE_MAX_LEVEL,
                static_cast<GLint>(texture.mipLevels - 1));
    }

    void restoreMipRanges()
    {
        for (std::size_t i = 0; i < restrictedTextures_.size(); ++i)
        {
            const GLTexture* texture =
                    textures_.get(handleCast<TextureSlot>(restrictedTextures_[i]));
            if (texture) restoreMipRange(*texture);
        }
        restrictedTextures_.clear();
    }

    // The driver picks glGenerateMipmap's filter; linear blits match the Vulkan backend.
    void buildMipmaps(const GLTexture& texture)
    {
        if (texture.type == TextureType::Texture3D || !blitMipmaps(texture))
            glGenerateMipmap(texture.target);
    }

    // False when the format cannot be attached to a framebuffer.
    bool blitMipmaps(const GLTexture& texture)
    {
        GLint passBinding = 0;
        bool passScissor = false;
        if (passActive_)
        {
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &passBinding);
            passScissor = glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE;
        }
        if (!copyFramebuffers_[0]) glGenFramebuffers(2, copyFramebuffers_);
        state_.scissorTest(false);
        state_.framebufferSrgb(true);

        bool complete = true;
        for (std::uint32_t mip = 1; mip < texture.mipLevels && complete; ++mip)
        {
            const GLint width = static_cast<GLint>(mipSize(texture.width, mip - 1));
            const GLint height = static_cast<GLint>(mipSize(texture.height, mip - 1));
            const GLint outWidth = static_cast<GLint>(mipSize(texture.width, mip));
            const GLint outHeight = static_cast<GLint>(mipSize(texture.height, mip));
            const std::uint32_t layers = layerCount(texture, mip);
            for (std::uint32_t layer = 0; layer < layers && complete; ++layer)
            {
                RenderTarget target;
                target.layer = layer;
                target.mip = mip - 1;
                state_.bindFramebuffer(copyFramebuffers_[0]);
                attach(GL_COLOR_ATTACHMENT0, texture, target);
                target.mip = mip;
                state_.bindFramebuffer(copyFramebuffers_[1]);
                attach(GL_COLOR_ATTACHMENT0, texture, target);
                complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
                if (!complete) break;
                glBindFramebuffer(GL_READ_FRAMEBUFFER, copyFramebuffers_[0]);
                glBlitFramebuffer(0, 0, width, height, 0, 0, outWidth, outHeight,
                        GL_COLOR_BUFFER_BIT, GL_LINEAR);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, copyFramebuffers_[1]);
            }
        }
        for (GLuint framebuffer: copyFramebuffers_)
        {
            state_.bindFramebuffer(framebuffer);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        }
        if (passActive_)
        {
            state_.bindFramebuffer(static_cast<GLuint>(passBinding));
            state_.framebufferSrgb(passOffscreen_);
            state_.scissorTest(passScissor);
        }
        return complete;
    }

    void bindForEdit(const GLTexture& texture)
    {
        restoreMipRange(texture);
        state_.bindTexture(editUnit_, texture.target, texture.id);
        state_.activeTexture(editUnit_);
    }

    GLenum bindForEdit(const GLBuffer& buffer)
    {
        switch (buffer.usage)
        {
            case BufferUsage::Vertex:
                state_.bindArrayBuffer(buffer.id);
                return GL_ARRAY_BUFFER;
            case BufferUsage::Index:
                state_.bindVertexArray(scratchVertexArray_);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer.id);
                return GL_ELEMENT_ARRAY_BUFFER;
            case BufferUsage::Uniform:
                state_.bindUniformBuffer(buffer.id);
                return GL_UNIFORM_BUFFER;
            case BufferUsage::Storage:
            case BufferUsage::Indirect:
                glBindBuffer(GL_COPY_WRITE_BUFFER, buffer.id);
                return GL_COPY_WRITE_BUFFER;
        }
        return GL_ARRAY_BUFFER;
    }

    void writeAllColors()
    {
        state_.colorMask(kColorAll);
        independentKnown_ = 0;
    }

    void applyIndependentBlend(const GLPipeline& pipeline)
    {
        state_.invalidateBlend();
        const std::uint32_t count = passFormats_.window ? 1 : passFormats_.colorCount;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const GLBlendTarget& target = pipeline.targetBlend[i];
            GLBlendTarget& cached = independentCache_[i];
            const bool known = i < independentKnown_;
            if (!known || cached.blend != target.blend)
            {
                if (target.blend) glEnablei(GL_BLEND, i);
                else
                    glDisablei(GL_BLEND, i);
                cached.blend = target.blend;
            }
            if (!known || (target.blend && memcmp(cached.func, target.func, sizeof(target.func))))
            {
                glBlendFuncSeparatei(i, target.func[0], target.func[1], target.func[2],
                        target.func[3]);
                memcpy(cached.func, target.func, sizeof(target.func));
            }
            if (!known || (target.blend && memcmp(cached.equation, target.equation,
                                                   sizeof(target.equation))))
            {
                glBlendEquationSeparatei(i, target.equation[0], target.equation[1]);
                memcpy(cached.equation, target.equation, sizeof(target.equation));
            }
            if (!known || cached.mask != target.mask)
            {
                glColorMaski(i, (target.mask & 1) != 0, (target.mask & 2) != 0,
                        (target.mask & 4) != 0, (target.mask & 8) != 0);
                cached.mask = target.mask;
            }
        }
        if (count > independentKnown_) independentKnown_ = count;
    }

    void applyVertexInput(const GLPipeline& pipeline, const GLBuffer* const* buffers)
    {
        state_.bindVertexArray(pipeline.vertexArray);
        if (vertexDirty_ && pipeline.vertexBinding)
        {
            for (std::uint32_t i = 0; i < pipeline.vertexBufferCount; ++i)
                glBindVertexBuffer(i, buffers[i]->id, vertexOffsets_[i],
                        static_cast<GLsizei>(pipeline.vertexBuffers[i].stride));
            vertexDirty_ = false;
        }
        if (vertexDirty_)
        {
            for (std::uint32_t i = 0; i < pipeline.attributeCount; ++i)
            {
                const VertexAttribute& attribute = pipeline.attributes[i];
                const VertexBufferLayout& layout = pipeline.vertexBuffers[attribute.buffer];
                const GLVertexFormat format = toGLVertexFormat(attribute.format);
                const std::size_t offset =
                        static_cast<std::size_t>(vertexOffsets_[attribute.buffer]) +
                        attribute.offset;
                state_.bindArrayBuffer(buffers[attribute.buffer]->id);
                if (format.integer)
                    glVertexAttribIPointer(attribute.location, format.components, format.type,
                            static_cast<GLsizei>(layout.stride),
                            reinterpret_cast<const void*>(offset));
                else
                    glVertexAttribPointer(attribute.location, format.components, format.type,
                            format.normalized, static_cast<GLsizei>(layout.stride),
                            reinterpret_cast<const void*>(offset));
            }
            vertexDirty_ = false;
        }
    }

    const GLPipeline* prepareDraw(std::uint64_t vertexEnd, std::uint32_t instanceCount,
            std::uint32_t firstInstance = 0)
    {
        settleWrites(kShaderReadBarriers);
        const GLPipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(pipeline_));
        if (!passActive_ || !pipeline || pipeline->compute || pipeline->feedback ||
                instanceCount == 0)
        {
            log("draw: no active render pass, no pipeline bound in this pass or no instances");
            return nullptr;
        }
        if (!sameTargets(pipeline->targets, passFormats_))
        {
            log("draw: the pipeline was created for different render targets than this pass");
            return nullptr;
        }

        const GLBuffer* buffers[PipelineDesc::kMaxVertexBuffers] = {};
        for (std::uint32_t i = 0; i < pipeline->vertexBufferCount; ++i)
        {
            buffers[i] = buffers_.get(handleCast<BufferSlot>(vertexBuffers_[i]));
            if (!buffers[i] || (buffers[i]->usage != BufferUsage::Vertex &&
                                       buffers[i]->usage != BufferUsage::Storage))
            {
                log("draw: a vertex buffer the pipeline needs is not bound");
                return nullptr;
            }
            const VertexBufferLayout& layout = pipeline->vertexBuffers[i];
            const std::uint64_t count = layout.step == VertexStep::Instance
                                                ? static_cast<std::uint64_t>(firstInstance) +
                                                          instanceCount
                                                : vertexEnd;
            if (vertexOffsets_[i] + count * layout.stride > buffers[i]->size)
            {
                log("draw: vertex or instance range is outside the vertex buffer");
                return nullptr;
            }
        }

        state_.useProgram(pipeline->program);
        uploadPushConstants(*pipeline);
        for (std::uint32_t i = 0; i < pipeline->blockCount; ++i)
        {
            if (pipeline->blockWarned[i] || pipeline->blockSlots[i] >= GLState::kMaxUniformSlots)
                continue;
            std::uint32_t buffer = 0;
            std::uint32_t size = 0;
            state_.uniformRange(pipeline->blockSlots[i], buffer, size);
            if (buffer != 0 && size >= pipeline->blockSizes[i]) continue;
            pipeline->blockWarned[i] = 1;
            char message[256];
            if (buffer == 0)
                snprintf(message, sizeof message,
                        "draw: uniform block %s (slot %u) has no buffer bound",
                        pipeline->blockNames[i], pipeline->blockSlots[i]);
            else
                snprintf(message, sizeof message,
                        "draw: uniform block %s (slot %u) needs %u bytes but %u are bound",
                        pipeline->blockNames[i], pipeline->blockSlots[i], pipeline->blockSizes[i],
                        size);
            log(message);
        }
        state_.depthTest(pipeline->depthTest);
        state_.depthMask(pipeline->depthWrite);
        if (pipeline->depthTest) state_.depthFunc(pipeline->depthFunc);
        state_.cullFace(pipeline->cull, pipeline->cullFace);
        state_.frontFace(pipeline->frontFace);
        if (pipeline->independentBlend) applyIndependentBlend(*pipeline);
        else
        {
            independentKnown_ = 0;
            state_.blend(pipeline->blend);
            if (pipeline->blend)
            {
                state_.blendFunc(pipeline->blendFunc[0], pipeline->blendFunc[1],
                        pipeline->blendFunc[2], pipeline->blendFunc[3]);
                state_.blendEquation(pipeline->blendEquation[0], pipeline->blendEquation[1]);
            }
            state_.colorMask(pipeline->colorMask);
        }
        GLState::Stencil stencil = pipeline->stencil;
        stencil.reference = stencilReference_;
        state_.stencil(stencil);
        state_.depthBias(pipeline->depthBiasConstant, pipeline->depthBiasSlope,
                pipeline->depthBiasClamp);
        if (caps_.depthClamp) state_.depthClamp(pipeline->depthClamp);
        if (caps_.sampleShading) state_.sampleShading(pipeline->minSampleShading);
        state_.wireframe(pipeline->wireframe);
        state_.alphaToCoverage(pipeline->alphaToCoverage);

        applyVertexInput(*pipeline, buffers);
        if (pipeline->patchVertices && pipeline->patchVertices != patchVertices_)
        {
            glPatchParameteri(GL_PATCH_VERTICES, pipeline->patchVertices);
            patchVertices_ = pipeline->patchVertices;
        }
        return pipeline;
    }

    void log(const char* message) const
    {
        if (log_) log_(message);
    }

    void label(GLenum kind, GLuint id, const char* name) const
    {
        if (debug_ && name) glObjectLabel(kind, id, -1, name);
    }

    static void GLAPIENTRY debugMessage(GLenum, GLenum type, GLuint, GLenum, GLsizei,
            const GLchar* message, const void* user)
    {
        const char* kind = "warning";
        if (type == GL_DEBUG_TYPE_ERROR) kind = "error";
        if (type == GL_DEBUG_TYPE_PERFORMANCE) kind = "performance";

        char text[1200];
        snprintf(text, sizeof(text), "GL %s: %s", kind, message);
        static_cast<const GLDriver*>(user)->log(text);
    }

    GLPlatform platform_;
    void (*log_)(const char*);
    bool debug_;
    bool webProfile_;
    BlobCache blobs_;
    bool programBinaries_ = false;
    GLContentHash driverHash_;
    ct::Vector<unsigned char> blobBuffer_;
    ct::Vector<unsigned char> uploadScratch_;
    GLuint emptyFragment_ = 0;

    // OpenGL ES 3.0 and WebGL link no program without a fragment shader. ES links only shaders of
    // one version, the one shaderDesc picks for the context.
    GLuint emptyFragmentShader()
    {
        if (emptyFragment_ != 0) return emptyFragment_;
#ifdef PRISMA_GLES
        const char* source = "#version 300 es\nvoid main() {}\n";
        if (caps_.versionMajor > 3 || caps_.versionMinor >= 2)
            source = "#version 320 es\nvoid main() {}\n";
        else if (caps_.versionMinor == 1)
            source = "#version 310 es\nvoid main() {}\n";
#else
        const char* source = "#version 330 core\nvoid main() {}\n";
#endif
        emptyFragment_ = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(emptyFragment_, 1, &source, nullptr);
        glCompileShader(emptyFragment_);
        return emptyFragment_;
    }
    GLState state_;
    std::uint32_t pushData_[kMaxPushConstantSize / 4] = {};
    GLuint pushProgram_ = 0;
    Caps caps_;
    GLuint scratchVertexArray_ = 0;

    ct::SlotMap32<GLBuffer> buffers_;
    ct::SlotMap32<GLShader> shaders_;
    ct::SlotMap32<GLPipeline> pipelines_;
    ct::SlotMap32<GLTexture> textures_;
    ct::SlotMap32<GLSampler> samplers_;
    ct::SlotMap32<GLQuery> queries_;
    ct::SlotMap32<GLReadback> readbacks_;
    ct::Vector<GLReadback> spareReadbacks_;
    ct::SlotMap32<GLSwapchain> swapchains_;
    SwapchainHandle currentSurface_;
    GLint patchVertices_ = 0;
    bool storageUsedInPass_ = false;
    std::uint32_t independentKnown_ = 0;
    GLBlendTarget independentCache_[TargetFormats::kMaxColors];
    bool surfacesUsed_ = false;
    bool mainDrawn_ = false;
    bool frameOpen_ = false;
    ct::Vector<TextureHandle> deferredTextures_;
    std::uint32_t editUnit_ = 0;
    bool contextWarned_ = false;
    mutable bool contextLost_ = false;
    static constexpr std::uint64_t kLinkWaitMs = 10000;
    static constexpr GLuint kCompilerThreads = 4;
    std::uint64_t frameNumber_ = 0;
    std::uint64_t usedBytes_ = 0;
    bool mainSwapped_ = false;
    std::uint64_t querySequence_ = 0;
    bool occlusionActive_ = false;
    QueryHandle openOcclusion_;
    ct::Vector<GLFramebuffer> framebuffers_;
    ct::Vector<TextureHandle> restrictedTextures_;
    ct::Vector<BufferSlot> writtenBuffers_;
    GLbitfield pendingBarriers_ = 0;
    std::uint32_t openGroups_ = 0;
    ct::HashMap<GLProgramKey, GLuint> programs_;
    ct::HashMap<GLuint, GLProgramUse> programUses_;
    GLuint colorResolves_[RenderPassDesc::kMaxColorTargets] = {};
    GLuint copyFramebuffers_[2] = { 0, 0 };
    // Sources of the copies of writeData: data and index.
    GLuint staging_[2] = { 0, 0 };
    GLuint clearFramebuffer_ = 0;
    bool computeActive_ = false;
    bool copyImage_ = false;
    bool vertexBinding_ = false;
    GLuint depthResolve_ = 0;
    GLuint passFramebuffer_ = 0;

    bool passActive_ = false;
    std::uint32_t stencilReference_ = 0;
    TargetFormats passFormats_;
    std::uint32_t passWidth_ = 0;
    std::uint32_t passHeight_ = 0;
    bool passOffscreen_ = false;
    std::uint32_t passColorCount_ = 0;
    bool passHasDepth_ = false;
    bool passStencil_ = false;
    StoreOp passColorStore_ = StoreOp::Store;
    static const std::uint32_t kTransientDepth = 1u << 31;
    std::uint32_t passTransient_ = 0;
    StoreOp passDepthStore_ = StoreOp::Store;

    PipelineHandle pipeline_;
    BufferHandle vertexBuffers_[PipelineDesc::kMaxVertexBuffers];
    std::uint32_t vertexOffsets_[PipelineDesc::kMaxVertexBuffers] = {};
    BufferHandle indexBuffer_;
    bool vertexDirty_ = true;
    bool indexDirty_ = true;

    struct RangeBinding
    {
        BufferHandle buffer;
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
    };
    RangeBinding uniformBindings_[GLState::kMaxUniformSlots];
    RangeBinding storageBindings_[PipelineDesc::kMaxStorageBuffers];
};

} // namespace

Driver* createGLDriver(const DriverDesc& desc, DriverError* error)
{
    const GLPlatform* gl = desc.gl;
    if (!gl || !gl->makeCurrent || !gl->swapBuffers || !gl->framebufferSize)
    {
        *error = DriverError::MissingPlatform;
        return nullptr;
    }
    if (!gl->makeCurrent(gl->user))
    {
        *error = DriverError::ContextFailed;
        return nullptr;
    }
#ifdef PRISMA_GLES
    glesSetProcAddressLoader(gl->getProcAddress);
    const bool loaded = initOpenGLExtensions();
    const int major = glESExt::majorVersion;
    const int minor = glESExt::minorVersion;
    const bool versionOk = major >= 3;
#else
    const bool loaded = initOpenGLExtensions(false);
    const int major = glExt::majorVersion;
    const int minor = glExt::minorVersion;
    const bool versionOk = major > 4 || (major == 4 && minor >= 6);
#endif
    if (!loaded)
    {
        *error = DriverError::LoaderFailed;
        return nullptr;
    }
    if (!versionOk)
    {
        *error = DriverError::VersionTooLow;
        return nullptr;
    }
    int languageMajor = 0;
    int languageMinor = 0;
    const char* language = reinterpret_cast<const char*>(glGetString(GL_SHADING_LANGUAGE_VERSION));
#ifdef PRISMA_GLES
    const int languageNeeded = 300;
    if (language && strncmp(language, "OpenGL ES GLSL ES ", 18) == 0) language += 18;
#else
    const int languageNeeded = 460;
#endif
    if (!language || sscanf(language, "%d.%d", &languageMajor, &languageMinor) != 2 ||
            languageMajor * 100 + languageMinor < languageNeeded)
    {
        *error = DriverError::ShaderLanguageTooLow;
        return nullptr;
    }
    *error = DriverError::None;
    return new GLDriver(*gl, desc.log, desc.debug, major, minor, desc.webProfile, desc.blobCache);
}

} // namespace prisma
