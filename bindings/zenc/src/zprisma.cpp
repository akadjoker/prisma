#include "zprisma.h"

#include "platform.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/Format.h"

#ifdef ZP_HAS_HEADLESS
#include "Headless.h"
#endif

#include <ct/hashmap.hpp>
#include <ct/vector.hpp>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace prisma;

#define ZP_SAME(a, b) static_assert(static_cast<int>(a) == static_cast<int>(b), #a)
ZP_SAME(ZP_DRIVER_D3D12, DriverType::D3D12);
ZP_SAME(ZP_BUFFER_INDIRECT, BufferUsage::Indirect);
ZP_SAME(ZP_INDEX_U32, IndexFormat::UInt32);
ZP_SAME(ZP_UPDATE_STREAM, BufferUpdate::Stream);
ZP_SAME(ZP_FORMAT_R32UI, TextureFormat::R32UInt);
ZP_SAME(ZP_FORMAT_DEPTH24_STENCIL8, TextureFormat::Depth24Stencil8);
ZP_SAME(ZP_FORMAT_BC7_SRGB, TextureFormat::BC7Srgb);
ZP_SAME(ZP_FORMAT_EAC_RG11, TextureFormat::EACRG11);
ZP_SAME(ZP_FORMAT_ASTC8X8_SRGB, TextureFormat::ASTC8x8Srgb);
ZP_SAME(ZP_FORMAT_RGBA32UI, TextureFormat::RGBA32UInt);
ZP_SAME(ZP_TEXTURE_SAMPLED, kTextureSampled);
ZP_SAME(ZP_TEXTURE_RENDER_TARGET, kTextureRenderTarget);
ZP_SAME(ZP_TEXTURE_STORAGE, kTextureStorage);
ZP_SAME(ZP_TEXTURE_TRANSIENT, kTextureTransient);
ZP_SAME(ZP_TEXTURE_ALIASABLE, kTextureAliasable);
ZP_SAME(ZP_TEXTURE_CUBE_ARRAY, TextureType::TextureCubeArray);
ZP_SAME(ZP_COMPARE_ALWAYS, CompareOp::Always);
ZP_SAME(ZP_FILTER_LINEAR, Filter::Linear);
ZP_SAME(ZP_MIP_LINEAR, MipFilter::Linear);
ZP_SAME(ZP_ADDRESS_CLAMP, AddressMode::ClampToEdge);
ZP_SAME(ZP_VERTEX_USHORT4, VertexFormat::UShort4);
ZP_SAME(ZP_VERTEX_UINT4, VertexFormat::UInt4);
ZP_SAME(ZP_VERTEX_INT1010102_NORM, VertexFormat::Int1010102Norm);
ZP_SAME(ZP_STEP_INSTANCE, VertexStep::Instance);
ZP_SAME(ZP_TOPOLOGY_PATCHES, Topology::Patches);
ZP_SAME(ZP_CULL_BACK, CullMode::Back);
ZP_SAME(ZP_FRONT_CW, FrontFace::Clockwise);
ZP_SAME(ZP_BLEND_ONE_MINUS_DST_ALPHA, BlendFactor::OneMinusDstAlpha);
ZP_SAME(ZP_BLEND_SRC_ALPHA_SATURATE, BlendFactor::SrcAlphaSaturate);
ZP_SAME(ZP_BLEND_ONE_MINUS_SRC1_ALPHA, BlendFactor::OneMinusSrc1Alpha);
ZP_SAME(ZP_BLEND_OP_MAX, BlendOp::Max);
ZP_SAME(ZP_STENCIL_DECREMENT_WRAP, StencilOp::DecrementWrap);
ZP_SAME(ZP_COLOR_ALL, kColorAll);
ZP_SAME(ZP_LOAD_DONT_CARE, LoadOp::DontCare);
ZP_SAME(ZP_STORE_DISCARD, StoreOp::Discard);
ZP_SAME(ZP_ACCESS_READ_WRITE, StorageAccess::ReadWrite);
ZP_SAME(ZP_QUEUE_TRANSFER, Queue::Transfer);
ZP_SAME(ZP_QUERY_TIME, QueryType::Time);
ZP_SAME(ZP_PIPELINE_FAILED, PipelineStatus::Failed);
ZP_SAME(ZP_COLOR_SPACE_HDR_LINEAR, ColorSpace::HDRLinear);
#undef ZP_SAME

namespace
{
struct TextureInfo
{
    TextureType type;
    TextureFormat format;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t mipLevels;
};

struct ShaderInfo
{
    struct Binding
    {
        BindingKind kind;
        uint32_t slot;
        char name[64];
    };
    Binding bindings[ShaderDesc::kMaxBindings];
    uint32_t count = 0;
};

struct SwapUser
{
    PlatformWindow* target;
    PlatformWindow* context;
};

struct SwapInfo
{
    uint32_t bits = 0;
    PlatformWindow* window = nullptr;
    SwapUser user = { nullptr, nullptr };
    SwapchainDesc desc;
    uint32_t width = 0;
    uint32_t height = 0;
#ifdef ZP_HAS_HEADLESS
    headless::Surface surface;
#endif
};

struct State
{
    PlatformWindow* window = nullptr;
    WindowConfig config = {};
    Driver* driver = nullptr;
    GLPlatform gl;
    VulkanPlatform vulkan;
    D3D12Platform d3d12;
#ifdef ZP_HAS_HEADLESS
    headless::Context headlessContext;
    headless::Surface headlessSurface;
#endif
    bool headless = false;
    bool shouldClose = false;
    int driverType = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    double startTime = 0.0;
    ct::HashMap<uint32_t, TextureInfo> textures;
    ct::HashMap<uint32_t, ShaderInfo> shaders;
    ct::HashMap<uint32_t, uint32_t> readbacks;
    ct::HashMap<uint32_t, uint32_t> accels;
    ct::Vector<RayInstance> instances;
    ct::Vector<SwapInfo*> swaps;
    ct::Vector<char*> names;
    ct::Vector<void*> blocks;
    ct::Vector<const char*> feedback;
    PipelineDesc pipeline;
    ComputePipelineDesc compute;
    RenderPassDesc pass;
    bool passOpen = false;
    bool computeOpen = false;
    unsigned char* mapped = nullptr;
    uint32_t mappedSize = 0;
    unsigned int mappedBuffer = 0;
    char error[1024] = { 0 };
};

State* gState = nullptr;
char gEarlyError[1024] = { 0 };
bool gHeadless = false;
bool gAsyncQueues = false;
bool gWebProfile = false;
int gColorSpace = 0;
char gCacheFolder[512] = { 0 };

void setError(const char* fmt, ...)
{
    char* out = gState != nullptr ? gState->error : gEarlyError;
    va_list args;
    va_start(args, fmt);
    vsnprintf(out, 1024, fmt, args);
    va_end(args);
    fprintf(stderr, "zprisma: %s\n", out);
}

void driverLog(const char* message)
{
    static const char* const info[] = { "GL warning: ", "GL performance: ", "Vulkan warning: " };
    for (const char* prefix: info)
    {
        if (strncmp(message, prefix, strlen(prefix)) == 0)
        {
            return;
        }
    }
    setError("%s", message);
}

bool makeCurrent(void* user)
{
    window_make_current(static_cast<PlatformWindow*>(user));
    return true;
}

void swapBuffers(void* user) { window_swap(static_cast<PlatformWindow*>(user)); }

void framebufferSize(void* user, uint32_t* width, uint32_t* height)
{
    int w = 0;
    int h = 0;
    window_get_framebuffer_size(static_cast<PlatformWindow*>(user), &w, &h);
    *width = w > 0 ? static_cast<uint32_t>(w) : 0;
    *height = h > 0 ? static_cast<uint32_t>(h) : 0;
}

bool makeCurrentOn(void* user)
{
    const SwapUser* u = static_cast<const SwapUser*>(user);
    window_make_current_on(u->target, u->context);
    return true;
}

void swapBuffersOn(void* user) { window_swap(static_cast<const SwapUser*>(user)->target); }

void framebufferSizeOn(void* user, uint32_t* width, uint32_t* height)
{
    framebufferSize(static_cast<const SwapUser*>(user)->target, width, height);
}

const char* const* instanceExtensions(void*, uint32_t* count)
{
    return vulkan_instance_extensions(count);
}

bool createSurface(void* user, void* instance, uint64_t* surface)
{
    return vulkan_create_surface(static_cast<PlatformWindow*>(user), instance, nullptr, surface);
}

uint64_t fnv(const void* data, size_t size)
{
    const unsigned char* p = static_cast<const unsigned char*>(data);
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < size; ++i)
    {
        h = (h ^ p[i]) * 1099511628211ull;
    }
    return h;
}

void cachePath(char* out, size_t capacity, const void* key, size_t keySize)
{
    snprintf(out, capacity, "%s/%016llx.bin", gCacheFolder,
            static_cast<unsigned long long>(fnv(key, keySize)));
}

size_t cacheRetrieve(void*, const void* key, size_t keySize, void* value, size_t valueSize)
{
    char path[640];
    cachePath(path, sizeof(path), key, keySize);
    FILE* file = fopen(path, "rb");
    if (file == nullptr)
    {
        return 0;
    }
    uint32_t stored = 0;
    size_t result = 0;
    if (fread(&stored, 4, 1, file) == 1 && stored == keySize)
    {
        ct::Vector<unsigned char> storedKey;
        storedKey.resize(keySize);
        if (fread(storedKey.data(), 1, keySize, file) == keySize &&
                memcmp(storedKey.data(), key, keySize) == 0)
        {
            uint64_t size = 0;
            if (fread(&size, 8, 1, file) == 1)
            {
                if (size <= valueSize && value != nullptr &&
                        fread(value, 1, static_cast<size_t>(size), file) != size)
                {
                    size = 0;
                }
                result = static_cast<size_t>(size);
            }
        }
    }
    fclose(file);
    return result;
}

void cacheInsert(void*, const void* key, size_t keySize, const void* value, size_t valueSize)
{
    char path[640];
    cachePath(path, sizeof(path), key, keySize);
    FILE* file = fopen(path, "wb");
    if (file == nullptr)
    {
        return;
    }
    uint32_t stored = static_cast<uint32_t>(keySize);
    uint64_t size = valueSize;
    fwrite(&stored, 4, 1, file);
    fwrite(key, 1, keySize, file);
    fwrite(&size, 8, 1, file);
    fwrite(value, 1, valueSize, file);
    fclose(file);
}

Driver* driver(const char* what)
{
    if (gState == nullptr || gState->driver == nullptr)
    {
        setError("%s: zp_open has not been called", what);
        return nullptr;
    }
    return gState->driver;
}

template<class H>
H handle(unsigned int value)
{
    return H::from_bits(value);
}

bool outsidePass(const char* what)
{
    if (gState->passOpen || gState->computeOpen)
    {
        setError("%s: not allowed inside a pass", what);
        return false;
    }
    return true;
}

bool inRange(int value, int last) { return value >= 0 && value <= last; }

const char* intern(const char* text)
{
    if (text == nullptr)
    {
        return nullptr;
    }
    for (size_t i = 0; i < gState->names.size(); ++i)
    {
        if (strcmp(gState->names[i], text) == 0)
        {
            return gState->names[i];
        }
    }
    char* copy = static_cast<char*>(malloc(strlen(text) + 1));
    memcpy(copy, text, strlen(text) + 1);
    gState->names.push_back(copy);
    return copy;
}

struct PackReader
{
    const unsigned char* data;
    uint32_t size;
    uint32_t at;
    bool ok;

    uint32_t u32()
    {
        if (!ok || size - at < 4)
        {
            ok = false;
            return 0;
        }
        uint32_t v = static_cast<uint32_t>(data[at]) | static_cast<uint32_t>(data[at + 1]) << 8 |
                     static_cast<uint32_t>(data[at + 2]) << 16 |
                     static_cast<uint32_t>(data[at + 3]) << 24;
        at += 4;
        return v;
    }

    const unsigned char* bytes(uint32_t n)
    {
        if (!ok || size - at < n)
        {
            ok = false;
            return nullptr;
        }
        const unsigned char* p = data + at;
        at += n;
        return p;
    }
};

enum
{
    kSpirv,
    kGlsl,
    kEssl300,
    kEssl310,
    kEssl320,
    kEssl320Inner,
    kSections
};

unsigned int shaderFromPack(const unsigned char* data, uint32_t size, const char* name)
{
    Driver* d = driver("zp_shader_load");
    if (d == nullptr)
    {
        return 0;
    }
    PackReader r = { data, size, 0, data != nullptr };
    const unsigned char* magic = r.bytes(4);
    if (!r.ok || memcmp(magic, "ZPS2", 4) != 0)
    {
        setError("%s: not a shader pack", name);
        return 0;
    }
    uint32_t stage = r.u32();
    uint32_t bindingCount = r.u32();
    if (!r.ok || stage > static_cast<uint32_t>(ShaderStage::Mesh) ||
            bindingCount > ShaderDesc::kMaxBindings)
    {
        setError("%s: a broken shader pack", name);
        return 0;
    }
    ct::Vector<char> text;
    struct Span
    {
        uint32_t at;
        uint32_t size;
    };
    Span names[ShaderDesc::kMaxBindings];
    ShaderBinding bindings[ShaderDesc::kMaxBindings];
    for (uint32_t i = 0; i < bindingCount; ++i)
    {
        uint32_t kind = r.u32();
        bindings[i].slot = r.u32();
        bindings[i].readOnly = (r.u32() & 1) != 0;
        uint32_t length = r.u32();
        const unsigned char* chars = r.bytes(length);
        if (!r.ok || kind > static_cast<uint32_t>(BindingKind::AccelerationStructure))
        {
            setError("%s: a broken binding in the shader pack", name);
            return 0;
        }
        bindings[i].kind = static_cast<BindingKind>(kind);
        names[i] = { static_cast<uint32_t>(text.size()), length };
        for (uint32_t k = 0; k < length; ++k)
        {
            text.push_back(static_cast<char>(chars[k]));
        }
        text.push_back(0);
    }
    Span sections[kSections];
    const unsigned char* spirv = nullptr;
    for (int s = 0; s < kSections; ++s)
    {
        uint32_t n = r.u32();
        const unsigned char* p = r.bytes(n);
        if (!r.ok)
        {
            setError("%s: a broken section in the shader pack", name);
            return 0;
        }
        if (s == kSpirv)
        {
            if (n % 4 != 0)
            {
                setError("%s: the SPIR-V section of the shader pack is not a whole number of words",
                        name);
                return 0;
            }
            spirv = p;
            sections[s] = { 0, n };
            continue;
        }
        sections[s] = { static_cast<uint32_t>(text.size()), n };
        for (uint32_t k = 0; k < n; ++k)
        {
            text.push_back(static_cast<char>(p[k]));
        }
        text.push_back(0);
    }
    for (uint32_t i = 0; i < bindingCount; ++i)
    {
        bindings[i].name = text.data() + names[i].at;
    }
    ct::Vector<uint32_t> words;
    words.resize(sections[kSpirv].size / 4);
    if (sections[kSpirv].size > 0)
    {
        memcpy(words.data(), spirv, words.size() * 4);
    }
    auto source = [&](int s) -> const char*
    { return sections[s].size > 0 ? text.data() + sections[s].at : nullptr; };

    const Caps& caps = d->caps();
    ShaderDesc desc;
    desc.stage = static_cast<ShaderStage>(stage);
    desc.spirv = words.empty() ? nullptr : words.data();
    desc.spirvSize = static_cast<uint32_t>(words.size() * 4);
    desc.bindings = bindingCount > 0 ? bindings : nullptr;
    desc.bindingCount = bindingCount;
    if (!caps.gles)
    {
        desc.source = source(kGlsl);
    }
    else if (caps.versionMajor > 3 || caps.versionMinor >= 2)
    {
        desc.source = source(kEssl320);
        desc.innerSource = source(kEssl320Inner);
    }
    else if (caps.versionMinor == 1)
    {
        desc.source = source(kEssl310);
    }
    else
    {
        desc.source = source(kEssl300);
    }
    desc.debugName = name;
    ShaderHandle h = d->createShader(desc);
    if (!h.valid())
    {
        setError("%s: the driver did not take the shader", name);
        return 0;
    }
    ShaderInfo info;
    for (uint32_t i = 0; i < bindingCount; ++i)
    {
        if (names[i].size >= sizeof(info.bindings[0].name))
        {
            setError("%s: the binding name %s is too long", name, bindings[i].name);
            d->destroy(h);
            return 0;
        }
        info.bindings[i].kind = bindings[i].kind;
        info.bindings[i].slot = bindings[i].slot;
        memcpy(info.bindings[i].name, bindings[i].name, names[i].size + 1);
    }
    info.count = bindingCount;
    gState->shaders.put(h.bits(), info);
    return h.bits();
}

RenderTarget target(unsigned int texture, int mip, int layer)
{
    RenderTarget t;
    t.texture = handle<TextureHandle>(texture);
    t.mip = static_cast<uint32_t>(mip > 0 ? mip : 0);
    t.layer = static_cast<uint32_t>(layer > 0 ? layer : 0);
    return t;
}

const TextureInfo* textureInfo(unsigned int texture, const char* what)
{
    const TextureInfo* info = gState->textures.find(texture);
    if (info == nullptr)
    {
        setError("%s: not a texture", what);
    }
    return info;
}

template<class B>
bool declare(B* table, uint32_t& count, uint32_t capacity, const ShaderInfo::Binding& b)
{
    for (uint32_t i = 0; i < count; ++i)
    {
        if (strcmp(table[i].name, b.name) == 0)
        {
            return true;
        }
    }
    if (count >= capacity)
    {
        return false;
    }
    table[count].name = intern(b.name);
    table[count].slot = b.slot;
    ++count;
    return true;
}

bool declareStorageTexture(PipelineDesc&, const ShaderInfo::Binding&) { return true; }

bool declareStorageTexture(ComputePipelineDesc& desc, const ShaderInfo::Binding& b)
{
    return declare(desc.storageTextures, desc.storageTextureCount,
            ComputePipelineDesc::kMaxStorageTextures, b);
}

template<class D>
bool declareStage(D& desc, unsigned int shader)
{
    if (shader == 0)
    {
        return true;
    }
    const ShaderInfo* info = gState->shaders.find(shader);
    if (info == nullptr)
    {
        setError("zp_pipeline_make: shader %u is not loaded", shader);
        return false;
    }
    for (uint32_t i = 0; i < info->count; ++i)
    {
        const ShaderInfo::Binding& b = info->bindings[i];
        bool ok = true;
        switch (b.kind)
        {
            case BindingKind::UniformBlock:
                ok = declare(desc.uniformBlocks, desc.uniformBlockCount, D::kMaxUniformBlocks, b);
                break;
            case BindingKind::Texture:
                ok = declare(desc.textures, desc.textureCount, D::kMaxTextures, b);
                break;
            case BindingKind::StorageBuffer:
                ok = declare(desc.storageBuffers, desc.storageBufferCount, D::kMaxStorageBuffers,
                        b);
                break;
            case BindingKind::StorageTexture:
                ok = declareStorageTexture(desc, b);
                break;
            default:
                break;
        }
        if (!ok)
        {
            setError("zp_pipeline_make: too many bindings (at %s)", b.name);
            return false;
        }
    }
    return true;
}

uint32_t mipSize(uint32_t size, int mip)
{
    uint32_t s = size >> mip;
    return s > 0 ? s : 1;
}

uint32_t layerCount(const TextureInfo* info)
{
    return info->type == TextureType::TextureCube        ? 6
           : info->type == TextureType::TextureCubeArray ? info->depth * 6
           : info->type == TextureType::Texture3D        ? 1
                                                         : info->depth;
}

bool levelOk(const TextureInfo* info, int mip, int layer, const char* what)
{
    if (mip < 0 || static_cast<uint32_t>(mip) >= info->mipLevels || layer < 0 ||
            static_cast<uint32_t>(layer) >= layerCount(info))
    {
        setError("%s: mip %d, layer %d", what, mip, layer);
        return false;
    }
    return true;
}

size_t levelSize(const TextureInfo* info, int mip)
{
    size_t bytes = levelBytes(info->format, mipSize(info->width, mip), mipSize(info->height, mip));
    return info->type == TextureType::Texture3D ? bytes * mipSize(info->depth, mip) : bytes;
}

bool textureDesc(TextureDesc& desc, int type, int format, int width, int height, int depthOrLayers,
        int mipLevels, int samples, int usage, const char* what)
{
    if (!inRange(type, ZP_TEXTURE_CUBE_ARRAY) || !inRange(format, ZP_FORMAT_RGBA32UI) ||
            format == ZP_FORMAT_NONE || width <= 0 || height <= 0 || mipLevels < 0 || samples < 1 ||
            (usage & ~15) != 0)
    {
        setError("%s: type %d, format %d, %dx%d, %d mips, %d samples, usage %d", what, type, format,
                width, height, mipLevels, samples, usage);
        return false;
    }
    desc.type = static_cast<TextureType>(type);
    desc.format = static_cast<TextureFormat>(format);
    desc.width = static_cast<uint32_t>(width);
    desc.height = static_cast<uint32_t>(height);
    desc.depth = static_cast<uint32_t>(depthOrLayers > 0 ? depthOrLayers : 1);
    desc.mipLevels = static_cast<uint32_t>(mipLevels);
    desc.samples = static_cast<uint32_t>(samples);
    desc.usage = static_cast<uint32_t>(usage);
    return true;
}

void registerTexture(TextureHandle h, const TextureDesc& desc)
{
    uint32_t mips = desc.mipLevels;
    if (mips == 0)
    {
        uint32_t biggest = desc.width > desc.height ? desc.width : desc.height;
        if (desc.type == TextureType::Texture3D && desc.depth > biggest)
        {
            biggest = desc.depth;
        }
        for (mips = 1; biggest > 1; biggest >>= 1)
        {
            ++mips;
        }
    }
    gState->textures.put(h.bits(),
            TextureInfo{ desc.type, desc.format, desc.width, desc.height, desc.depth, mips });
}

uint32_t crc32Update(uint32_t crc, const unsigned char* data, size_t size)
{
    static uint32_t table[256];
    static bool ready = false;
    if (!ready)
    {
        for (uint32_t n = 0; n < 256; ++n)
        {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k)
            {
                c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            table[n] = c;
        }
        ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < size; ++i)
    {
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

void put32(ct::Vector<unsigned char>& out, uint32_t v)
{
    out.push_back(static_cast<unsigned char>(v >> 24));
    out.push_back(static_cast<unsigned char>(v >> 16));
    out.push_back(static_cast<unsigned char>(v >> 8));
    out.push_back(static_cast<unsigned char>(v));
}

void pngChunk(ct::Vector<unsigned char>& out, const char* type,
        const ct::Vector<unsigned char>& body)
{
    put32(out, static_cast<uint32_t>(body.size()));
    size_t start = out.size();
    for (int i = 0; i < 4; ++i)
    {
        out.push_back(static_cast<unsigned char>(type[i]));
    }
    for (size_t i = 0; i < body.size(); ++i)
    {
        out.push_back(body[i]);
    }
    put32(out, crc32Update(0, out.data() + start, out.size() - start));
}

bool writePng(const char* path, const unsigned char* rgba, int width, int height)
{
    ct::Vector<unsigned char> raw;
    for (int y = 0; y < height; ++y)
    {
        raw.push_back(0);
        for (int x = 0; x < width; ++x)
        {
            const unsigned char* p = rgba + (static_cast<size_t>(y) * width + x) * 4;
            raw.push_back(p[0]);
            raw.push_back(p[1]);
            raw.push_back(p[2]);
        }
    }
    ct::Vector<unsigned char> zlib;
    zlib.push_back(0x78);
    zlib.push_back(0x01);
    uint32_t a = 1;
    uint32_t b = 0;
    for (size_t i = 0; i < raw.size(); ++i)
    {
        a = (a + raw[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    for (size_t at = 0; at < raw.size();)
    {
        size_t n = raw.size() - at < 65535 ? raw.size() - at : 65535;
        zlib.push_back(at + n == raw.size() ? 1 : 0);
        zlib.push_back(static_cast<unsigned char>(n));
        zlib.push_back(static_cast<unsigned char>(n >> 8));
        zlib.push_back(static_cast<unsigned char>(~n));
        zlib.push_back(static_cast<unsigned char>(~n >> 8));
        for (size_t i = 0; i < n; ++i)
        {
            zlib.push_back(raw[at + i]);
        }
        at += n;
    }
    put32(zlib, (b << 16) | a);
    ct::Vector<unsigned char> header;
    put32(header, static_cast<uint32_t>(width));
    put32(header, static_cast<uint32_t>(height));
    header.push_back(8);
    header.push_back(2);
    header.push_back(0);
    header.push_back(0);
    header.push_back(0);
    ct::Vector<unsigned char> file;
    const unsigned char signature[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    for (int i = 0; i < 8; ++i)
    {
        file.push_back(signature[i]);
    }
    ct::Vector<unsigned char> none;
    pngChunk(file, "IHDR", header);
    pngChunk(file, "IDAT", zlib);
    pngChunk(file, "IEND", none);
    FILE* out = fopen(path, "wb");
    if (out == nullptr)
    {
        return false;
    }
    bool ok = fwrite(file.data(), 1, file.size(), out) == file.size();
    return fclose(out) == 0 && ok;
}

void closeSwap(SwapInfo* info)
{
#ifdef ZP_HAS_HEADLESS
    headless::closeSurface(&info->surface);
#endif
    if (info->window != nullptr)
    {
        window_destroy(info->window);
    }
    delete info;
}

void closeAll(State* state)
{
    if (state->driver != nullptr)
    {
        for (size_t i = 0; i < state->swaps.size(); ++i)
        {
            state->driver->destroy(handle<SwapchainHandle>(state->swaps[i]->bits));
        }
        destroyDriver(state->driver);
        state->driver = nullptr;
    }
    for (size_t i = 0; i < state->swaps.size(); ++i)
    {
        closeSwap(state->swaps[i]);
    }
    state->swaps.clear();
    for (size_t i = 0; i < state->names.size(); ++i)
    {
        free(state->names[i]);
    }
    state->names.clear();
    for (size_t i = 0; i < state->blocks.size(); ++i)
    {
        free(state->blocks[i]);
    }
    state->blocks.clear();
#ifdef ZP_HAS_HEADLESS
    if (state->headless)
    {
        headless::closeSurface(&state->headlessSurface);
        headless::closeContext(&state->headlessContext);
        return;
    }
#endif
    if (state->window != nullptr)
    {
        window_destroy(state->window);
        state->window = nullptr;
        platform_shutdown();
    }
}

bool openHeadless(State* state, int driverType, int width, int height, bool debug)
{
#ifdef ZP_HAS_HEADLESS
    state->headless = true;
    state->width = static_cast<uint32_t>(width);
    state->height = static_cast<uint32_t>(height);
    state->headlessSurface.width = state->width;
    state->headlessSurface.height = state->height;
    if (driverType == ZP_DRIVER_OPENGL)
    {
#ifdef PRISMA_GLES
        const bool es = true;
#else
        const bool es = false;
#endif
        if (!headless::openContext(&state->headlessContext, es, debug) ||
                !headless::openSurface(&state->headlessContext, state->width, state->height,
                        &state->headlessSurface))
        {
            setError("zp_open: the headless OpenGL context could not be made");
            return false;
        }
    }
    state->gl = headless::glPlatform(&state->headlessSurface);
#ifdef PRISMA_HEADLESS
    state->vulkan = headless::vulkanPlatform(&state->headlessSurface);
#endif
    state->d3d12 = headless::d3d12Platform(&state->headlessSurface);
    return true;
#else
    (void) state;
    (void) driverType;
    (void) width;
    (void) height;
    (void) debug;
    setError("zp_open: this build has no headless mode");
    return false;
#endif
}

bool openWindow(State* state, int driverType, const char* title, int width, int height, bool debug)
{
    if (!platform_init())
    {
        setError("platform: %s", platform_get_error());
        return false;
    }
    WindowConfig config = {};
    config.title = title != nullptr ? title : "prisma";
    config.width = width;
    config.height = height;
    config.x = WINDOW_POS_CENTERED;
    config.y = WINDOW_POS_CENTERED;
    config.monitor = MONITOR_CURRENT;
    config.resizable = false;
    config.vsync = true;
    if (driverType == ZP_DRIVER_VULKAN)
    {
        if (!vulkan_supported())
        {
            setError("zp_open: Vulkan is not supported here");
            platform_shutdown();
            return false;
        }
        config.render = RENDER_VULKAN;
    }
    else if (driverType == ZP_DRIVER_D3D12)
    {
#ifdef _WIN32
        config.render = RENDER_PIXELS;
#else
        setError("zp_open: Direct3D 12 draws to a window only on Windows; use zp_set_headless on "
                 "this system");
        platform_shutdown();
        return false;
#endif
    }
    else
    {
        config.render = RENDER_GL;
        config.gl.debug = debug;
#ifdef PRISMA_GLES
        config.gl.profile = GL_PROFILE_ES;
        config.gl.major = 3;
        config.gl.minor = 2;
#else
        config.gl.profile = GL_PROFILE_CORE;
        config.gl.major = 4;
        config.gl.minor = 6;
#endif
    }
    PlatformWindow* window = window_create(&config);
#ifdef PRISMA_GLES
    for (int minor = 1; window == nullptr && driverType == ZP_DRIVER_OPENGL && minor >= 0; --minor)
    {
        config.gl.minor = minor;
        window = window_create(&config);
    }
#endif
    if (window == nullptr)
    {
        setError("window: %s", platform_get_error());
        platform_shutdown();
        return false;
    }
    state->config = config;
    state->window = window;
    state->gl.user = window;
    state->gl.makeCurrent = makeCurrent;
    state->gl.swapBuffers = swapBuffers;
    state->gl.framebufferSize = framebufferSize;
    state->gl.getProcAddress = gl_proc_address;
    state->vulkan.user = window;
    state->vulkan.instanceExtensions = instanceExtensions;
    state->vulkan.createSurface = createSurface;
    state->vulkan.framebufferSize = framebufferSize;
    state->d3d12.user = window;
    state->d3d12.framebufferSize = framebufferSize;
#ifdef _WIN32
    state->d3d12.window = window_native_handle(window, NATIVE_WINDOW);
#endif
    return true;
}

unsigned int makePipeline(const char* debugName, bool deferred)
{
    const char* what = deferred ? "zp_pipeline_make_deferred" : "zp_pipeline_make";
    Driver* d = driver(what);
    if (d == nullptr)
    {
        return 0;
    }
    PipelineDesc& p = gState->pipeline;
    p.uniformBlockCount = 0;
    p.textureCount = 0;
    p.storageBufferCount = 0;
    if (!declareStage(p, p.vertexShader.bits()) || !declareStage(p, p.fragmentShader.bits()) ||
            !declareStage(p, p.geometryShader.bits()) ||
            !declareStage(p, p.tessControlShader.bits()) ||
            !declareStage(p, p.tessEvalShader.bits()) || !declareStage(p, p.taskShader.bits()) ||
            !declareStage(p, p.meshShader.bits()))
    {
        return 0;
    }
    p.debugName = intern(debugName);
    if (!gState->feedback.empty())
    {
        const char** list =
                static_cast<const char**>(malloc(gState->feedback.size() * sizeof(const char*)));
        for (size_t i = 0; i < gState->feedback.size(); ++i)
        {
            list[i] = gState->feedback[i];
        }
        gState->blocks.push_back(list);
        p.feedbackVaryings = list;
        p.feedbackVaryingCount = static_cast<uint32_t>(gState->feedback.size());
    }
    PipelineHandle h = deferred ? d->createPipelineDeferred(p) : d->createPipeline(p);
    if (!h.valid())
    {
        setError("%s: the driver did not make %s", what,
                debugName != nullptr ? debugName : "the pipeline");
    }
    return h.bits();
}

template<class D>
void addSpecialization(D& desc, int id, uint32_t bits)
{
    if (desc.specializationConstantCount >= kMaxSpecializationConstants || id < 0)
    {
        setError("specialization constant %d: no room or a negative id", id);
        return;
    }
    SpecializationConstant& c = desc.specializationConstants[desc.specializationConstantCount++];
    c.id = static_cast<uint32_t>(id);
    c.u = bits;
}

uint32_t floatBits(float value)
{
    uint32_t bits = 0;
    memcpy(&bits, &value, 4);
    return bits;
}

SwapInfo* findSwap(unsigned int bits)
{
    if (gState != nullptr)
    {
        for (size_t i = 0; i < gState->swaps.size(); ++i)
        {
            if (gState->swaps[i]->bits == bits)
            {
                return gState->swaps[i];
            }
        }
    }
    return nullptr;
}

bool inBuffer(const char* what, int offset, size_t bytes)
{
    if (gState->mapped == nullptr)
    {
        setError("%s: no buffer is mapped", what);
        return false;
    }
    if (offset < 0 || static_cast<size_t>(offset) + bytes > gState->mappedSize)
    {
        setError("%s: %zu bytes at %d outside the mapped %u", what, bytes, offset,
                gState->mappedSize);
        return false;
    }
    return true;
}

void mapWrite(const char* what, int offset, const void* data, int count, int elementSize)
{
    if (count < 0 || data == nullptr ||
            !inBuffer(what, offset, static_cast<size_t>(count) * elementSize))
    {
        return;
    }
    memcpy(gState->mapped + offset, data, static_cast<size_t>(count) * elementSize);
}
} // namespace

extern "C"
{

    void zp_set_headless(bool headless) { gHeadless = headless; }

    void zp_set_async_queues(bool enabled) { gAsyncQueues = enabled; }

    void zp_set_web_profile(bool enabled) { gWebProfile = enabled; }

    void zp_set_window_color_space(int colorSpace)
    {
        gColorSpace = inRange(colorSpace, ZP_COLOR_SPACE_HDR_LINEAR) ? colorSpace : 0;
    }

    void zp_set_pipeline_cache_folder(const char* path)
    {
        snprintf(gCacheFolder, sizeof(gCacheFolder), "%s", path != nullptr ? path : "");
    }

    bool zp_is_driver_supported(int driverType)
    {
        return inRange(driverType, ZP_DRIVER_D3D12) &&
               isDriverSupported(static_cast<DriverType>(driverType));
    }

    bool zp_open(int driverType, const char* title, int width, int height, bool debug)
    {
        if (gState != nullptr)
        {
            setError("zp_open: already open");
            return false;
        }
        if (!inRange(driverType, ZP_DRIVER_D3D12) || driverType == ZP_DRIVER_NULL)
        {
            setError("zp_open: driver type %d", driverType);
            return false;
        }
        width = width > 0 ? width : 800;
        height = height > 0 ? height : 600;

        State* state = new State();
        gState = state;
        state->driverType = driverType;
        state->startTime = time_seconds();
        const bool opened = gHeadless ? openHeadless(state, driverType, width, height, debug)
                                      : openWindow(state, driverType, title, width, height, debug);
        if (!opened)
        {
            if (state->headless)
            {
                closeAll(state);
            }
            memcpy(gEarlyError, state->error, sizeof(gEarlyError));
            gState = nullptr;
            delete state;
            return false;
        }

        DriverDesc desc;
        desc.type = static_cast<DriverType>(driverType);
        desc.gl = &state->gl;
        desc.vulkan = &state->vulkan;
        desc.d3d12 = &state->d3d12;
        desc.log = driverLog;
        desc.debug = debug;
        desc.webProfile = gWebProfile;
        desc.asyncQueues = gAsyncQueues;
        desc.windowColorSpace = static_cast<ColorSpace>(gColorSpace);
        if (gCacheFolder[0] != 0)
        {
            desc.blobCache.retrieve = cacheRetrieve;
            desc.blobCache.insert = cacheInsert;
        }
        DriverError error = DriverError::None;
        state->driver = createDriver(desc, &error);
        if (state->driver == nullptr)
        {
            setError("driver: %s", driverErrorText(error));
            memcpy(gEarlyError, state->error, sizeof(gEarlyError));
            closeAll(state);
            gState = nullptr;
            delete state;
            return false;
        }
        return true;
    }

    void zp_close(void)
    {
        if (gState == nullptr)
        {
            return;
        }
        closeAll(gState);
        delete gState;
        gState = nullptr;
    }

    int zp_error(unsigned char* text, int capacity)
    {
        const char* e = gState != nullptr ? gState->error : gEarlyError;
        int n = static_cast<int>(strlen(e));
        if (text != nullptr && capacity > 0)
        {
            memcpy(text, e, static_cast<size_t>(n < capacity ? n : capacity));
        }
        return n;
    }

    int zp_driver_type(void)
    {
        return gState != nullptr ? static_cast<int>(gState->driver->type()) : ZP_DRIVER_NULL;
    }

    bool zp_should_close(void)
    {
        if (gState == nullptr)
        {
            return true;
        }
        return gState->shouldClose ||
               (gState->window != nullptr && window_should_close(gState->window));
    }

    void zp_set_should_close(bool close)
    {
        if (gState != nullptr)
        {
            gState->shouldClose = close;
        }
    }

    int zp_width(void)
    {
        if (gState == nullptr)
        {
            return 0;
        }
        if (gState->headless)
        {
            return static_cast<int>(gState->width);
        }
        int w = 0;
        int h = 0;
        window_get_framebuffer_size(gState->window, &w, &h);
        return w;
    }

    int zp_height(void)
    {
        if (gState == nullptr)
        {
            return 0;
        }
        if (gState->headless)
        {
            return static_cast<int>(gState->height);
        }
        int w = 0;
        int h = 0;
        window_get_framebuffer_size(gState->window, &w, &h);
        return h;
    }

    double zp_time(void) { return gState != nullptr ? time_seconds() - gState->startTime : 0.0; }

    void zp_set_vsync(bool enabled, bool mailbox)
    {
        if (Driver* d = driver("zp_set_vsync"))
        {
            if (d->type() == DriverType::OpenGL && gState->window != nullptr)
            {
                window_set_vsync(gState->window, enabled);
            }
            d->setVSync(enabled, mailbox);
        }
    }

    bool zp_device_lost(void)
    {
        Driver* d = driver("zp_device_lost");
        return d != nullptr && d->deviceLost();
    }

    void zp_release_surface(void)
    {
        if (Driver* d = driver("zp_release_surface"))
        {
            d->releaseSurface();
        }
    }

    void zp_save_pipeline_cache(void)
    {
        if (Driver* d = driver("zp_save_pipeline_cache"))
        {
            d->savePipelineCache();
        }
    }

    int zp_window_color_space(void)
    {
        Driver* d = driver("zp_window_color_space");
        return d != nullptr ? static_cast<int>(d->windowColorSpace()) : 0;
    }

    double zp_memory_budget(void)
    {
        Driver* d = driver("zp_memory_budget");
        return d != nullptr ? static_cast<double>(d->memoryUsage().budget) : 0.0;
    }

    double zp_memory_usage(void)
    {
        Driver* d = driver("zp_memory_usage");
        return d != nullptr ? static_cast<double>(d->memoryUsage().usage) : 0.0;
    }


    bool zp_caps_gles(void)
    {
        Driver* d = driver("zp_caps_gles");
        return d != nullptr && d->caps().gles;
    }

    int zp_caps_version_major(void)
    {
        Driver* d = driver("zp_caps_version_major");
        return d != nullptr ? static_cast<int>(d->caps().versionMajor) : 0;
    }

    int zp_caps_version_minor(void)
    {
        Driver* d = driver("zp_caps_version_minor");
        return d != nullptr ? static_cast<int>(d->caps().versionMinor) : 0;
    }

    bool zp_caps_compute(void)
    {
        Driver* d = driver("zp_caps_compute");
        return d != nullptr && d->caps().compute;
    }

    bool zp_caps_geometry_shaders(void)
    {
        Driver* d = driver("zp_caps_geometry_shaders");
        return d != nullptr && d->caps().geometryShaders;
    }

    bool zp_caps_tessellation(void)
    {
        Driver* d = driver("zp_caps_tessellation");
        return d != nullptr && d->caps().tessellation;
    }

    bool zp_caps_multiple_windows(void)
    {
        Driver* d = driver("zp_caps_multiple_windows");
        return d != nullptr && d->caps().multipleWindows;
    }

    bool zp_caps_indirect_draw(void)
    {
        Driver* d = driver("zp_caps_indirect_draw");
        return d != nullptr && d->caps().indirectDraw;
    }

    bool zp_caps_indirect_count(void)
    {
        Driver* d = driver("zp_caps_indirect_count");
        return d != nullptr && d->caps().indirectCount;
    }

    bool zp_caps_base_vertex(void)
    {
        Driver* d = driver("zp_caps_base_vertex");
        return d != nullptr && d->caps().baseVertex;
    }

    bool zp_caps_base_instance(void)
    {
        Driver* d = driver("zp_caps_base_instance");
        return d != nullptr && d->caps().baseInstance;
    }

    bool zp_caps_transform_feedback(void)
    {
        Driver* d = driver("zp_caps_transform_feedback");
        return d != nullptr && d->caps().transformFeedback;
    }

    bool zp_caps_storage_buffers_in_graphics(void)
    {
        Driver* d = driver("zp_caps_storage_buffers_in_graphics");
        return d != nullptr && d->caps().storageBuffersInGraphics;
    }

    bool zp_caps_storage_writes_in_graphics(void)
    {
        Driver* d = driver("zp_caps_storage_writes_in_graphics");
        return d != nullptr && d->caps().storageWritesInGraphics;
    }

    bool zp_caps_storage_writes_in_vertex_stages(void)
    {
        Driver* d = driver("zp_caps_storage_writes_in_vertex_stages");
        return d != nullptr && d->caps().storageWritesInVertexStages;
    }

    bool zp_caps_debug_output(void)
    {
        Driver* d = driver("zp_caps_debug_output");
        return d != nullptr && d->caps().debugOutput;
    }

    bool zp_caps_float_color_targets(void)
    {
        Driver* d = driver("zp_caps_float_color_targets");
        return d != nullptr && d->caps().floatColorTargets;
    }

    bool zp_caps_half_float_color_targets(void)
    {
        Driver* d = driver("zp_caps_half_float_color_targets");
        return d != nullptr && d->caps().halfFloatColorTargets;
    }

    bool zp_caps_float_linear_filtering(void)
    {
        Driver* d = driver("zp_caps_float_linear_filtering");
        return d != nullptr && d->caps().floatLinearFiltering;
    }

    bool zp_caps_wireframe(void)
    {
        Driver* d = driver("zp_caps_wireframe");
        return d != nullptr && d->caps().wireframe;
    }

    bool zp_caps_independent_blend(void)
    {
        Driver* d = driver("zp_caps_independent_blend");
        return d != nullptr && d->caps().independentBlend;
    }

    bool zp_caps_texture_bc(void)
    {
        Driver* d = driver("zp_caps_texture_bc");
        return d != nullptr && d->caps().textureBC;
    }

    bool zp_caps_texture_etc2(void)
    {
        Driver* d = driver("zp_caps_texture_etc2");
        return d != nullptr && d->caps().textureETC2;
    }

    bool zp_caps_texture_astc(void)
    {
        Driver* d = driver("zp_caps_texture_astc");
        return d != nullptr && d->caps().textureASTC;
    }

    bool zp_caps_cube_arrays(void)
    {
        Driver* d = driver("zp_caps_cube_arrays");
        return d != nullptr && d->caps().cubeArrays;
    }

    bool zp_caps_compressed_texture_copy(void)
    {
        Driver* d = driver("zp_caps_compressed_texture_copy");
        return d != nullptr && d->caps().compressedTextureCopy;
    }

    bool zp_caps_occlusion_queries(void)
    {
        Driver* d = driver("zp_caps_occlusion_queries");
        return d != nullptr && d->caps().occlusionQueries;
    }

    bool zp_caps_timer_queries(void)
    {
        Driver* d = driver("zp_caps_timer_queries");
        return d != nullptr && d->caps().timerQueries;
    }

    bool zp_caps_pipeline_cache(void)
    {
        Driver* d = driver("zp_caps_pipeline_cache");
        return d != nullptr && d->caps().pipelineCache;
    }

    bool zp_caps_bindless(void)
    {
        Driver* d = driver("zp_caps_bindless");
        return d != nullptr && d->caps().bindless;
    }

    int zp_caps_max_bindless_textures(void)
    {
        Driver* d = driver("zp_caps_max_bindless_textures");
        return d != nullptr ? static_cast<int>(d->caps().maxBindlessTextures) : 0;
    }

    int zp_caps_max_bindless_samplers(void)
    {
        Driver* d = driver("zp_caps_max_bindless_samplers");
        return d != nullptr ? static_cast<int>(d->caps().maxBindlessSamplers) : 0;
    }

    bool zp_caps_buffer_address(void)
    {
        Driver* d = driver("zp_caps_buffer_address");
        return d != nullptr && d->caps().bufferAddress;
    }

    bool zp_caps_memoryless_targets(void)
    {
        Driver* d = driver("zp_caps_memoryless_targets");
        return d != nullptr && d->caps().memorylessTargets;
    }

    bool zp_caps_texture_views(void)
    {
        Driver* d = driver("zp_caps_texture_views");
        return d != nullptr && d->caps().textureViews;
    }

    bool zp_caps_command_lists(void)
    {
        Driver* d = driver("zp_caps_command_lists");
        return d != nullptr && d->caps().commandLists;
    }

    bool zp_caps_memory_budget(void)
    {
        Driver* d = driver("zp_caps_memory_budget");
        return d != nullptr && d->caps().memoryBudget;
    }

    bool zp_caps_memory_aliasing(void)
    {
        Driver* d = driver("zp_caps_memory_aliasing");
        return d != nullptr && d->caps().memoryAliasing;
    }

    bool zp_caps_depth_clamp(void)
    {
        Driver* d = driver("zp_caps_depth_clamp");
        return d != nullptr && d->caps().depthClamp;
    }

    bool zp_caps_depth_bias_clamp(void)
    {
        Driver* d = driver("zp_caps_depth_bias_clamp");
        return d != nullptr && d->caps().depthBiasClamp;
    }

    bool zp_caps_sample_shading(void)
    {
        Driver* d = driver("zp_caps_sample_shading");
        return d != nullptr && d->caps().sampleShading;
    }

    bool zp_caps_dual_source_blend(void)
    {
        Driver* d = driver("zp_caps_dual_source_blend");
        return d != nullptr && d->caps().dualSourceBlend;
    }

    bool zp_caps_mesh_shaders(void)
    {
        Driver* d = driver("zp_caps_mesh_shaders");
        return d != nullptr && d->caps().meshShaders;
    }

    int zp_caps_max_mesh_groups(void)
    {
        Driver* d = driver("zp_caps_max_mesh_groups");
        return d != nullptr ? static_cast<int>(d->caps().maxMeshGroups) : 0;
    }

    bool zp_caps_ray_query(void)
    {
        Driver* d = driver("zp_caps_ray_query");
        return d != nullptr && d->caps().rayQuery;
    }

    bool zp_caps_async_compute(void)
    {
        Driver* d = driver("zp_caps_async_compute");
        return d != nullptr && d->caps().asyncCompute;
    }

    bool zp_caps_async_transfer(void)
    {
        Driver* d = driver("zp_caps_async_transfer");
        return d != nullptr && d->caps().asyncTransfer;
    }

    int zp_caps_max_texture_size(void)
    {
        Driver* d = driver("zp_caps_max_texture_size");
        return d != nullptr ? static_cast<int>(d->caps().maxTextureSize) : 0;
    }

    int zp_caps_max_cube_texture_size(void)
    {
        Driver* d = driver("zp_caps_max_cube_texture_size");
        return d != nullptr ? static_cast<int>(d->caps().maxCubeTextureSize) : 0;
    }

    int zp_caps_max_3d_texture_size(void)
    {
        Driver* d = driver("zp_caps_max_3d_texture_size");
        return d != nullptr ? static_cast<int>(d->caps().max3DTextureSize) : 0;
    }

    int zp_caps_max_array_layers(void)
    {
        Driver* d = driver("zp_caps_max_array_layers");
        return d != nullptr ? static_cast<int>(d->caps().maxArrayLayers) : 0;
    }

    int zp_caps_max_texture_bindings(void)
    {
        Driver* d = driver("zp_caps_max_texture_bindings");
        return d != nullptr ? static_cast<int>(d->caps().maxTextureBindings) : 0;
    }

    int zp_caps_max_stage_textures(void)
    {
        Driver* d = driver("zp_caps_max_stage_textures");
        return d != nullptr ? static_cast<int>(d->caps().maxStageTextures) : 0;
    }

    int zp_caps_max_uniform_bindings(void)
    {
        Driver* d = driver("zp_caps_max_uniform_bindings");
        return d != nullptr ? static_cast<int>(d->caps().maxUniformBindings) : 0;
    }

    int zp_caps_max_stage_uniform_blocks(void)
    {
        Driver* d = driver("zp_caps_max_stage_uniform_blocks");
        return d != nullptr ? static_cast<int>(d->caps().maxStageUniformBlocks) : 0;
    }

    int zp_caps_max_uniform_block_size(void)
    {
        Driver* d = driver("zp_caps_max_uniform_block_size");
        return d != nullptr ? static_cast<int>(d->caps().maxUniformBlockSize) : 0;
    }

    int zp_caps_max_vertex_stride(void)
    {
        Driver* d = driver("zp_caps_max_vertex_stride");
        return d != nullptr ? static_cast<int>(d->caps().maxVertexStride) : 0;
    }

    int zp_caps_max_color_targets(void)
    {
        Driver* d = driver("zp_caps_max_color_targets");
        return d != nullptr ? static_cast<int>(d->caps().maxColorTargets) : 0;
    }

    int zp_caps_max_samples(void)
    {
        Driver* d = driver("zp_caps_max_samples");
        return d != nullptr ? static_cast<int>(d->caps().maxSamples) : 1;
    }

    int zp_caps_max_patch_control_points(void)
    {
        Driver* d = driver("zp_caps_max_patch_control_points");
        return d != nullptr ? static_cast<int>(d->caps().maxPatchControlPoints) : 0;
    }

    int zp_caps_uniform_buffer_offset_alignment(void)
    {
        Driver* d = driver("zp_caps_uniform_buffer_offset_alignment");
        return d != nullptr ? static_cast<int>(d->caps().uniformBufferOffsetAlignment) : 1;
    }

    int zp_caps_storage_buffer_offset_alignment(void)
    {
        Driver* d = driver("zp_caps_storage_buffer_offset_alignment");
        return d != nullptr ? static_cast<int>(d->caps().storageBufferOffsetAlignment) : 1;
    }

    int zp_caps_max_compute_storage_buffers(void)
    {
        Driver* d = driver("zp_caps_max_compute_storage_buffers");
        return d != nullptr ? static_cast<int>(d->caps().maxComputeStorageBuffers) : 0;
    }

    int zp_caps_max_compute_storage_textures(void)
    {
        Driver* d = driver("zp_caps_max_compute_storage_textures");
        return d != nullptr ? static_cast<int>(d->caps().maxComputeStorageTextures) : 0;
    }

    int zp_caps_max_compute_invocations(void)
    {
        Driver* d = driver("zp_caps_max_compute_invocations");
        return d != nullptr ? static_cast<int>(d->caps().maxComputeInvocations) : 0;
    }

    int zp_caps_max_compute_output_resources(void)
    {
        Driver* d = driver("zp_caps_max_compute_output_resources");
        return d != nullptr ? static_cast<int>(d->caps().maxComputeOutputResources) : 0;
    }

    float zp_caps_max_anisotropy(void)
    {
        Driver* d = driver("zp_caps_max_anisotropy");
        return d != nullptr ? d->caps().maxAnisotropy : 0.0f;
    }

    unsigned int zp_buffer_create(int usage, int update, int indexFormat, int size)
    {
        Driver* d = driver("zp_buffer_create");
        if (d == nullptr)
        {
            return 0;
        }
        if (!inRange(usage, ZP_BUFFER_INDIRECT) || !inRange(update, ZP_UPDATE_STREAM) ||
                !inRange(indexFormat, ZP_INDEX_U32) || size <= 0)
        {
            setError("zp_buffer_create: usage %d, update %d, index format %d, size %d", usage,
                    update, indexFormat, size);
            return 0;
        }
        BufferDesc desc;
        desc.usage = static_cast<BufferUsage>(usage);
        desc.update = static_cast<BufferUpdate>(update);
        desc.indexFormat = static_cast<IndexFormat>(indexFormat);
        desc.size = static_cast<uint32_t>(size);
        return d->createBuffer(desc).bits();
    }

    static void bufferUpdate(unsigned int buffer, int offset, const void* data, int count,
            int elementSize, const char* what)
    {
        Driver* d = driver(what);
        if (d == nullptr || !outsidePass(what))
        {
            return;
        }
        if (data == nullptr || offset < 0 || count < 0)
        {
            setError("%s: offset %d, count %d", what, offset, count);
            return;
        }
        d->updateBuffer(handle<BufferHandle>(buffer), static_cast<uint32_t>(offset), data,
                static_cast<uint32_t>(count) * static_cast<uint32_t>(elementSize));
    }

    void zp_buffer_update_f32(unsigned int buffer, int offset, const float* data, int count)
    {
        bufferUpdate(buffer, offset, data, count, 4, "zp_buffer_update_f32");
    }

    void zp_buffer_update_i32(unsigned int buffer, int offset, const int* data, int count)
    {
        bufferUpdate(buffer, offset, data, count, 4, "zp_buffer_update_i32");
    }

    void zp_buffer_update_u16(unsigned int buffer, int offset, const unsigned short* data,
            int count)
    {
        bufferUpdate(buffer, offset, data, count, 2, "zp_buffer_update_u16");
    }

    void zp_buffer_update_u8(unsigned int buffer, int offset, const unsigned char* data, int count)
    {
        bufferUpdate(buffer, offset, data, count, 1, "zp_buffer_update_u8");
    }

    static void bufferReplace(unsigned int buffer, const void* data, int count, int elementSize,
            const char* what)
    {
        Driver* d = driver(what);
        if (d == nullptr || !outsidePass(what))
        {
            return;
        }
        if (data == nullptr || count < 0)
        {
            setError("%s: count %d", what, count);
            return;
        }
        d->replaceBuffer(handle<BufferHandle>(buffer), data,
                static_cast<uint32_t>(count) * static_cast<uint32_t>(elementSize));
    }

    void zp_buffer_replace_f32(unsigned int buffer, const float* data, int count)
    {
        bufferReplace(buffer, data, count, 4, "zp_buffer_replace_f32");
    }

    void zp_buffer_replace_i32(unsigned int buffer, const int* data, int count)
    {
        bufferReplace(buffer, data, count, 4, "zp_buffer_replace_i32");
    }

    void zp_buffer_replace_u16(unsigned int buffer, const unsigned short* data, int count)
    {
        bufferReplace(buffer, data, count, 2, "zp_buffer_replace_u16");
    }

    void zp_buffer_replace_u8(unsigned int buffer, const unsigned char* data, int count)
    {
        bufferReplace(buffer, data, count, 1, "zp_buffer_replace_u8");
    }

    bool zp_buffer_map(unsigned int buffer, int offset, int size)
    {
        Driver* d = driver("zp_buffer_map");
        if (d == nullptr || !outsidePass("zp_buffer_map"))
        {
            return false;
        }
        if (offset < 0 || size <= 0 || gState->mapped != nullptr)
        {
            setError("zp_buffer_map: offset %d, size %d, or a buffer is already mapped", offset,
                    size);
            return false;
        }
        void* p = d->mapBuffer(handle<BufferHandle>(buffer), static_cast<uint32_t>(offset),
                static_cast<uint32_t>(size));
        if (p == nullptr)
        {
            setError("zp_buffer_map: the driver could not map the buffer");
            return false;
        }
        gState->mapped = static_cast<unsigned char*>(p);
        gState->mappedSize = static_cast<uint32_t>(size);
        gState->mappedBuffer = buffer;
        return true;
    }

    void zp_buffer_map_write_f32(int offset, const float* data, int count)
    {
        mapWrite("zp_buffer_map_write_f32", offset, data, count, 4);
    }

    void zp_buffer_map_write_i32(int offset, const int* data, int count)
    {
        mapWrite("zp_buffer_map_write_i32", offset, data, count, 4);
    }

    void zp_buffer_map_write_u16(int offset, const unsigned short* data, int count)
    {
        mapWrite("zp_buffer_map_write_u16", offset, data, count, 2);
    }

    void zp_buffer_map_write_u8(int offset, const unsigned char* data, int count)
    {
        mapWrite("zp_buffer_map_write_u8", offset, data, count, 1);
    }

    void zp_buffer_unmap(unsigned int buffer)
    {
        if (Driver* d = driver("zp_buffer_unmap"))
        {
            d->unmapBuffer(handle<BufferHandle>(buffer));
            if (gState->mapped != nullptr && gState->mappedBuffer == buffer)
            {
                gState->mapped = nullptr;
                gState->mappedSize = 0;
                gState->mappedBuffer = 0;
            }
        }
    }

    void zp_copy_buffer(unsigned int source, int sourceOffset, unsigned int destination,
            int destinationOffset, int size)
    {
        Driver* d = driver("zp_copy_buffer");
        if (d == nullptr || !outsidePass("zp_copy_buffer"))
        {
            return;
        }
        if (sourceOffset < 0 || destinationOffset < 0 || size < 0)
        {
            setError("zp_copy_buffer: a negative offset or size");
            return;
        }
        d->copyBuffer(handle<BufferHandle>(source), static_cast<uint32_t>(sourceOffset),
                handle<BufferHandle>(destination), static_cast<uint32_t>(destinationOffset),
                static_cast<uint32_t>(size));
    }

    void zp_fill_buffer(unsigned int buffer, int offset, int size, int value)
    {
        Driver* d = driver("zp_fill_buffer");
        if (d == nullptr || !outsidePass("zp_fill_buffer"))
        {
            return;
        }
        if (offset < 0 || size < 0 || (offset & 3) != 0 || (size & 3) != 0)
        {
            setError("zp_fill_buffer: offset %d and size %d must be multiples of four", offset,
                    size);
            return;
        }
        d->fillBuffer(handle<BufferHandle>(buffer), static_cast<uint32_t>(offset),
                static_cast<uint32_t>(size), static_cast<uint32_t>(value));
    }

    long long zp_buffer_address(unsigned int buffer)
    {
        Driver* d = driver("zp_buffer_address");
        return d != nullptr ? static_cast<long long>(d->bufferAddress(handle<BufferHandle>(buffer)))
                            : 0;
    }

    void zp_buffer_destroy(unsigned int buffer)
    {
        if (Driver* d = driver("zp_buffer_destroy"))
        {
            d->destroy(handle<BufferHandle>(buffer));
        }
    }

    unsigned int zp_texture_create(int type, int format, int width, int height, int depthOrLayers,
            int mipLevels, int samples, int usage)
    {
        return zp_texture_create_ex(type, format, width, height, depthOrLayers, mipLevels, samples,
                usage, 0, nullptr, 0);
    }

    unsigned int zp_texture_create_ex(int type, int format, int width, int height,
            int depthOrLayers, int mipLevels, int samples, int usage, unsigned int alias,
            const int* viewFormats, int viewFormatCount)
    {
        Driver* d = driver("zp_texture_create");
        if (d == nullptr)
        {
            return 0;
        }
        TextureDesc desc;
        if (!textureDesc(desc, type, format, width, height, depthOrLayers, mipLevels, samples,
                    usage, "zp_texture_create"))
        {
            return 0;
        }
        TextureFormat views[kMaxViewFormats];
        if (viewFormatCount < 0 || viewFormatCount > static_cast<int>(kMaxViewFormats) ||
                (viewFormatCount > 0 && viewFormats == nullptr))
        {
            setError("zp_texture_create: %d view formats", viewFormatCount);
            return 0;
        }
        for (int i = 0; i < viewFormatCount; ++i)
        {
            if (!inRange(viewFormats[i], ZP_FORMAT_RGBA32UI) || viewFormats[i] == ZP_FORMAT_NONE)
            {
                setError("zp_texture_create: view format %d", viewFormats[i]);
                return 0;
            }
            views[i] = static_cast<TextureFormat>(viewFormats[i]);
        }
        desc.viewFormats = viewFormatCount > 0 ? views : nullptr;
        desc.viewFormatCount = static_cast<uint32_t>(viewFormatCount);
        desc.alias = handle<TextureHandle>(alias);
        TextureHandle h = d->createTexture(desc);
        if (h.valid())
        {
            registerTexture(h, desc);
        }
        return h.bits();
    }

    void zp_texture_prepare(int type, int format, int width, int height, int depthOrLayers,
            int mipLevels, int samples, int usage)
    {
        Driver* d = driver("zp_texture_prepare");
        TextureDesc desc;
        if (d != nullptr && textureDesc(desc, type, format, width, height, depthOrLayers, mipLevels,
                                    samples, usage, "zp_texture_prepare"))
        {
            d->prepareTexture(desc);
        }
    }

    unsigned int zp_texture_view(unsigned int source, int format, const char* debugName)
    {
        Driver* d = driver("zp_texture_view");
        if (d == nullptr)
        {
            return 0;
        }
        const TextureInfo* info = textureInfo(source, "zp_texture_view");
        if (info == nullptr || !inRange(format, ZP_FORMAT_RGBA32UI) || format == ZP_FORMAT_NONE)
        {
            return 0;
        }
        TextureHandle h = d->createTextureView(handle<TextureHandle>(source),
                static_cast<TextureFormat>(format), debugName);
        if (h.valid())
        {
            TextureInfo view = *info;
            view.format = static_cast<TextureFormat>(format);
            gState->textures.put(h.bits(), view);
        }
        return h.bits();
    }

    void zp_texture_update(unsigned int texture, int mip, int layer, const unsigned char* data,
            int size)
    {
        const char* what = "zp_texture_update";
        Driver* d = driver(what);
        if (d == nullptr || !outsidePass(what))
        {
            return;
        }
        const TextureInfo* info = textureInfo(texture, what);
        if (info == nullptr || !levelOk(info, mip, layer, what))
        {
            return;
        }
        size_t need = levelSize(info, mip);
        if (data == nullptr || size < 0 || static_cast<size_t>(size) < need)
        {
            setError("%s: %d bytes for a level of %zu", what, size, need);
            return;
        }
        d->updateTexture(handle<TextureHandle>(texture), static_cast<uint32_t>(mip),
                static_cast<uint32_t>(layer), data);
    }

    void zp_texture_update_region_ex(unsigned int texture, int mip, int layer, int x, int y,
            int width, int height, int depth, int rowLength, int imageHeight,
            const unsigned char* data, int size)
    {
        const char* what = "zp_texture_update_region";
        Driver* d = driver(what);
        if (d == nullptr || !outsidePass(what))
        {
            return;
        }
        const TextureInfo* info = textureInfo(texture, what);
        if (info == nullptr || !levelOk(info, mip, layer, what))
        {
            return;
        }
        TextureRegion region;
        region.mip = static_cast<uint32_t>(mip);
        region.layer = static_cast<uint32_t>(layer);
        region.x = static_cast<uint32_t>(x);
        region.y = static_cast<uint32_t>(y);
        region.width = static_cast<uint32_t>(width);
        region.height = static_cast<uint32_t>(height);
        region.depth = static_cast<uint32_t>(depth > 0 ? depth : 1);
        region.rowLength = static_cast<uint32_t>(rowLength > 0 ? rowLength : 0);
        region.imageHeight = static_cast<uint32_t>(imageHeight > 0 ? imageHeight : 0);
        if (x < 0 || y < 0 || width <= 0 || height <= 0 ||
                !validRegion(info->format, mipSize(info->width, mip), mipSize(info->height, mip),
                        region))
        {
            setError("%s: region %d,%d %dx%d", what, x, y, width, height);
            return;
        }
        const uint32_t rows = region.imageHeight > 0 ? region.imageHeight : region.height;
        const uint32_t texels = region.rowLength > 0 ? region.rowLength : region.width;
        size_t need = levelBytes(info->format, texels, rows) * (region.depth - 1) +
                      levelBytes(info->format, texels, region.height);
        if (data == nullptr || size < 0 || static_cast<size_t>(size) < need)
        {
            setError("%s: %d bytes for a region of %zu", what, size, need);
            return;
        }
        d->updateTextureRegion(handle<TextureHandle>(texture), region, data);
    }

    void zp_texture_update_region(unsigned int texture, int mip, int layer, int x, int y, int width,
            int height, const unsigned char* data, int size)
    {
        zp_texture_update_region_ex(texture, mip, layer, x, y, width, height, 1, 0, 0, data, size);
    }

    void zp_texture_update_f32(unsigned int texture, int mip, int layer, const float* data,
            int count)
    {
        zp_texture_update(texture, mip, layer, reinterpret_cast<const unsigned char*>(data),
                count >= 0 && count < (1 << 29) ? count * 4 : -1);
    }

    void zp_texture_update_region_f32(unsigned int texture, int mip, int layer, int x, int y,
            int width, int height, const float* data, int count)
    {
        zp_texture_update_region(texture, mip, layer, x, y, width, height,
                reinterpret_cast<const unsigned char*>(data),
                count >= 0 && count < (1 << 29) ? count * 4 : -1);
    }

    void zp_texture_update_region_i32(unsigned int texture, int mip, int layer, int x, int y,
            int width, int height, const int* data, int count)
    {
        zp_texture_update_region(texture, mip, layer, x, y, width, height,
                reinterpret_cast<const unsigned char*>(data),
                count >= 0 && count < (1 << 29) ? count * 4 : -1);
    }

    void zp_texture_generate_mipmaps(unsigned int texture)
    {
        Driver* d = driver("zp_texture_generate_mipmaps");
        if (d != nullptr && outsidePass("zp_texture_generate_mipmaps"))
        {
            d->generateMipmaps(handle<TextureHandle>(texture));
        }
    }

    void zp_copy_texture(unsigned int source, int sourceMip, int sourceLayer, int sourceX,
            int sourceY, unsigned int destination, int destinationMip, int destinationLayer,
            int destinationX, int destinationY, int width, int height)
    {
        Driver* d = driver("zp_copy_texture");
        if (d == nullptr || !outsidePass("zp_copy_texture"))
        {
            return;
        }
        if (sourceMip < 0 || sourceLayer < 0 || sourceX < 0 || sourceY < 0 || destinationMip < 0 ||
                destinationLayer < 0 || destinationX < 0 || destinationY < 0 || width < 0 ||
                height < 0)
        {
            setError("zp_copy_texture: a negative value");
            return;
        }
        TextureCopy copy;
        copy.source = handle<TextureHandle>(source);
        copy.sourceMip = static_cast<uint32_t>(sourceMip);
        copy.sourceLayer = static_cast<uint32_t>(sourceLayer);
        copy.sourceX = static_cast<uint32_t>(sourceX);
        copy.sourceY = static_cast<uint32_t>(sourceY);
        copy.destination = handle<TextureHandle>(destination);
        copy.destinationMip = static_cast<uint32_t>(destinationMip);
        copy.destinationLayer = static_cast<uint32_t>(destinationLayer);
        copy.destinationX = static_cast<uint32_t>(destinationX);
        copy.destinationY = static_cast<uint32_t>(destinationY);
        copy.width = static_cast<uint32_t>(width);
        copy.height = static_cast<uint32_t>(height);
        d->copyTexture(copy);
    }

    void zp_texture_clear_depth(unsigned int texture, float depth)
    {
        if (Driver* d = driver("zp_texture_clear_depth"))
        {
            d->clearDepth(handle<TextureHandle>(texture), depth);
        }
    }

    int zp_bindless_texture_index(unsigned int texture)
    {
        Driver* d = driver("zp_bindless_texture_index");
        return d != nullptr ? static_cast<int>(d->bindlessIndex(handle<TextureHandle>(texture)))
                            : 0;
    }

    int zp_bindless_sampler_index(unsigned int sampler)
    {
        Driver* d = driver("zp_bindless_sampler_index");
        return d != nullptr ? static_cast<int>(d->bindlessIndex(handle<SamplerHandle>(sampler)))
                            : 0;
    }

    void zp_texture_destroy(unsigned int texture)
    {
        if (Driver* d = driver("zp_texture_destroy"))
        {
            d->destroy(handle<TextureHandle>(texture));
            gState->textures.erase(texture);
        }
    }

    unsigned int zp_sampler_create(int minFilter, int magFilter, int mipFilter, int addressU,
            int addressV, int addressW, float anisotropy, int compare)
    {
        Driver* d = driver("zp_sampler_create");
        if (d == nullptr)
        {
            return 0;
        }
        if (!inRange(minFilter, ZP_FILTER_LINEAR) || !inRange(magFilter, ZP_FILTER_LINEAR) ||
                !inRange(mipFilter, ZP_MIP_LINEAR) || !inRange(addressU, ZP_ADDRESS_CLAMP) ||
                !inRange(addressV, ZP_ADDRESS_CLAMP) || !inRange(addressW, ZP_ADDRESS_CLAMP) ||
                !inRange(compare + 1, ZP_COMPARE_ALWAYS + 1))
        {
            setError("zp_sampler_create: a value out of range");
            return 0;
        }
        SamplerDesc desc;
        desc.minFilter = static_cast<Filter>(minFilter);
        desc.magFilter = static_cast<Filter>(magFilter);
        desc.mipFilter = static_cast<MipFilter>(mipFilter);
        desc.addressU = static_cast<AddressMode>(addressU);
        desc.addressV = static_cast<AddressMode>(addressV);
        desc.addressW = static_cast<AddressMode>(addressW);
        desc.maxAnisotropy = anisotropy >= 1.0f ? anisotropy : 1.0f;
        desc.compare = compare >= 0;
        if (desc.compare)
        {
            desc.compareOp = static_cast<CompareOp>(compare);
        }
        return d->createSampler(desc).bits();
    }

    void zp_sampler_destroy(unsigned int sampler)
    {
        if (Driver* d = driver("zp_sampler_destroy"))
        {
            d->destroy(handle<SamplerHandle>(sampler));
        }
    }

    unsigned int zp_query_create(int type)
    {
        Driver* d = driver("zp_query_create");
        if (d == nullptr || !inRange(type, ZP_QUERY_TIME))
        {
            return 0;
        }
        return d->createQuery(static_cast<QueryType>(type)).bits();
    }

    void zp_query_destroy(unsigned int query)
    {
        if (Driver* d = driver("zp_query_destroy"))
        {
            d->destroy(handle<QueryHandle>(query));
        }
    }

    void zp_query_begin(unsigned int query)
    {
        if (Driver* d = driver("zp_query_begin"))
        {
            d->beginQuery(handle<QueryHandle>(query));
        }
    }

    void zp_query_end(unsigned int query)
    {
        if (Driver* d = driver("zp_query_end"))
        {
            d->endQuery(handle<QueryHandle>(query));
        }
    }

    double zp_query_result(unsigned int query, bool wait)
    {
        Driver* d = driver("zp_query_result");
        uint64_t value = 0;
        if (d == nullptr || !d->queryResult(handle<QueryHandle>(query), &value, wait))
        {
            return -1.0;
        }
        return static_cast<double>(value);
    }

    unsigned int zp_shader_load(const char* path)
    {
        if (driver("zp_shader_load") == nullptr)
        {
            return 0;
        }
        FILE* file = path != nullptr ? fopen(path, "rb") : nullptr;
        if (file == nullptr)
        {
            setError("zp_shader_load: cannot open %s", path != nullptr ? path : "(null)");
            return 0;
        }
        ct::Vector<unsigned char> bytes;
        unsigned char chunk[4096];
        size_t got = 0;
        while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0)
        {
            for (size_t i = 0; i < got; ++i)
            {
                bytes.push_back(chunk[i]);
            }
        }
        fclose(file);
        return shaderFromPack(bytes.data(), static_cast<uint32_t>(bytes.size()), intern(path));
    }

    unsigned int zp_shader_load_memory(const unsigned char* data, int size)
    {
        if (driver("zp_shader_load_memory") == nullptr)
        {
            return 0;
        }
        if (size < 0)
        {
            setError("zp_shader_load_memory: size %d", size);
            return 0;
        }
        return shaderFromPack(data, static_cast<uint32_t>(size), "shader");
    }

    void zp_shader_destroy(unsigned int shader)
    {
        if (Driver* d = driver("zp_shader_destroy"))
        {
            d->destroy(handle<ShaderHandle>(shader));
            gState->shaders.erase(shader);
        }
    }

    void zp_pipeline_begin(unsigned int vertexShader, unsigned int fragmentShader)
    {
        if (gState == nullptr)
        {
            return;
        }
        gState->pipeline = PipelineDesc();
        gState->feedback.clear();
        gState->pipeline.vertexShader = handle<ShaderHandle>(vertexShader);
        gState->pipeline.fragmentShader = handle<ShaderHandle>(fragmentShader);
    }

    void zp_pipeline_begin_mesh(unsigned int taskShader, unsigned int meshShader,
            unsigned int fragmentShader)
    {
        if (gState == nullptr)
        {
            return;
        }
        gState->pipeline = PipelineDesc();
        gState->feedback.clear();
        gState->pipeline.taskShader = handle<ShaderHandle>(taskShader);
        gState->pipeline.meshShader = handle<ShaderHandle>(meshShader);
        gState->pipeline.fragmentShader = handle<ShaderHandle>(fragmentShader);
    }

    void zp_pipeline_geometry(unsigned int geometryShader)
    {
        if (gState != nullptr)
        {
            gState->pipeline.geometryShader = handle<ShaderHandle>(geometryShader);
        }
    }

    void zp_pipeline_tessellation(unsigned int controlShader, unsigned int evaluationShader,
            int patchVertices)
    {
        if (gState != nullptr)
        {
            gState->pipeline.tessControlShader = handle<ShaderHandle>(controlShader);
            gState->pipeline.tessEvalShader = handle<ShaderHandle>(evaluationShader);
            gState->pipeline.patchControlPoints =
                    static_cast<uint32_t>(patchVertices > 0 ? patchVertices : 0);
            gState->pipeline.topology = Topology::Patches;
        }
    }

    void zp_pipeline_vertex_buffer(int slot, int stride, int step)
    {
        if (gState == nullptr)
        {
            return;
        }
        PipelineDesc& p = gState->pipeline;
        if (!inRange(slot, PipelineDesc::kMaxVertexBuffers - 1) || stride <= 0 ||
                !inRange(step, ZP_STEP_INSTANCE))
        {
            setError("zp_pipeline_vertex_buffer: slot %d, stride %d, step %d", slot, stride, step);
            return;
        }
        p.vertexBuffers[slot].stride = static_cast<uint32_t>(stride);
        p.vertexBuffers[slot].step = static_cast<VertexStep>(step);
        if (static_cast<uint32_t>(slot) >= p.vertexBufferCount)
        {
            p.vertexBufferCount = static_cast<uint32_t>(slot) + 1;
        }
    }

    void zp_pipeline_attribute(int location, int format, int offset, int buffer)
    {
        if (gState == nullptr)
        {
            return;
        }
        PipelineDesc& p = gState->pipeline;
        if (p.attributeCount >= PipelineDesc::kMaxAttributes || location < 0 ||
                !inRange(format, ZP_VERTEX_UINT4) || offset < 0 ||
                !inRange(buffer, PipelineDesc::kMaxVertexBuffers - 1))
        {
            setError("zp_pipeline_attribute: location %d, format %d, offset %d, buffer %d",
                    location, format, offset, buffer);
            return;
        }
        VertexAttribute& a = p.attributes[p.attributeCount++];
        a.location = static_cast<uint32_t>(location);
        a.format = static_cast<VertexFormat>(format);
        a.offset = static_cast<uint32_t>(offset);
        a.buffer = static_cast<uint32_t>(buffer);
    }

    void zp_pipeline_topology(int topology)
    {
        if (gState != nullptr && inRange(topology, ZP_TOPOLOGY_PATCHES))
        {
            gState->pipeline.topology = static_cast<Topology>(topology);
        }
    }

    void zp_pipeline_raster(int cullMode, int frontFace, bool wireframe)
    {
        if (gState != nullptr && inRange(cullMode, ZP_CULL_BACK) && inRange(frontFace, ZP_FRONT_CW))
        {
            gState->pipeline.cullMode = static_cast<CullMode>(cullMode);
            gState->pipeline.frontFace = static_cast<FrontFace>(frontFace);
            gState->pipeline.wireframe = wireframe;
        }
    }

    void zp_pipeline_depth(bool test, bool write, int compare)
    {
        if (gState != nullptr && inRange(compare, ZP_COMPARE_ALWAYS))
        {
            gState->pipeline.depthTest = test;
            gState->pipeline.depthWrite = write;
            gState->pipeline.depthCompare = static_cast<CompareOp>(compare);
        }
    }

    void zp_pipeline_depth_bias(float constant, float slope)
    {
        if (gState != nullptr)
        {
            gState->pipeline.depthBiasConstant = constant;
            gState->pipeline.depthBiasSlope = slope;
        }
    }

    void zp_pipeline_depth_clamp(bool enabled)
    {
        if (gState != nullptr)
        {
            gState->pipeline.depthClamp = enabled;
        }
    }

    void zp_pipeline_depth_bias_clamp(float biasClamp)
    {
        if (gState != nullptr)
        {
            gState->pipeline.depthBiasClamp = biasClamp;
        }
    }

    void zp_pipeline_min_sample_shading(float fraction)
    {
        if (gState != nullptr)
        {
            gState->pipeline.minSampleShading = fraction;
        }
    }

    void zp_pipeline_alpha_to_coverage(bool enabled)
    {
        if (gState != nullptr)
        {
            gState->pipeline.alphaToCoverage = enabled;
        }
    }

    static bool stencilFace(StencilFace& face, int compare, int failOp, int depthFailOp, int passOp)
    {
        if (!inRange(compare, ZP_COMPARE_ALWAYS) || !inRange(failOp, ZP_STENCIL_DECREMENT_WRAP) ||
                !inRange(depthFailOp, ZP_STENCIL_DECREMENT_WRAP) ||
                !inRange(passOp, ZP_STENCIL_DECREMENT_WRAP))
        {
            setError("zp_pipeline_stencil: a value out of range");
            return false;
        }
        face.compare = static_cast<CompareOp>(compare);
        face.failOp = static_cast<StencilOp>(failOp);
        face.depthFailOp = static_cast<StencilOp>(depthFailOp);
        face.passOp = static_cast<StencilOp>(passOp);
        return true;
    }

    void zp_pipeline_stencil(bool enabled, int compare, int failOp, int depthFailOp, int passOp,
            int readMask, int writeMask)
    {
        if (gState == nullptr)
        {
            return;
        }
        PipelineDesc& p = gState->pipeline;
        StencilFace face;
        if (!stencilFace(face, compare, failOp, depthFailOp, passOp))
        {
            return;
        }
        p.stencilTest = enabled;
        p.stencilFront = face;
        p.stencilBack = face;
        p.stencilReadMask = static_cast<uint8_t>(readMask);
        p.stencilWriteMask = static_cast<uint8_t>(writeMask);
    }

    void zp_pipeline_stencil_back(int compare, int failOp, int depthFailOp, int passOp)
    {
        if (gState != nullptr)
        {
            stencilFace(gState->pipeline.stencilBack, compare, failOp, depthFailOp, passOp);
        }
    }

    void zp_pipeline_blend(int target, bool enabled, int srcColor, int dstColor, int colorOp,
            int srcAlpha, int dstAlpha, int alphaOp, int writeMask)
    {
        if (gState == nullptr)
        {
            return;
        }
        if (!inRange(target, TargetFormats::kMaxColors - 1) ||
                !inRange(srcColor, ZP_BLEND_ONE_MINUS_SRC1_ALPHA) ||
                !inRange(dstColor, ZP_BLEND_ONE_MINUS_SRC1_ALPHA) ||
                !inRange(srcAlpha, ZP_BLEND_ONE_MINUS_SRC1_ALPHA) ||
                !inRange(dstAlpha, ZP_BLEND_ONE_MINUS_SRC1_ALPHA) ||
                !inRange(colorOp, ZP_BLEND_OP_MAX) || !inRange(alphaOp, ZP_BLEND_OP_MAX))
        {
            setError("zp_pipeline_blend: a value out of range");
            return;
        }
        BlendState b;
        b.blend = enabled;
        b.srcColor = static_cast<BlendFactor>(srcColor);
        b.dstColor = static_cast<BlendFactor>(dstColor);
        b.colorBlendOp = static_cast<BlendOp>(colorOp);
        b.srcAlpha = static_cast<BlendFactor>(srcAlpha);
        b.dstAlpha = static_cast<BlendFactor>(dstAlpha);
        b.alphaBlendOp = static_cast<BlendOp>(alphaOp);
        b.colorMask = static_cast<uint8_t>(writeMask & ZP_COLOR_ALL);
        PipelineDesc& p = gState->pipeline;
        if (target == 0)
        {
            p.blend = b.blend;
            p.srcColor = b.srcColor;
            p.dstColor = b.dstColor;
            p.colorBlendOp = b.colorBlendOp;
            p.srcAlpha = b.srcAlpha;
            p.dstAlpha = b.dstAlpha;
            p.alphaBlendOp = b.alphaBlendOp;
            p.colorMask = b.colorMask;
        }
        else if (!p.independentBlend)
        {
            p.independentBlend = true;
            for (int i = 0; i < static_cast<int>(TargetFormats::kMaxColors); ++i)
            {
                p.targetBlend[i].blend = p.blend;
                p.targetBlend[i].srcColor = p.srcColor;
                p.targetBlend[i].dstColor = p.dstColor;
                p.targetBlend[i].colorBlendOp = p.colorBlendOp;
                p.targetBlend[i].srcAlpha = p.srcAlpha;
                p.targetBlend[i].dstAlpha = p.dstAlpha;
                p.targetBlend[i].alphaBlendOp = p.alphaBlendOp;
                p.targetBlend[i].colorMask = p.colorMask;
            }
        }
        p.targetBlend[target] = b;
    }

    void zp_pipeline_targets_window(void)
    {
        if (gState != nullptr)
        {
            gState->pipeline.targets = TargetFormats();
        }
    }

    void zp_pipeline_target_color(int index, int format)
    {
        if (gState == nullptr)
        {
            return;
        }
        if (!inRange(index, TargetFormats::kMaxColors - 1) || !inRange(format, ZP_FORMAT_RGBA32UI))
        {
            setError("zp_pipeline_target_color: index %d, format %d", index, format);
            return;
        }
        TargetFormats& t = gState->pipeline.targets;
        t.window = false;
        t.colors[index] = static_cast<TextureFormat>(format);
        if (static_cast<uint32_t>(index) >= t.colorCount)
        {
            t.colorCount = static_cast<uint32_t>(index) + 1;
        }
    }

    void zp_pipeline_target_depth(int format)
    {
        if (gState != nullptr && inRange(format, ZP_FORMAT_RGBA32UI))
        {
            gState->pipeline.targets.window = false;
            gState->pipeline.targets.depth = static_cast<TextureFormat>(format);
        }
    }

    void zp_pipeline_samples(int samples)
    {
        if (gState != nullptr && samples >= 1)
        {
            gState->pipeline.targets.samples = static_cast<uint32_t>(samples);
        }
    }

    void zp_pipeline_feedback_varying(const char* name)
    {
        if (gState != nullptr && name != nullptr)
        {
            gState->feedback.push_back(intern(name));
        }
    }

    void zp_pipeline_specialization_float(int id, float value)
    {
        if (gState != nullptr)
        {
            addSpecialization(gState->pipeline, id, floatBits(value));
        }
    }

    void zp_pipeline_specialization_int(int id, int value)
    {
        if (gState != nullptr)
        {
            addSpecialization(gState->pipeline, id, static_cast<uint32_t>(value));
        }
    }

    unsigned int zp_pipeline_make(const char* debugName) { return makePipeline(debugName, false); }

    unsigned int zp_pipeline_make_deferred(const char* debugName)
    {
        return makePipeline(debugName, true);
    }

    int zp_pipeline_status(unsigned int pipeline)
    {
        Driver* d = driver("zp_pipeline_status");
        return d != nullptr ? static_cast<int>(d->pipelineStatus(handle<PipelineHandle>(pipeline)))
                            : ZP_PIPELINE_FAILED;
    }

    void zp_compute_pipeline_begin(unsigned int computeShader)
    {
        if (gState != nullptr)
        {
            gState->compute = ComputePipelineDesc();
            gState->compute.shader = handle<ShaderHandle>(computeShader);
        }
    }

    void zp_compute_pipeline_specialization_float(int id, float value)
    {
        if (gState != nullptr)
        {
            addSpecialization(gState->compute, id, floatBits(value));
        }
    }

    void zp_compute_pipeline_specialization_int(int id, int value)
    {
        if (gState != nullptr)
        {
            addSpecialization(gState->compute, id, static_cast<uint32_t>(value));
        }
    }

    unsigned int zp_compute_pipeline_make(const char* debugName)
    {
        Driver* d = driver("zp_compute_pipeline_make");
        if (d == nullptr)
        {
            return 0;
        }
        ComputePipelineDesc& desc = gState->compute;
        desc.uniformBlockCount = 0;
        desc.textureCount = 0;
        desc.storageBufferCount = 0;
        desc.storageTextureCount = 0;
        desc.debugName = intern(debugName);
        if (!declareStage(desc, desc.shader.bits()))
        {
            return 0;
        }
        PipelineHandle h = d->createComputePipeline(desc);
        if (!h.valid())
        {
            setError("zp_compute_pipeline_make: the driver did not make %s",
                    debugName != nullptr ? debugName : "the pipeline");
        }
        return h.bits();
    }

    void zp_pipeline_destroy(unsigned int pipeline)
    {
        if (Driver* d = driver("zp_pipeline_destroy"))
        {
            d->destroy(handle<PipelineHandle>(pipeline));
        }
    }

    void zp_frame_begin(void)
    {
        if (Driver* d = driver("zp_frame_begin"))
        {
            if (gState->window != nullptr)
            {
                window_begin_frame(gState->window);
            }
            for (size_t i = 0; i < gState->swaps.size(); ++i)
            {
                if (gState->swaps[i]->window != nullptr)
                {
                    window_begin_frame(gState->swaps[i]->window);
                }
            }
            d->beginFrame();
        }
    }

    void zp_frame_end(void)
    {
        Driver* d = driver("zp_frame_end");
        if (d == nullptr)
        {
            return;
        }
        if (gState->passOpen || gState->computeOpen)
        {
            setError("zp_frame_end: a pass is still open");
            return;
        }
        d->endFrame();
    }

    void zp_present(void)
    {
        if (Driver* d = driver("zp_present"))
        {
            d->present();
        }
    }

    void zp_pass_begin(void)
    {
        if (gState != nullptr)
        {
            gState->pass = RenderPassDesc();
        }
    }

    void zp_pass_color(int index, unsigned int texture, int mip, int layer, int load, int store,
            float r, float g, float b, float a)
    {
        if (gState == nullptr)
        {
            return;
        }
        if (!inRange(index, RenderPassDesc::kMaxColorTargets - 1) ||
                !inRange(load, ZP_LOAD_DONT_CARE) || !inRange(store, ZP_STORE_DISCARD))
        {
            setError("zp_pass_color: index %d, load %d, store %d", index, load, store);
            return;
        }
        RenderPassDesc& p = gState->pass;
        p.colors[index] = target(texture, mip, layer);
        if (static_cast<uint32_t>(index) >= p.colorCount)
        {
            p.colorCount = static_cast<uint32_t>(index) + 1;
        }
        if (index == 0)
        {
            p.colorLoad = static_cast<LoadOp>(load);
            p.colorStore = static_cast<StoreOp>(store);
            p.clearColor[0] = r;
            p.clearColor[1] = g;
            p.clearColor[2] = b;
            p.clearColor[3] = a;
        }
    }

    void zp_pass_resolve(int index, unsigned int texture)
    {
        if (gState != nullptr && inRange(index, RenderPassDesc::kMaxColorTargets - 1))
        {
            gState->pass.resolves[index] = target(texture, 0, 0);
        }
    }

    void zp_pass_depth(unsigned int texture, int mip, int layer, int load, int store,
            float clearDepth, int clearStencil)
    {
        if (gState == nullptr)
        {
            return;
        }
        if (!inRange(load, ZP_LOAD_DONT_CARE) || !inRange(store, ZP_STORE_DISCARD))
        {
            setError("zp_pass_depth: load %d, store %d", load, store);
            return;
        }
        RenderPassDesc& p = gState->pass;
        p.depth = target(texture, mip, layer);
        p.depthLoad = static_cast<LoadOp>(load);
        p.stencilLoad = static_cast<LoadOp>(load);
        p.depthStore = static_cast<StoreOp>(store);
        p.clearDepth = clearDepth;
        p.clearStencil = static_cast<uint32_t>(clearStencil);
    }

    void zp_pass_depth_resolve(unsigned int texture)
    {
        if (gState != nullptr)
        {
            gState->pass.depthResolve = target(texture, 0, 0);
        }
    }

    void zp_pass_stencil_load(int load)
    {
        if (gState != nullptr && inRange(load, ZP_LOAD_DONT_CARE))
        {
            gState->pass.stencilLoad = static_cast<LoadOp>(load);
        }
    }

    void zp_pass_swapchain(unsigned int swapchain)
    {
        if (gState != nullptr)
        {
            gState->pass.swapchain = handle<SwapchainHandle>(swapchain);
        }
    }

    void zp_pass_window(float r, float g, float b, float a, float clearDepth)
    {
        if (gState == nullptr)
        {
            return;
        }
        RenderPassDesc& p = gState->pass;
        p = RenderPassDesc();
        p.clearColor[0] = r;
        p.clearColor[1] = g;
        p.clearColor[2] = b;
        p.clearColor[3] = a;
        p.clearDepth = clearDepth;
    }

    void zp_pass_open(void)
    {
        Driver* d = driver("zp_pass_open");
        if (d == nullptr)
        {
            return;
        }
        if (gState->passOpen || gState->computeOpen)
        {
            setError("zp_pass_open: a pass is already open");
            return;
        }
        d->beginRenderPass(gState->pass);
        gState->passOpen = true;
    }

    void zp_pass_close(void)
    {
        Driver* d = driver("zp_pass_close");
        if (d == nullptr)
        {
            return;
        }
        if (!gState->passOpen)
        {
            setError("zp_pass_close: no pass is open");
            return;
        }
        d->endRenderPass();
        gState->passOpen = false;
    }

    void zp_viewport(float x, float y, float width, float height, float minDepth, float maxDepth)
    {
        if (Driver* d = driver("zp_viewport"))
        {
            Viewport v;
            v.x = x;
            v.y = y;
            v.width = width;
            v.height = height;
            v.minDepth = minDepth;
            v.maxDepth = maxDepth;
            d->setViewport(v);
        }
    }

    void zp_scissor(int x, int y, int width, int height)
    {
        if (Driver* d = driver("zp_scissor"))
        {
            Rect r;
            r.x = x;
            r.y = y;
            r.width = static_cast<uint32_t>(width > 0 ? width : 0);
            r.height = static_cast<uint32_t>(height > 0 ? height : 0);
            d->setScissor(r);
        }
    }

    void zp_set_stencil_reference(int reference)
    {
        if (Driver* d = driver("zp_set_stencil_reference"))
        {
            d->setStencilReference(static_cast<uint32_t>(reference));
        }
    }

    void zp_blend_constants(float r, float g, float b, float a)
    {
        if (Driver* d = driver("zp_blend_constants"))
        {
            const float color[4] = { r, g, b, a };
            d->setBlendConstants(color);
        }
    }

    static void pushConstants(int offset, const void* data, int count, const char* what)
    {
        Driver* d = driver(what);
        if (d == nullptr)
        {
            return;
        }
        if (data == nullptr || count < 0 || offset < 0 || (offset & 3) != 0 ||
                static_cast<size_t>(offset) + static_cast<size_t>(count) * 4 > kMaxPushConstantSize)
        {
            setError("%s: offset %d, count %d (at most %u bytes)", what, offset, count,
                    kMaxPushConstantSize);
            return;
        }
        d->setPushConstants(static_cast<uint32_t>(offset), data, static_cast<uint32_t>(count) * 4);
    }

    void zp_set_push_constants_f32(int offset, const float* data, int count)
    {
        pushConstants(offset, data, count, "zp_set_push_constants_f32");
    }

    void zp_set_push_constants_i32(int offset, const int* data, int count)
    {
        pushConstants(offset, data, count, "zp_set_push_constants_i32");
    }

    void zp_push_debug_group(const char* name)
    {
        if (Driver* d = driver("zp_push_debug_group"))
        {
            d->pushDebugGroup(name);
        }
    }

    void zp_pop_debug_group(void)
    {
        if (Driver* d = driver("zp_pop_debug_group"))
        {
            d->popDebugGroup();
        }
    }

    unsigned int zp_command_list_create(int queue)
    {
        Driver* d = driver("zp_command_list_create");
        if (d == nullptr || !inRange(queue, ZP_QUEUE_TRANSFER))
        {
            return 0;
        }
        return d->createCommandList(static_cast<Queue>(queue)).id;
    }

    void zp_command_list_set(unsigned int list)
    {
        if (Driver* d = driver("zp_command_list_set"))
        {
            CommandListHandle h;
            h.id = list;
            d->setCommandList(h);
        }
    }

    void zp_command_list_wait(unsigned int other)
    {
        if (Driver* d = driver("zp_command_list_wait"))
        {
            CommandListHandle h;
            h.id = other;
            d->waitCommandList(h);
        }
    }

    unsigned int zp_swapchain_create(const char* title, int width, int height)
    {
        Driver* d = driver("zp_swapchain_create");
        if (d == nullptr)
        {
            return 0;
        }
        if (width <= 0 || height <= 0)
        {
            setError("zp_swapchain_create: %dx%d", width, height);
            return 0;
        }
        SwapInfo* info = new SwapInfo();
        info->width = static_cast<uint32_t>(width);
        info->height = static_cast<uint32_t>(height);
        bool made = false;
        if (gState->headless)
        {
#ifdef ZP_HAS_HEADLESS
            info->surface.width = info->width;
            info->surface.height = info->height;
            made = gState->driverType != ZP_DRIVER_OPENGL ||
                   headless::openSurface(&gState->headlessContext, info->width, info->height,
                           &info->surface);
            info->desc.gl = headless::glPlatform(&info->surface);
#ifdef PRISMA_HEADLESS
            info->desc.vulkan = headless::vulkanPlatform(&info->surface);
#endif
#endif
        }
        else
        {
            WindowConfig config = gState->config;
            config.title = title != nullptr ? title : "prisma";
            config.width = width;
            config.height = height;
            info->window = window_create(&config);
            made = info->window != nullptr;
            if (made)
            {
                for (int i = 0; i < 5; ++i)
                {
                    window_begin_frame(info->window);
                }
                info->user.target = info->window;
                info->user.context = gState->window;
                info->desc.gl.user = &info->user;
                info->desc.gl.makeCurrent = makeCurrentOn;
                info->desc.gl.swapBuffers = swapBuffersOn;
                info->desc.gl.framebufferSize = framebufferSizeOn;
                info->desc.vulkan.user = info->window;
                info->desc.vulkan.instanceExtensions = instanceExtensions;
                info->desc.vulkan.createSurface = createSurface;
                info->desc.vulkan.framebufferSize = framebufferSize;
            }
        }
        SwapchainHandle h;
        if (made)
        {
            h = d->createSwapchain(info->desc);
        }
        if (!h.valid())
        {
            setError("zp_swapchain_create: the second window could not be made");
            closeSwap(info);
            return 0;
        }
        info->bits = h.bits();
        gState->swaps.push_back(info);
        return info->bits;
    }

    void zp_swapchain_destroy(unsigned int swapchain)
    {
        Driver* d = driver("zp_swapchain_destroy");
        if (d == nullptr)
        {
            return;
        }
        for (size_t i = 0; i < gState->swaps.size(); ++i)
        {
            if (gState->swaps[i]->bits == swapchain)
            {
                d->destroy(handle<SwapchainHandle>(swapchain));
                closeSwap(gState->swaps[i]);
                gState->swaps.erase(gState->swaps.begin() + static_cast<long>(i));
                return;
            }
        }
    }

    int zp_swapchain_width(unsigned int swapchain)
    {
        SwapInfo* info = findSwap(swapchain);
        if (info == nullptr)
        {
            return 0;
        }
        if (info->window == nullptr)
        {
            return static_cast<int>(info->width);
        }
        uint32_t w = 0;
        uint32_t h = 0;
        framebufferSize(info->window, &w, &h);
        return static_cast<int>(w);
    }

    int zp_swapchain_height(unsigned int swapchain)
    {
        SwapInfo* info = findSwap(swapchain);
        if (info == nullptr)
        {
            return 0;
        }
        if (info->window == nullptr)
        {
            return static_cast<int>(info->height);
        }
        uint32_t w = 0;
        uint32_t h = 0;
        framebufferSize(info->window, &w, &h);
        return static_cast<int>(h);
    }

    bool zp_swapchain_read_pixels(unsigned int swapchain, int x, int y, int width, int height,
            unsigned char* rgba, int capacity)
    {
        Driver* d = driver("zp_swapchain_read_pixels");
        if (d == nullptr || !outsidePass("zp_swapchain_read_pixels"))
        {
            return false;
        }
        if (findSwap(swapchain) == nullptr || rgba == nullptr || x < 0 || y < 0 || width <= 0 ||
                height <= 0 ||
                static_cast<long long>(width) * height * 4 > static_cast<long long>(capacity))
        {
            setError("zp_swapchain_read_pixels: %dx%d at %d,%d into %d bytes", width, height, x, y,
                    capacity);
            return false;
        }
        RenderTarget t;
        t.swapchain = handle<SwapchainHandle>(swapchain);
        Rect r;
        r.x = x;
        r.y = y;
        r.width = static_cast<uint32_t>(width);
        r.height = static_cast<uint32_t>(height);
        return d->readPixels(t, r, rgba);
    }

    void zp_bind_pipeline(unsigned int pipeline)
    {
        if (Driver* d = driver("zp_bind_pipeline"))
        {
            d->bindPipeline(handle<PipelineHandle>(pipeline));
        }
    }

    void zp_bind_vertex_buffer(int slot, unsigned int buffer, int offset)
    {
        if (Driver* d = driver("zp_bind_vertex_buffer"))
        {
            d->bindVertexBuffer(static_cast<uint32_t>(slot), handle<BufferHandle>(buffer),
                    static_cast<uint32_t>(offset));
        }
    }

    void zp_bind_index_buffer(unsigned int buffer)
    {
        if (Driver* d = driver("zp_bind_index_buffer"))
        {
            d->bindIndexBuffer(handle<BufferHandle>(buffer));
        }
    }

    void zp_bind_uniform_buffer(int slot, unsigned int buffer, int offset, int size)
    {
        if (Driver* d = driver("zp_bind_uniform_buffer"))
        {
            d->bindUniformBuffer(static_cast<uint32_t>(slot), handle<BufferHandle>(buffer),
                    static_cast<uint32_t>(offset), static_cast<uint32_t>(size));
        }
    }

    void zp_bind_texture(int slot, unsigned int texture, unsigned int sampler)
    {
        if (Driver* d = driver("zp_bind_texture"))
        {
            d->bindTexture(static_cast<uint32_t>(slot), handle<TextureHandle>(texture),
                    handle<SamplerHandle>(sampler));
        }
    }

    void zp_bind_texture_mip(int slot, unsigned int texture, int mip, unsigned int sampler)
    {
        if (Driver* d = driver("zp_bind_texture_mip"))
        {
            if (mip < 0)
            {
                setError("zp_bind_texture_mip: mip %d", mip);
                return;
            }
            d->bindTextureMip(static_cast<uint32_t>(slot), handle<TextureHandle>(texture),
                    static_cast<uint32_t>(mip), handle<SamplerHandle>(sampler));
        }
    }

    void zp_draw(int vertexCount, int firstVertex, int instanceCount, int firstInstance)
    {
        if (Driver* d = driver("zp_draw"))
        {
            d->draw(static_cast<uint32_t>(vertexCount), static_cast<uint32_t>(firstVertex),
                    static_cast<uint32_t>(instanceCount > 0 ? instanceCount : 1),
                    static_cast<uint32_t>(firstInstance));
        }
    }

    void zp_draw_indexed(int indexCount, int firstIndex, int instanceCount, int baseVertex,
            int firstInstance)
    {
        if (Driver* d = driver("zp_draw_indexed"))
        {
            d->drawIndexed(static_cast<uint32_t>(indexCount), static_cast<uint32_t>(firstIndex),
                    static_cast<uint32_t>(instanceCount > 0 ? instanceCount : 1), baseVertex,
                    static_cast<uint32_t>(firstInstance));
        }
    }

    void zp_draw_indirect(unsigned int arguments, int offset, int drawCount, int stride)
    {
        if (Driver* d = driver("zp_draw_indirect"))
        {
            d->drawIndirect(handle<BufferHandle>(arguments), static_cast<uint32_t>(offset),
                    static_cast<uint32_t>(drawCount), static_cast<uint32_t>(stride));
        }
    }

    void zp_draw_indexed_indirect(unsigned int arguments, int offset, int drawCount, int stride)
    {
        if (Driver* d = driver("zp_draw_indexed_indirect"))
        {
            d->drawIndexedIndirect(handle<BufferHandle>(arguments), static_cast<uint32_t>(offset),
                    static_cast<uint32_t>(drawCount), static_cast<uint32_t>(stride));
        }
    }

    void zp_draw_indirect_count(unsigned int arguments, int offset, unsigned int count,
            int countOffset, int maxDrawCount, int stride)
    {
        if (Driver* d = driver("zp_draw_indirect_count"))
        {
            d->drawIndirectCount(handle<BufferHandle>(arguments), static_cast<uint32_t>(offset),
                    handle<BufferHandle>(count), static_cast<uint32_t>(countOffset),
                    static_cast<uint32_t>(maxDrawCount), static_cast<uint32_t>(stride));
        }
    }

    void zp_draw_indexed_indirect_count(unsigned int arguments, int offset, unsigned int count,
            int countOffset, int maxDrawCount, int stride)
    {
        if (Driver* d = driver("zp_draw_indexed_indirect_count"))
        {
            d->drawIndexedIndirectCount(handle<BufferHandle>(arguments),
                    static_cast<uint32_t>(offset), handle<BufferHandle>(count),
                    static_cast<uint32_t>(countOffset), static_cast<uint32_t>(maxDrawCount),
                    static_cast<uint32_t>(stride));
        }
    }

    void zp_draw_mesh(int x, int y, int z)
    {
        if (Driver* d = driver("zp_draw_mesh"))
        {
            if (x < 0 || y < 0 || z < 0)
            {
                setError("zp_draw_mesh: negative group count");
                return;
            }
            d->drawMesh(static_cast<uint32_t>(x), static_cast<uint32_t>(y),
                    static_cast<uint32_t>(z));
        }
    }

    void zp_draw_mesh_indirect(unsigned int arguments, int offset, int drawCount, int stride)
    {
        if (Driver* d = driver("zp_draw_mesh_indirect"))
        {
            if (offset < 0 || drawCount < 0 || stride < 0)
            {
                setError("zp_draw_mesh_indirect: negative offset, count or stride");
                return;
            }
            d->drawMeshIndirect(handle<BufferHandle>(arguments), static_cast<uint32_t>(offset),
                    static_cast<uint32_t>(drawCount), static_cast<uint32_t>(stride));
        }
    }

    void zp_draw_feedback(unsigned int output, int offset, int size, int vertexCount)
    {
        Driver* d = driver("zp_draw_feedback");
        if (d == nullptr || !outsidePass("zp_draw_feedback"))
        {
            return;
        }
        if (offset < 0 || size < 0 || vertexCount < 0)
        {
            setError("zp_draw_feedback: negative offset, size or count");
            return;
        }
        d->drawFeedback(handle<BufferHandle>(output), static_cast<uint32_t>(offset),
                static_cast<uint32_t>(size), static_cast<uint32_t>(vertexCount));
    }

    void zp_compute_begin(void)
    {
        Driver* d = driver("zp_compute_begin");
        if (d == nullptr)
        {
            return;
        }
        if (gState->passOpen || gState->computeOpen)
        {
            setError("zp_compute_begin: a pass is already open");
            return;
        }
        d->beginComputePass();
        gState->computeOpen = true;
    }

    void zp_bind_storage_buffer(int slot, unsigned int buffer, int offset, int size)
    {
        if (Driver* d = driver("zp_bind_storage_buffer"))
        {
            d->bindStorageBuffer(static_cast<uint32_t>(slot), handle<BufferHandle>(buffer),
                    static_cast<uint32_t>(offset), static_cast<uint32_t>(size));
        }
    }

    void zp_bind_storage_texture(int slot, unsigned int texture, int mip, int access)
    {
        Driver* d = driver("zp_bind_storage_texture");
        if (d != nullptr && inRange(access, ZP_ACCESS_READ_WRITE))
        {
            d->bindStorageTexture(static_cast<uint32_t>(slot), handle<TextureHandle>(texture),
                    static_cast<uint32_t>(mip), static_cast<StorageAccess>(access));
        }
    }

    void zp_dispatch(int x, int y, int z)
    {
        if (Driver* d = driver("zp_dispatch"))
        {
            d->dispatch(static_cast<uint32_t>(x), static_cast<uint32_t>(y),
                    static_cast<uint32_t>(z));
        }
    }

    void zp_dispatch_indirect(unsigned int buffer, int offset)
    {
        if (Driver* d = driver("zp_dispatch_indirect"))
        {
            if (offset < 0 || (offset & 3) != 0)
            {
                return;
            }
            d->dispatchIndirect(handle<BufferHandle>(buffer), static_cast<uint32_t>(offset));
        }
    }

    void zp_compute_end(void)
    {
        Driver* d = driver("zp_compute_end");
        if (d == nullptr)
        {
            return;
        }
        if (!gState->computeOpen)
        {
            setError("zp_compute_end: no compute pass is open");
            return;
        }
        d->endComputePass();
        gState->computeOpen = false;
    }

    unsigned int zp_accel_bottom(unsigned int vertexBuffer, int vertexOffset, int vertexStride,
            int vertexCount, unsigned int indexBuffer, int indexOffset, int indexCount, bool opaque,
            bool allowUpdate)
    {
        Driver* d = driver("zp_accel_bottom");
        if (d == nullptr || !outsidePass("zp_accel_bottom"))
        {
            return 0;
        }
        if (vertexOffset < 0 || vertexStride <= 0 || vertexCount <= 0 || indexOffset < 0 ||
                indexCount < 0)
        {
            setError("zp_accel_bottom: negative offset or empty geometry");
            return 0;
        }
        RayGeometry geometry;
        geometry.vertexBuffer = handle<BufferHandle>(vertexBuffer);
        geometry.vertexOffset = static_cast<uint32_t>(vertexOffset);
        geometry.vertexStride = static_cast<uint32_t>(vertexStride);
        geometry.vertexCount = static_cast<uint32_t>(vertexCount);
        geometry.indexBuffer = handle<BufferHandle>(indexBuffer);
        geometry.indexOffset = static_cast<uint32_t>(indexOffset);
        geometry.indexCount = static_cast<uint32_t>(indexCount);
        geometry.opaque = opaque;
        AccelerationStructureDesc desc;
        desc.geometries = &geometry;
        desc.geometryCount = 1;
        desc.allowUpdate = allowUpdate;
        AccelerationStructureHandle h = d->createAccelerationStructure(desc);
        if (!h.valid())
        {
            setError("zp_accel_bottom: the driver did not make it");
            return 0;
        }
        gState->accels.put(h.bits(), 0u);
        return h.bits();
    }

    unsigned int zp_accel_top(int maxInstances)
    {
        Driver* d = driver("zp_accel_top");
        if (d == nullptr || !outsidePass("zp_accel_top"))
        {
            return 0;
        }
        if (maxInstances <= 0)
        {
            setError("zp_accel_top: maxInstances %d", maxInstances);
            return 0;
        }
        AccelerationStructureDesc desc;
        desc.top = true;
        desc.maxInstances = static_cast<uint32_t>(maxInstances);
        AccelerationStructureHandle h = d->createAccelerationStructure(desc);
        if (!h.valid())
        {
            setError("zp_accel_top: the driver did not make it");
            return 0;
        }
        gState->accels.put(h.bits(), static_cast<uint32_t>(maxInstances));
        return h.bits();
    }

    bool zp_accel_build_top(unsigned int top, const float* transforms, int transformCapacity,
            const int* instances, int instanceCapacity, int count)
    {
        Driver* d = driver("zp_accel_build_top");
        if (d == nullptr || !outsidePass("zp_accel_build_top"))
        {
            return false;
        }
        const uint32_t* maxInstances = gState->accels.find(top);
        if (maxInstances == nullptr || *maxInstances == 0)
        {
            setError("zp_accel_build_top: %u is not a top level", top);
            return false;
        }
        if (count < 0 || static_cast<uint32_t>(count) > *maxInstances)
        {
            setError("zp_accel_build_top: %d instances, the top level holds %u", count,
                    *maxInstances);
            return false;
        }
        if (count > 0 && (transforms == nullptr || instances == nullptr ||
                                 transformCapacity < count * 12 || instanceCapacity < count * 4))
        {
            setError("zp_accel_build_top: the arrays hold fewer than %d instances", count);
            return false;
        }
        ct::Vector<RayInstance>& list = gState->instances;
        list.resize(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i)
        {
            const int* in = instances + i * 4;
            const uint32_t* bottom = gState->accels.find(static_cast<uint32_t>(in[0]));
            if (bottom == nullptr || *bottom != 0)
            {
                setError("zp_accel_build_top: instance %d: %u is not a bottom level", i,
                        static_cast<uint32_t>(in[0]));
                return false;
            }
            if (in[1] < 0 || in[1] > 0xFFFFFF || in[2] < 0 || in[2] > 0xFF)
            {
                setError("zp_accel_build_top: instance %d: the id takes 24 bits and the mask 8", i);
                return false;
            }
            RayInstance& r = list[static_cast<size_t>(i)];
            memcpy(r.transform, transforms + i * 12, sizeof(r.transform));
            r.bottom = handle<AccelerationStructureHandle>(static_cast<uint32_t>(in[0]));
            r.id = static_cast<uint32_t>(in[1]);
            r.mask = static_cast<uint8_t>(in[2]);
            r.cullDisable = in[3] != 0;
        }
        d->buildTopLevel(handle<AccelerationStructureHandle>(top),
                count > 0 ? list.data() : nullptr, static_cast<uint32_t>(count));
        return true;
    }

    void zp_accel_refit(unsigned int bottom)
    {
        Driver* d = driver("zp_accel_refit");
        if (d != nullptr && outsidePass("zp_accel_refit"))
        {
            d->refitBottomLevel(handle<AccelerationStructureHandle>(bottom));
        }
    }

    void zp_accel_destroy(unsigned int accel)
    {
        if (Driver* d = driver("zp_accel_destroy"))
        {
            d->destroy(handle<AccelerationStructureHandle>(accel));
            gState->accels.erase(accel);
        }
    }

    void zp_bind_accel(int slot, unsigned int top)
    {
        Driver* d = driver("zp_bind_accel");
        if (d != nullptr && !inRange(slot, static_cast<int>(kMaxAccelerationStructures) - 1))
        {
            setError("zp_bind_accel: slot %d", slot);
        }
        else if (d != nullptr)
        {
            d->bindAccelerationStructure(static_cast<uint32_t>(slot),
                    handle<AccelerationStructureHandle>(top));
        }
    }

    bool zp_read_pixels(unsigned int texture, int x, int y, int width, int height,
            unsigned char* rgba, int capacity)
    {
        Driver* d = driver("zp_read_pixels");
        if (d == nullptr || !outsidePass("zp_read_pixels"))
        {
            return false;
        }
        if (rgba == nullptr || x < 0 || y < 0 || width <= 0 || height <= 0 ||
                static_cast<long long>(width) * height * 4 > static_cast<long long>(capacity))
        {
            setError("zp_read_pixels: %dx%d at %d,%d into %d bytes", width, height, x, y, capacity);
            return false;
        }
        Rect r;
        r.x = x;
        r.y = y;
        r.width = static_cast<uint32_t>(width);
        r.height = static_cast<uint32_t>(height);
        return d->readPixels(target(texture, 0, 0), r, rgba);
    }

    static bool readBuffer(unsigned int buffer, int offset, void* data, int count, int capacity,
            const char* what)
    {
        Driver* d = driver(what);
        if (d == nullptr || !outsidePass(what))
        {
            return false;
        }
        if (data == nullptr || offset < 0 || count <= 0 || count > capacity)
        {
            setError("%s: offset %d, count %d into %d values", what, offset, count, capacity);
            return false;
        }
        return d->readBuffer(handle<BufferHandle>(buffer), static_cast<uint32_t>(offset),
                static_cast<uint32_t>(count) * 4, data);
    }

    bool zp_read_buffer_f32(unsigned int buffer, int offset, float* data, int count, int capacity)
    {
        return readBuffer(buffer, offset, data, count, capacity, "zp_read_buffer_f32");
    }

    bool zp_read_buffer_i32(unsigned int buffer, int offset, int* data, int count, int capacity)
    {
        return readBuffer(buffer, offset, data, count, capacity, "zp_read_buffer_i32");
    }

    bool zp_screenshot(const char* path)
    {
        if (driver("zp_screenshot") == nullptr || path == nullptr)
        {
            return false;
        }
        int width = zp_width();
        int height = zp_height();
        if (width <= 0 || height <= 0)
        {
            setError("zp_screenshot: the window has no size");
            return false;
        }
        ct::Vector<unsigned char> rgba;
        rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        if (!zp_read_pixels(0, 0, 0, width, height, rgba.data(), static_cast<int>(rgba.size())))
        {
            return false;
        }
        bool ok = writePng(path, rgba.data(), width, height);
        if (!ok)
        {
            setError("zp_screenshot: cannot write %s", path);
        }
        return ok;
    }

    unsigned int zp_readback_begin(unsigned int texture, int x, int y, int width, int height)
    {
        Driver* d = driver("zp_readback_begin");
        if (d == nullptr || !outsidePass("zp_readback_begin"))
        {
            return 0;
        }
        if (x < 0 || y < 0 || width <= 0 || height <= 0)
        {
            setError("zp_readback_begin: %dx%d at %d,%d", width, height, x, y);
            return 0;
        }
        Rect r;
        r.x = x;
        r.y = y;
        r.width = static_cast<uint32_t>(width);
        r.height = static_cast<uint32_t>(height);
        ReadbackHandle h = d->requestReadback(target(texture, 0, 0), r);
        if (!h.valid())
        {
            setError("zp_readback_begin: the driver could not read %dx%d at %d,%d", width, height,
                    x, y);
            return 0;
        }
        gState->readbacks.put(h.bits(),
                static_cast<uint32_t>(width) * static_cast<uint32_t>(height) * 4u);
        return h.bits();
    }

    unsigned int zp_buffer_readback_begin(unsigned int buffer, int offset, int size)
    {
        Driver* d = driver("zp_buffer_readback_begin");
        if (d == nullptr || !outsidePass("zp_buffer_readback_begin"))
        {
            return 0;
        }
        if (offset < 0 || size <= 0)
        {
            setError("zp_buffer_readback_begin: offset %d, size %d", offset, size);
            return 0;
        }
        ReadbackHandle h = d->requestBufferReadback(handle<BufferHandle>(buffer),
                static_cast<uint32_t>(offset), static_cast<uint32_t>(size));
        if (!h.valid())
        {
            setError("zp_buffer_readback_begin: the driver could not read the buffer");
            return 0;
        }
        gState->readbacks.put(h.bits(), static_cast<uint32_t>(size));
        return h.bits();
    }

    bool zp_readback_get(unsigned int id, unsigned char* rgba, int capacity)
    {
        Driver* d = driver("zp_readback_get");
        if (d == nullptr || !outsidePass("zp_readback_get"))
        {
            return false;
        }
        const uint32_t* bytes = gState->readbacks.find(id);
        if (bytes == nullptr)
        {
            setError("zp_readback_get: not a readback");
            return false;
        }
        if (rgba == nullptr || static_cast<long long>(*bytes) > static_cast<long long>(capacity))
        {
            setError("zp_readback_get: %u bytes into %d bytes", *bytes, capacity);
            return false;
        }
        return d->readbackResult(handle<ReadbackHandle>(id), rgba);
    }

    void zp_readback_free(unsigned int id)
    {
        if (Driver* d = driver("zp_readback_free"))
        {
            if (gState->readbacks.find(id) == nullptr)
            {
                return;
            }
            d->destroy(handle<ReadbackHandle>(id));
            gState->readbacks.erase(id);
        }
    }

    bool zp_key_down(int key)
    {
        return gState != nullptr && gState->window != nullptr && key_down(gState->window, key);
    }

    bool zp_key_pressed(int key)
    {
        return gState != nullptr && gState->window != nullptr && key_pressed(gState->window, key);
    }

    bool zp_key_released(int key)
    {
        return gState != nullptr && gState->window != nullptr && key_released(gState->window, key);
    }

    bool zp_mouse_down(int button)
    {
        return gState != nullptr && gState->window != nullptr &&
               mouse_button_down(gState->window, button);
    }

    bool zp_mouse_pressed(int button)
    {
        return gState != nullptr && gState->window != nullptr &&
               mouse_button_pressed(gState->window, button);
    }

    float zp_mouse_x(void)
    {
        int x = 0;
        int y = 0;
        if (gState != nullptr && gState->window != nullptr)
        {
            mouse_position(gState->window, &x, &y);
        }
        return static_cast<float>(x);
    }

    float zp_mouse_y(void)
    {
        int x = 0;
        int y = 0;
        if (gState != nullptr && gState->window != nullptr)
        {
            mouse_position(gState->window, &x, &y);
        }
        return static_cast<float>(y);
    }

    float zp_mouse_dx(void)
    {
        int x = 0;
        int y = 0;
        if (gState != nullptr && gState->window != nullptr)
        {
            mouse_delta(gState->window, &x, &y);
        }
        return static_cast<float>(x);
    }

    float zp_mouse_dy(void)
    {
        int x = 0;
        int y = 0;
        if (gState != nullptr && gState->window != nullptr)
        {
            mouse_delta(gState->window, &x, &y);
        }
        return static_cast<float>(y);
    }

    float zp_mouse_wheel(void)
    {
        return gState != nullptr && gState->window != nullptr ? mouse_wheel(gState->window) : 0.0f;
    }
}
