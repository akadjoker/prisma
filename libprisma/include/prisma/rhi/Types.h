#pragma once

#include <ct/slotmap32.hpp>

#include <cstdint>

namespace prisma
{

enum class DriverType : std::uint8_t
{
    Null,
    OpenGL,
    Vulkan,
    D3D12
};

enum class DriverError : std::uint8_t
{
    None,
    NotCompiled,
    MissingPlatform,
    ContextFailed,
    LoaderFailed,
    VersionTooLow,
    ShaderLanguageTooLow
};

struct GLPlatform
{
    void* user = nullptr;
    bool (*makeCurrent)(void* user) = nullptr;
    void (*swapBuffers)(void* user) = nullptr;
    void (*framebufferSize)(void* user, std::uint32_t* width, std::uint32_t* height) = nullptr;
    void* (*getProcAddress)(const char* name) = nullptr;
    // Optional. Queues job(arg) to run once on a thread whose current context shares objects with
    // the main one; false when it could not be queued.
    bool (*runShared)(void* user, void (*job)(void* arg), void* arg) = nullptr;
};

struct VulkanPlatform
{
    void* user = nullptr;
    const char* const* (*instanceExtensions)(void* user, std::uint32_t* count) = nullptr;
    bool (*createSurface)(void* user, void* instance, std::uint64_t* surface) = nullptr;
    void (*framebufferSize)(void* user, std::uint32_t* width, std::uint32_t* height) = nullptr;
};

struct D3D12Platform
{
    void* user = nullptr;
    // The HWND of the window; null renders to an off-screen image of framebufferSize.
    void* window = nullptr;
    void (*framebufferSize)(void* user, std::uint32_t* width, std::uint32_t* height) = nullptr;
};

// Storage the application keeps between runs, for compiled pipelines: OpenGL program binaries
// and the Vulkan pipeline cache. retrieve returns the size of the value stored for the key, 0 if
// none, and copies it into value only when it fits in valueSize. insert is called on the render
// thread; an application that writes files may want to hand the value to another thread. Either
// function may be null.
struct BlobCache
{
    void* user = nullptr;
    std::size_t (*retrieve)(void* user, const void* key, std::size_t keySize, void* value,
            std::size_t valueSize) = nullptr;
    void (*insert)(void* user, const void* key, std::size_t keySize, const void* value,
            std::size_t valueSize) = nullptr;
};

// How the window's pixels are read by the display. SRGB: 8 bits, sRGB-encoded values (the
// default). HDR10: 10 bits, colours in BT.2020 encoded with the PQ curve (ST 2084). HDRLinear:
// 16-bit float, linear scRGB, 1.0 = 80 nits, values past 1.0 and below 0.
enum class ColorSpace : std::uint8_t
{
    SRGB,
    HDR10,
    HDRLinear
};

struct DriverDesc
{
    DriverType type = DriverType::Null;
    const GLPlatform* gl = nullptr;
    const VulkanPlatform* vulkan = nullptr;
    const D3D12Platform* d3d12 = nullptr;
    void (*log)(const char* message) = nullptr;
    bool debug = false;
    // Limits the capabilities to what WebGL 2 (OpenGL ES 3.0) offers, so a desktop build
    // exercises the same paths as the web.
    bool webProfile = false;
    // Vulkan: also opens the device's compute and transfer queues, when it has them, for
    // Compute and Transfer command lists (Caps::asyncCompute, asyncTransfer). Off, those
    // lists run on the graphics queue: one queue, and resources owned by it alone, which
    // records a little faster.
    bool asyncQueues = false;
    // The colour space asked for the windows; Driver::windowColorSpace says what they got
    // (SRGB when the display or the backend has no HDR).
    ColorSpace windowColorSpace = ColorSpace::SRGB;
    BlobCache blobCache;
};

enum class PipelineStatus : std::uint8_t
{
    Ready,
    Pending,
    Failed
};

struct BufferTag;
struct ShaderTag;
struct PipelineTag;
struct TextureTag;
struct SamplerTag;
struct QueryTag;
struct ReadbackTag;
struct SwapchainTag;
struct AccelerationStructureTag;

using BufferHandle = ct::Handle32<BufferTag>;
using ShaderHandle = ct::Handle32<ShaderTag>;
using PipelineHandle = ct::Handle32<PipelineTag>;
using TextureHandle = ct::Handle32<TextureTag>;
using SamplerHandle = ct::Handle32<SamplerTag>;
using QueryHandle = ct::Handle32<QueryTag>;
using ReadbackHandle = ct::Handle32<ReadbackTag>;
using SwapchainHandle = ct::Handle32<SwapchainTag>;
using AccelerationStructureHandle = ct::Handle32<AccelerationStructureTag>;

enum class Queue : std::uint8_t
{
    Graphics,
    Compute,
    Transfer
};

// Device memory, in bytes: what the application may use and what it uses now.
struct MemoryUsage
{
    std::uint64_t budget = 0;
    std::uint64_t usage = 0;
};

struct CommandListHandle
{
    std::uint32_t id = 0;

    bool valid() const { return id != 0; }
};

struct SwapchainDesc
{
    GLPlatform gl;
    VulkanPlatform vulkan;
};

enum class QueryType : std::uint8_t
{
    // 1 when any sample passed the depth and stencil tests, 0 otherwise.
    Occlusion,
    // Nanoseconds.
    Time,
    // How many samples passed (Caps::sampleQueries). Slower than Occlusion.
    Samples
};

enum class BufferUsage : std::uint8_t
{
    Vertex,
    Index,
    Uniform,
    Storage,
    Indirect
};

enum class IndexFormat : std::uint8_t
{
    UInt16,
    UInt32
};

enum class BufferUpdate : std::uint8_t
{
    Static,
    Dynamic,
    Stream
};

struct BufferDesc
{
    BufferUsage usage = BufferUsage::Vertex;
    std::uint32_t size = 0;
    const void* data = nullptr;
    BufferUpdate update = BufferUpdate::Static;
    IndexFormat indexFormat = IndexFormat::UInt16;
    const char* debugName = nullptr;
};

enum class TextureFormat : std::uint8_t
{
    None,
    R8,
    RG8,
    RGBA8,
    RGBA8Srgb,
    RGB10A2,
    RGBA16F,
    R11G11B10F,
    R16F,
    RG16F,
    R32F,
    RG32F,
    RGBA32F,
    R32UInt,
    Depth32F,
    Depth24Stencil8,
    BC1,
    BC1Srgb,
    BC2,
    BC2Srgb,
    BC3,
    BC3Srgb,
    BC4,
    BC5,
    BC6H,
    BC7,
    BC7Srgb,
    ETC2RGB8,
    ETC2RGB8Srgb,
    ETC2RGBA8,
    ETC2RGBA8Srgb,
    EACR11,
    EACRG11,
    ASTC4x4,
    ASTC4x4Srgb,
    ASTC6x6,
    ASTC6x6Srgb,
    ASTC8x8,
    ASTC8x8Srgb,
    RGBA32UInt
};

enum TextureUsage : std::uint32_t
{
    kTextureSampled = 1u << 0,
    kTextureRenderTarget = 1u << 1,
    kTextureStorage = 1u << 2,
    // A render target whose contents live only inside a render pass (an MSAA target that is
    // resolved, a depth buffer used once): usage kTextureRenderTarget | kTextureTransient, one
    // mip, no data. Its passes never load it, and nothing else may read or write it. On tiled
    // GPUs it takes no memory (Caps::memorylessTargets).
    kTextureTransient = 1u << 3,
    // The texture other ones name in TextureDesc::alias. Without it a render target may get
    // memory only it can use, which is faster on some GPUs.
    kTextureAliasable = 1u << 4
};

enum class TextureType : std::uint8_t
{
    Texture2D,
    Texture2DArray,
    TextureCube,
    Texture3D,
    TextureCubeArray
};

struct TextureDesc
{
    TextureType type = TextureType::Texture2D;
    TextureFormat format = TextureFormat::RGBA8;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::uint32_t mipLevels = 1;
    std::uint32_t samples = 1;
    std::uint32_t usage = kTextureSampled;
    const void* data = nullptr;
    bool generateMipmaps = false;
    const char* debugName = nullptr;
    // Other formats createTextureView may read and write this texture as (Caps::textureViews):
    // plain colour formats with as many bytes per texel, or the sRGB twin of a compressed one.
    const TextureFormat* viewFormats = nullptr;
    std::uint32_t viewFormatCount = 0;
    // Shares the memory of alias, a kTextureAliasable render target or storage texture, as
    // textures used in different parts of a frame can. Writing either one makes the other's
    // contents undefined: a pass, dispatch, clear, copy or upload into one takes the memory over
    // (on the frame's own list), and the other must be written again before it is read. Both
    // stay valid handles; the memory lives until the last of them is destroyed. Must fit in the
    // alias's memory; no data, mips generated, views or transient textures (Caps::memoryAliasing:
    // without it, or without kTextureAliasable, each texture has memory of its own, with the
    // same rules).
    TextureHandle alias;
};

const std::uint32_t kMaxViewFormats = 8;

// layer is the first layer, or the first slice of a 3D texture; depth is how many. rowLength
// (texels) and imageHeight (rows) describe the data: 0 means as wide and as tall as the region.
struct TextureRegion
{
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::uint32_t rowLength = 0;
    std::uint32_t imageHeight = 0;
};

struct TextureCopy
{
    TextureHandle source;
    std::uint32_t sourceMip = 0;
    std::uint32_t sourceLayer = 0;
    std::uint32_t sourceX = 0;
    std::uint32_t sourceY = 0;
    TextureHandle destination;
    std::uint32_t destinationMip = 0;
    std::uint32_t destinationLayer = 0;
    std::uint32_t destinationX = 0;
    std::uint32_t destinationY = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

enum class CompareOp : std::uint8_t
{
    Never,
    Less,
    Equal,
    LessEqual,
    Greater,
    NotEqual,
    GreaterEqual,
    Always
};

enum class Filter : std::uint8_t
{
    Nearest,
    Linear
};

enum class MipFilter : std::uint8_t
{
    None,
    Nearest,
    Linear
};

enum class AddressMode : std::uint8_t
{
    Repeat,
    MirroredRepeat,
    ClampToEdge
};

struct SamplerDesc
{
    Filter minFilter = Filter::Linear;
    Filter magFilter = Filter::Linear;
    MipFilter mipFilter = MipFilter::Linear;
    AddressMode addressU = AddressMode::Repeat;
    AddressMode addressV = AddressMode::Repeat;
    AddressMode addressW = AddressMode::Repeat;
    bool compare = false;
    CompareOp compareOp = CompareOp::LessEqual;
    float maxAnisotropy = 1.0f;
    const char* debugName = nullptr;
};

enum class ShaderStage : std::uint8_t
{
    Vertex,
    Fragment,
    Compute,
    Geometry,
    TessControl,
    TessEval,
    Task,
    Mesh
};

enum class BindingKind : std::uint8_t
{
    UniformBlock,
    Texture,
    StorageBuffer,
    StorageTexture,
    PushFloat,
    PushInt,
    PushUInt,
    SpecFloat,
    SpecInt,
    SpecUInt,
    SpecBool,
    Bindless,
    AccelerationStructure
};

const std::uint32_t kBindlessSet = 4;

const std::uint32_t kMaxPushConstantSize = 128;
const std::uint32_t kMaxAccelerationStructures = 4;
const std::uint32_t kMaxSpecializationConstants = 16;

struct ShaderBinding
{
    BindingKind kind = BindingKind::UniformBlock;
    const char* name = nullptr;
    std::uint32_t slot = 0;
    // A storage buffer the shader declares readonly.
    bool readOnly = false;
};

struct ShaderDesc
{
    enum : std::uint32_t
    {
        kMaxBindings = 64
    };

    ShaderStage stage = ShaderStage::Vertex;
    const char* source = nullptr;
    const char* innerSource = nullptr;
    const void* spirv = nullptr;
    std::uint32_t spirvSize = 0;
    const ShaderBinding* bindings = nullptr;
    std::uint32_t bindingCount = 0;
    const char* debugName = nullptr;
    // Direct3D 12 only, used instead of spirv: HLSL text compiled when the shader is created, or
    // DXIL compiled before (which takes precedence). The driver reads the resources from the
    // compiled shader, so bindings is not needed. Such shaders keep Direct3D's own conventions,
    // also when they draw to textures. See docs/hlsl.rst for the registers to declare.
    const char* hlsl = nullptr;
    // The function of hlsl that is compiled; null means "main".
    const char* entryPoint = nullptr;
    const void* dxil = nullptr;
    std::uint32_t dxilSize = 0;
};

enum class VertexFormat : std::uint8_t
{
    Float1,
    Float2,
    Float3,
    Float4,
    Half2,
    Half4,
    UByte4Norm,
    Byte4Norm,
    UShort2Norm,
    UShort4Norm,
    Short2Norm,
    Short4Norm,
    Int1010102Norm,
    UByte4,
    UShort4,
    UInt1,
    UInt2,
    UInt3,
    UInt4
};

enum class VertexStep : std::uint8_t
{
    Vertex,
    Instance
};

struct VertexBufferLayout
{
    std::uint32_t stride = 0;
    VertexStep step = VertexStep::Vertex;
};

struct VertexAttribute
{
    std::uint32_t location = 0;
    VertexFormat format = VertexFormat::Float3;
    std::uint32_t offset = 0;
    std::uint32_t buffer = 0;
};

enum class Topology : std::uint8_t
{
    Triangles,
    TriangleStrip,
    Lines,
    LineStrip,
    Points,
    LinesAdjacency,
    LineStripAdjacency,
    TrianglesAdjacency,
    TriangleStripAdjacency,
    Patches
};

enum class CullMode : std::uint8_t
{
    None,
    Front,
    Back
};

enum class FrontFace : std::uint8_t
{
    CounterClockwise,
    Clockwise
};

enum class BlendFactor : std::uint8_t
{
    Zero,
    One,
    SrcColor,
    OneMinusSrcColor,
    SrcAlpha,
    OneMinusSrcAlpha,
    DstColor,
    OneMinusDstColor,
    DstAlpha,
    OneMinusDstAlpha,
    // The colour of Driver::setBlendConstants.
    ConstantColor,
    OneMinusConstantColor,
    SrcAlphaSaturate,
    // The fragment shader's second output of location 0, declared with index = 1
    // (Caps::dualSourceBlend); the pipeline then has at most one colour target.
    Src1Color,
    OneMinusSrc1Color,
    Src1Alpha,
    OneMinusSrc1Alpha
};

enum class StencilOp : std::uint8_t
{
    Keep,
    Zero,
    Replace,
    IncrementClamp,
    DecrementClamp,
    Invert,
    IncrementWrap,
    DecrementWrap
};

struct StencilFace
{
    CompareOp compare = CompareOp::Always;
    StencilOp failOp = StencilOp::Keep;
    StencilOp depthFailOp = StencilOp::Keep;
    StencilOp passOp = StencilOp::Keep;
};

enum class BlendOp : std::uint8_t
{
    Add,
    Subtract,
    ReverseSubtract,
    Min,
    Max
};

enum ColorMask : std::uint8_t
{
    kColorRed = 1u << 0,
    kColorGreen = 1u << 1,
    kColorBlue = 1u << 2,
    kColorAlpha = 1u << 3,
    kColorAll = 15
};

struct UniformBlockBinding
{
    const char* name = nullptr;
    std::uint32_t slot = 0;
};

struct TargetFormats
{
    enum : std::uint32_t
    {
        kMaxColors = 4
    };

    bool window = true;
    std::uint32_t samples = 1;
    TextureFormat colors[kMaxColors] = { TextureFormat::None, TextureFormat::None,
        TextureFormat::None, TextureFormat::None };
    std::uint32_t colorCount = 0;
    TextureFormat depth = TextureFormat::None;
};

struct TextureBinding
{
    const char* name = nullptr;
    std::uint32_t slot = 0;
};

struct StorageBinding
{
    const char* name = nullptr;
    std::uint32_t slot = 0;
};

enum class StorageAccess : std::uint8_t
{
    Read,
    Write,
    ReadWrite
};

struct DrawIndirectCommand
{
    std::uint32_t vertexCount = 0;
    std::uint32_t instanceCount = 1;
    std::uint32_t firstVertex = 0;
    std::uint32_t firstInstance = 0;
};

struct DrawIndexedIndirectCommand
{
    std::uint32_t indexCount = 0;
    std::uint32_t instanceCount = 1;
    std::uint32_t firstIndex = 0;
    std::int32_t baseVertex = 0;
    std::uint32_t firstInstance = 0;
};

struct DispatchIndirectCommand
{
    std::uint32_t x = 1;
    std::uint32_t y = 1;
    std::uint32_t z = 1;
};

// The value of a constant_id constant of the pipeline's shaders: the member that matches the
// constant's type, a bool as u = 0 or 1. Each id once per pipeline.
struct SpecializationConstant
{
    std::uint32_t id = 0;
    union
    {
        std::uint32_t u = 0;
        std::int32_t i;
        float f;
    };
};

// Triangles of a bottom-level acceleration structure (Caps::rayQuery): float3 positions, and
// a triangle list from the index buffer, or from the vertices in order without one.
struct RayGeometry
{
    BufferHandle vertexBuffer;
    std::uint32_t vertexOffset = 0;
    std::uint32_t vertexStride = 12;
    std::uint32_t vertexCount = 0;
    BufferHandle indexBuffer;
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    bool opaque = true;
};

// One placement of a bottom-level structure in a top-level one.
struct RayInstance
{
    // Rows of a 3x4 matrix from object to world space.
    float transform[12] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
        0.0f };
    // 24 bits, read in shaders as the instance custom index.
    std::uint32_t id = 0;
    std::uint8_t mask = 0xFF;
    bool cullDisable = false;
    AccelerationStructureHandle bottom;
};

struct AccelerationStructureDesc
{
    // A bottom level is built from its geometries when created; a top level holds up to
    // maxInstances and is built by Driver::buildTopLevel.
    bool top = false;
    const RayGeometry* geometries = nullptr;
    std::uint32_t geometryCount = 0;
    std::uint32_t maxInstances = 0;
    // A bottom level that Driver::refitBottomLevel may update after its vertices move.
    bool allowUpdate = false;
    const char* debugName = nullptr;
};

struct ComputePipelineDesc
{
    enum : std::uint32_t
    {
        kMaxUniformBlocks = 12,
        kMaxTextures = 32,
        kMaxStorageBuffers = 11,
        kMaxStorageTextures = 8
    };

    ShaderHandle shader;
    UniformBlockBinding uniformBlocks[kMaxUniformBlocks];
    std::uint32_t uniformBlockCount = 0;
    TextureBinding textures[kMaxTextures];
    std::uint32_t textureCount = 0;
    StorageBinding storageBuffers[kMaxStorageBuffers];
    std::uint32_t storageBufferCount = 0;
    StorageBinding storageTextures[kMaxStorageTextures];
    std::uint32_t storageTextureCount = 0;
    SpecializationConstant specializationConstants[kMaxSpecializationConstants];
    std::uint32_t specializationConstantCount = 0;
    const char* debugName = nullptr;
};

struct BlendState
{
    bool blend = false;
    BlendFactor srcColor = BlendFactor::One;
    BlendFactor dstColor = BlendFactor::Zero;
    BlendFactor srcAlpha = BlendFactor::One;
    BlendFactor dstAlpha = BlendFactor::Zero;
    BlendOp colorBlendOp = BlendOp::Add;
    BlendOp alphaBlendOp = BlendOp::Add;
    std::uint8_t colorMask = kColorAll;
};

struct PipelineDesc
{
    enum : std::uint32_t
    {
        kMaxAttributes = 16,
        kMaxVertexBuffers = 4,
        kMaxUniformBlocks = 12,
        kMaxTextures = 32,
        kMaxStorageBuffers = 11
    };

    ShaderHandle vertexShader;
    // Optional: without one the pipeline writes only depth and stencil (shadow maps, depth
    // pre-pass); colour targets are left undefined where it draws.
    ShaderHandle fragmentShader;
    ShaderHandle geometryShader;
    ShaderHandle tessControlShader;
    ShaderHandle tessEvalShader;
    // A mesh pipeline (Caps::meshShaders) has a mesh shader, maybe a task shader before it, and
    // no vertex, geometry or tessellation shader and no vertex input; Driver::drawMesh draws it.
    ShaderHandle taskShader;
    ShaderHandle meshShader;
    std::uint32_t patchControlPoints = 0;
    VertexAttribute attributes[kMaxAttributes];
    std::uint32_t attributeCount = 0;
    VertexBufferLayout vertexBuffers[kMaxVertexBuffers];
    std::uint32_t vertexBufferCount = 0;
    Topology topology = Topology::Triangles;
    TargetFormats targets;

    UniformBlockBinding uniformBlocks[kMaxUniformBlocks];
    std::uint32_t uniformBlockCount = 0;

    TextureBinding textures[kMaxTextures];
    std::uint32_t textureCount = 0;
    StorageBinding storageBuffers[kMaxStorageBuffers];
    std::uint32_t storageBufferCount = 0;
    // Vertex-only pipeline for drawFeedback: the outputs captured, interleaved, in this order.
    const char* const* feedbackVaryings = nullptr;
    std::uint32_t feedbackVaryingCount = 0;

    bool depthTest = false;
    bool depthWrite = true;
    CompareOp depthCompare = CompareOp::Less;

    CullMode cullMode = CullMode::None;
    FrontFace frontFace = FrontFace::CounterClockwise;

    bool blend = false;
    BlendFactor srcColor = BlendFactor::One;
    BlendFactor dstColor = BlendFactor::Zero;
    BlendFactor srcAlpha = BlendFactor::One;
    BlendFactor dstAlpha = BlendFactor::Zero;
    BlendOp colorBlendOp = BlendOp::Add;
    BlendOp alphaBlendOp = BlendOp::Add;
    std::uint8_t colorMask = kColorAll;
    bool independentBlend = false;
    BlendState targetBlend[TargetFormats::kMaxColors];

    bool stencilTest = false;
    StencilFace stencilFront;
    StencilFace stencilBack;
    std::uint8_t stencilReadMask = 0xFF;
    std::uint8_t stencilWriteMask = 0xFF;

    float depthBiasConstant = 0.0f;
    float depthBiasSlope = 0.0f;
    bool wireframe = false;
    bool alphaToCoverage = false;
    // Depth past the near and far planes is clamped instead of clipped (Caps::depthClamp), as
    // for shadow casters behind the light's near plane.
    bool depthClamp = false;
    // The largest depth bias, 0 for none (Caps::depthBiasClamp).
    float depthBiasClamp = 0.0f;
    // With multisampling, the fragment shader runs for at least this fraction of the samples
    // of a pixel, 0 to 1; 0 runs it once per pixel (Caps::sampleShading).
    float minSampleShading = 0.0f;

    SpecializationConstant specializationConstants[kMaxSpecializationConstants];
    std::uint32_t specializationConstantCount = 0;

    const char* debugName = nullptr;
};

struct Viewport
{
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float minDepth = 0.0f;
    float maxDepth = 1.0f;
};

struct Rect
{
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

enum class LoadOp : std::uint8_t
{
    Load,
    Clear,
    DontCare
};

enum class StoreOp : std::uint8_t
{
    Store,
    Discard
};

struct RenderTarget
{
    TextureHandle texture;
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    SwapchainHandle swapchain;
};

struct RenderPassDesc
{
    enum : std::uint32_t
    {
        kMaxColorTargets = 4
    };

    RenderTarget colors[kMaxColorTargets];
    std::uint32_t colorCount = 0;
    RenderTarget depth;
    RenderTarget resolves[kMaxColorTargets];
    RenderTarget depthResolve;
    SwapchainHandle swapchain;

    LoadOp colorLoad = LoadOp::Clear;
    LoadOp depthLoad = LoadOp::Clear;
    LoadOp stencilLoad = LoadOp::Clear;
    StoreOp colorStore = StoreOp::Store;
    StoreOp depthStore = StoreOp::Store;
    float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float clearDepth = 1.0f;
    std::uint32_t clearStencil = 0;
};

} // namespace prisma
