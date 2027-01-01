#include "Check.h"
#include "Headless.h"
#include "platform.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/ShaderBlob.h"
#include "prisma/rhi/gl/GL.h"

#include <math.h>
#include <string.h>
#include <time.h>

#include "adjacency.geom.h"
#include "array.frag.h"
#include "count.frag.h"
#include "cube.frag.h"
#include "cube_array.frag.h"
#include "fill.comp.h"
#include "flat.frag.h"
#include "flat.vert.h"
#include "frag_coord.frag.h"
#include "frag_coord_y.frag.h"
#include "point.frag.h"
#include "point.vert.h"
#include "instanced.frag.h"
#include "instanced.vert.h"
#include "limits.frag.h"
#include "lod.frag.h"
#include "provoking.frag.h"
#include "provoking.vert.h"
#include <ct/thread.hpp>
#include <ct/vector.hpp>

#include "address.comp.h"
#include "address_atomic.comp.h"
#include "address_copy.comp.h"
#include "address_deep.comp.h"
#include "address_patch.tesc.h"
#include "address_read.comp.h"
#include "address_table.comp.h"
#include "address_table_read.comp.h"
#include "address_write.frag.h"
#include "address_write.geom.h"
#include "address_write.mesh.h"
#include "address_write.task.h"
#include "address_write.tesc.h"
#include "address_write.tese.h"
#include "address_write.vert.h"
#include "bindless.frag.h"
#include "blocks.frag.h"
#include "chain.comp.h"
#include "dual.frag.h"
#include "green.task.h"
#include "halves.mesh.h"
#include "index_probe.vert.h"
#include "mesh_color.frag.h"
#include "no_buffer.vert.h"
#include "notch.tesc.h"
#include "notch.tese.h"
#include "peek.comp.h"
#include "plain.vert.h"
#include "points.geom.h"
#include "push.comp.h"
#include "push.frag.h"
#include "push.vert.h"
#include "ray.comp.h"
#include "ray.frag.h"
#include "red.frag.h"
#include "scaled.frag.h"
#include "shadow.frag.h"
#include "shadow.vert.h"
#include "spec.comp.h"
#include "spec.frag.h"
#include "spec.vert.h"
#include "storage.frag.h"
#include "store.frag.h"
#include "tasked.mesh.h"
#include "textured.frag.h"
#include "textured.vert.h"
#include "two_targets.frag.h"
#include "uint_check.frag.h"
#include "samples.frag.h"
#include "unit_zero.frag.h"
#include "vary.vert.h"
#include "vary_quad.tesc.h"
#include "vary_quad.tese.h"
#include "vary_tri.tesc.h"
#include "vary_tri.tese.h"
#include "vertices.comp.h"
#include "volume.frag.h"


namespace
{

int messages = 0;
int performanceMessages = 0;
int skipped = 0;
char lastMessage[256];

bool skipIf(bool condition, const char* name, const char* reason)
{
    if (!condition) return false;
    printf("SKIP %s: %s\n", name, reason);
    ++skipped;
    return true;
}

void captureLog(const char* message)
{
    if (strncmp(message, "GL performance:", 15) == 0)
    {
        ++performanceMessages;
        return;
    }
    ++messages;
    strncpy(lastMessage, message, sizeof(lastMessage) - 1);
    lastMessage[sizeof(lastMessage) - 1] = '\0';
    if (getenv("PRISMA_TEST_LOG")) fprintf(stderr, "log: %s\n", message);
}

PlatformWindow* contextWindow = nullptr;

bool makeCurrentOn(void* user)
{
    window_make_current_on(static_cast<PlatformWindow*>(user), contextWindow);
    return true;
}

bool makeCurrent(void* user)
{
    window_make_current(static_cast<PlatformWindow*>(user));
    return true;
}

void swapBuffers(void* user) { window_swap(static_cast<PlatformWindow*>(user)); }

double nowSeconds()
{
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) * 1e-9;
}

void breathe()
{
    timespec pause = { 0, 1000000 };
    nanosleep(&pause, nullptr);
}

void pump(PlatformWindow* window)
{
    if (window) window_begin_frame(window);
}

bool hasArgument(int argc, char** argv, const char* name)
{
    for (int i = 1; i < argc; ++i)
        if (strcmp(argv[i], name) == 0) return true;
    return false;
}

const char* const* instanceExtensions(void*, std::uint32_t* count)
{
    return vulkan_instance_extensions(count);
}

bool createSurface(void* user, void* instance, std::uint64_t* surface)
{
    return vulkan_create_surface(static_cast<PlatformWindow*>(user), instance, nullptr, surface);
}

void framebufferSize(void* user, std::uint32_t* width, std::uint32_t* height)
{
    int w = 0;
    int h = 0;
    window_get_framebuffer_size(static_cast<PlatformWindow*>(user), &w, &h);
    *width = static_cast<std::uint32_t>(w);
    *height = static_cast<std::uint32_t>(h);
}

const float kCoveringTriangle[6] = { -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f };

const float kLeftHalfQuad[8] = { -1.0f, -1.0f, 0.0f, -1.0f, 0.0f, 1.0f, -1.0f, 1.0f };
const std::uint16_t kQuadIndices[6] = { 0, 1, 2, 0, 2, 3 };

struct Instance
{
    float place[4];
    unsigned char color[4];
};

const Instance kInstances[2] = {
    { { -0.5f, 0.0f, 0.25f, 0.0f }, { 255, 0, 0, 255 } },
    { { 0.5f, 0.0f, 0.25f, 0.0f }, { 0, 0, 255, 255 } },
};

const unsigned char kFourTexels[16] = {
    255,
    0,
    0,
    255,
    0,
    255,
    0,
    255,
    0,
    0,
    255,
    255,
    255,
    255,
    255,
    255,
};

const unsigned char kBlueTexels[16] = { 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255,
    255 };

struct Params
{
    float color[4];
    float place[4];
};

enum ParamIndex
{
    kParamGreen,
    kParamNearBlue,
    kParamFarRed,
    kParamBehindNear,
    kParamBeyondFar,
    kParamHalfWhite,
    kParamRed,
    kParamNearBright,
    kParamFarGreen,
    kParamHalf,
    kParamSliceZero,
    kParamSliceOne,
    kParamSliceQuarter,
    kParamSliceThreeQuarters,
    kParamCubePositiveX,
    kParamCubeNegativeY,
    kParamCubeNegativeZ,
    kParamCubeEdge,
    kParamWhite,
    kParamMaxColor,
    kParamQuarterGrey,
    kParamBlueMid,
    kParamRedMid,
    kParamGreenMid,
    kParamCubeOneNegativeY,
    kParamQuad,
    kParamLevelOne,
    kParamCoverage,
    kParamLevelTwo,
    kParamCount
};

enum
{
    kMaxParamStride = 1024
};

void setParams(unsigned char* bytes, unsigned int stride, int index, const Params& value)
{
    memcpy(bytes + stride * index, &value, sizeof(Params));
}

prisma::Driver* readDriver = nullptr;

prisma::RenderPassDesc keep(const prisma::RenderPassDesc& pass)
{
    prisma::RenderPassDesc next = pass;
    next.colorLoad = prisma::LoadOp::Load;
    next.depthLoad = prisma::LoadOp::Load;
    return next;
}

prisma::ShaderHandle makeShader(prisma::Driver* driver, const prisma::ShaderBlob& blob)
{
    return driver->createShader(prisma::shaderDesc(blob, driver->caps()));
}

bool pixelIs(int x, int y, int r, int g, int b, int tolerance = 1)
{
    unsigned char pixel[4] = { 0, 0, 0, 0 };
    prisma::Rect rect;
    rect.x = x;
    rect.y = 240 - 1 - y;
    rect.width = 1;
    rect.height = 1;
    if (!readDriver->readPixels(prisma::RenderTarget(), rect, pixel))
    {
        printf("pixel (%d,%d) could not be read\n", x, y);
        return false;
    }
    const int dr = pixel[0] - r;
    const int dg = pixel[1] - g;
    const int db = pixel[2] - b;
    const bool same = dr >= -tolerance && dr <= tolerance && dg >= -tolerance && dg <= tolerance &&
                      db >= -tolerance && db <= tolerance;
    if (!same) printf("pixel (%d,%d) is %d,%d,%d\n", x, y, pixel[0], pixel[1], pixel[2]);
    return same;
}


using namespace prisma;

struct MemoryBlobs
{
    struct Entry
    {
        ct::Vector<unsigned char> key;
        ct::Vector<unsigned char> value;
    };
    ct::Vector<Entry> entries;
    int inserts = 0;
    int hits = 0;

    Entry* find(const void* key, std::size_t size)
    {
        for (Entry& entry: entries)
            if (entry.key.size() == size && memcmp(entry.key.data(), key, size) == 0) return &entry;
        return nullptr;
    }

    static std::size_t retrieve(void* user, const void* key, std::size_t keySize, void* value,
            std::size_t valueSize)
    {
        MemoryBlobs* blobs = static_cast<MemoryBlobs*>(user);
        Entry* entry = blobs->find(key, keySize);
        if (!entry) return 0;
        if (entry->value.size() <= valueSize)
        {
            memcpy(value, entry->value.data(), entry->value.size());
            ++blobs->hits;
        }
        return entry->value.size();
    }

    static void insert(void* user, const void* key, std::size_t keySize, const void* value,
            std::size_t valueSize)
    {
        MemoryBlobs* blobs = static_cast<MemoryBlobs*>(user);
        Entry* entry = blobs->find(key, keySize);
        if (!entry)
        {
            blobs->entries.push_back(Entry());
            entry = &blobs->entries.back();
            entry->key.resize(keySize);
            memcpy(entry->key.data(), key, keySize);
        }
        entry->value.resize(valueSize);
        memcpy(entry->value.data(), value, valueSize);
        ++blobs->inserts;
    }
};

// Three drivers in a row share one blob cache: the first fills it, the second draws and
// dispatches with what it finds there, the third with a cache of garbage.
void checkBlobCache(DriverDesc desc, PlatformWindow* window)
{
    MemoryBlobs blobs;
    desc.blobCache.user = &blobs;
    desc.blobCache.retrieve = MemoryBlobs::retrieve;
    desc.blobCache.insert = MemoryBlobs::insert;
    for (int round = 0; round < 3; ++round)
    {
        if (round == 2)
            for (MemoryBlobs::Entry& entry: blobs.entries)
                for (unsigned char& byte: entry.value) byte ^= 0x5A;
        blobs.hits = 0;
        blobs.inserts = 0;
        DriverError error = DriverError::None;
        Driver* driver = createDriver(desc, &error);
        CHECK(driver != nullptr);
        if (!driver) return;
        readDriver = driver;
        const bool cached = driver->caps().pipelineCache;
        const ShaderHandle vertex = makeShader(driver, spec_vert);
        const ShaderHandle fragment = makeShader(driver, spec_frag);
        PipelineDesc pipelineDesc;
        pipelineDesc.vertexShader = vertex;
        pipelineDesc.fragmentShader = fragment;
        pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 2;
        pipelineDesc.vertexBufferCount = 1;
        pipelineDesc.attributeCount = 1;
        pipelineDesc.attributes[0].format = VertexFormat::Float2;
        pipelineDesc.specializationConstantCount = 1;
        pipelineDesc.specializationConstants[0].id = 1;
        pipelineDesc.specializationConstants[0].f = 1.0f;
        const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
        const float corners[] = { -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f,
            -1.0f, 1.0f };
        BufferDesc bufferDesc;
        bufferDesc.size = sizeof(corners);
        bufferDesc.data = corners;
        const BufferHandle quad = driver->createBuffer(bufferDesc);
        CHECK(pipeline.valid() && quad.valid());
        PipelineHandle compute;
        ShaderHandle computeShader;
        BufferHandle results;
        if (driver->caps().compute)
        {
            computeShader = makeShader(driver, push_comp);
            ComputePipelineDesc computeDesc;
            computeDesc.shader = computeShader;
            computeDesc.storageBufferCount = 1;
            computeDesc.storageBuffers[0].name = "Results";
            computeDesc.storageBuffers[0].slot = 0;
            compute = driver->createComputePipelineDeferred(computeDesc);
            PipelineStatus status = driver->pipelineStatus(compute);
            while (status == PipelineStatus::Pending) status = driver->pipelineStatus(compute);
            CHECK(status == PipelineStatus::Ready);
            BufferDesc resultsDesc;
            resultsDesc.usage = BufferUsage::Storage;
            resultsDesc.size = sizeof(std::uint32_t) * 4;
            results = driver->createBuffer(resultsDesc);
            CHECK(compute.valid() && results.valid());
        }
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(RenderPassDesc());
        driver->bindPipeline(pipeline);
        driver->bindVertexBuffer(0, quad, 0);
        driver->draw(6, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 255, 0));
        if (compute.valid())
        {
            const std::uint32_t first = 9;
            driver->setPushConstants(0, &first, 4);
            driver->beginComputePass();
            driver->bindPipeline(compute);
            driver->bindStorageBuffer(0, results, 0, sizeof(std::uint32_t) * 4);
            driver->dispatch(1, 1, 1);
            driver->endComputePass();
        }
        driver->endFrame();
        driver->present();
        if (compute.valid())
        {
            std::uint32_t values[4] = {};
            CHECK(driver->readBuffer(results, 0, sizeof(values), values));
            CHECK(values[0] == 9 && values[3] == 7);
            driver->destroy(results);
            driver->destroy(compute);
            driver->destroy(computeShader);
        }
        driver->destroy(quad);
        driver->destroy(pipeline);
        driver->destroy(fragment);
        driver->destroy(vertex);
        const int hits = blobs.hits;
        destroyDriver(driver);
        readDriver = nullptr;
        if (round == 0) CHECK(!cached || blobs.inserts > 0);
        if (round == 1) CHECK(!cached || (hits > 0 && blobs.inserts == 0));
        if (round == 2) CHECK(!cached || blobs.inserts > 0);
    }
}

// Fills layers or slices 1 and 2 of each texture from data with a padded row and a padded
// image, in one call, and reads every texel back.
const char* const* noExtensions(void*, std::uint32_t* count)
{
    *count = 0;
    return nullptr;
}

// Vulkan without a surface draws the window into images of its own, which take the colour
// space asked for; a real surface may not offer it (Mesa's headless surface offers sRGB only).
void checkWindowColorSpace(DriverDesc desc, PlatformWindow* window)
{
    VulkanPlatform offscreen;
    if (desc.vulkan)
    {
        offscreen = *desc.vulkan;
        offscreen.createSurface = nullptr;
        offscreen.instanceExtensions = noExtensions;
        desc.vulkan = &offscreen;
    }
    const ColorSpace spaces[2] = { ColorSpace::HDR10, ColorSpace::HDRLinear };
    for (ColorSpace space: spaces)
    {
        desc.windowColorSpace = space;
        DriverError error = DriverError::None;
        Driver* driver = createDriver(desc, &error);
        CHECK(driver != nullptr);
        if (!driver) return;
        readDriver = driver;
        messages = 0;
        const bool vulkan = driver->type() == DriverType::Vulkan;
        CHECK(driver->windowColorSpace() == (vulkan ? space : ColorSpace::SRGB));
        const ShaderHandle vertex = makeShader(driver, spec_vert);
        const ShaderHandle fragment = makeShader(driver, spec_frag);
        PipelineDesc pipelineDesc;
        pipelineDesc.vertexShader = vertex;
        pipelineDesc.fragmentShader = fragment;
        pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 2;
        pipelineDesc.vertexBufferCount = 1;
        pipelineDesc.attributeCount = 1;
        pipelineDesc.attributes[0].format = VertexFormat::Float2;
        const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
        const float corners[] = { -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f,
            -1.0f, 1.0f };
        BufferDesc bufferDesc;
        bufferDesc.size = sizeof(corners);
        bufferDesc.data = corners;
        const BufferHandle quad = driver->createBuffer(bufferDesc);
        CHECK(pipeline.valid() && quad.valid());
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(RenderPassDesc());
        driver->bindPipeline(pipeline);
        driver->bindVertexBuffer(0, quad, 0);
        driver->draw(6, 0);
        driver->endRenderPass();
        unsigned char pixel[4] = {};
        Rect rect;
        rect.x = 160;
        rect.y = 120;
        rect.width = 1;
        rect.height = 1;
        const bool read = driver->readPixels(RenderTarget(), rect, pixel);
        CHECK(read == !vulkan);
        CHECK(messages == (vulkan ? 1 : 0));
        if (messages != (vulkan ? 1 : 0)) printf("unexpected: %s\n", lastMessage);
        messages = 0;
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);
        driver->destroy(quad);
        driver->destroy(pipeline);
        driver->destroy(vertex);
        driver->destroy(fragment);
        destroyDriver(driver);
    }
    messages = 0;
}

// A flat varying has the value of the first vertex of its primitive.
void checkProvokingVertex(Driver* driver, PlatformWindow* window)
{
    if (skipIf(driver->caps().gles, "provoking vertex", "OpenGL ES takes the last vertex")) return;
    messages = 0;
    const ShaderHandle vertex = makeShader(driver, provoking_vert);
    const ShaderHandle fragment = makeShader(driver, provoking_frag);
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    desc.vertexBuffers[0].stride = sizeof(float) * 2;
    desc.vertexBufferCount = 1;
    desc.attributeCount = 1;
    desc.attributes[0].format = VertexFormat::Float2;
    const PipelineHandle list = driver->createPipeline(desc);
    desc.topology = Topology::TriangleStrip;
    const PipelineHandle strip = driver->createPipeline(desc);
    CHECK(list.valid() && strip.valid());

    // A triangle at each side, and a strip over the whole window.
    const float sides[] = { -1.0f, -1.0f, -0.2f, 0.0f, -1.0f, 1.0f, 1.0f, -1.0f, 1.0f, 1.0f, 0.2f,
        0.0f };
    const float whole[] = { -1.0f, -1.0f, -1.0f, 1.0f, 1.0f, -1.0f, 1.0f, 1.0f };
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(sides);
    bufferDesc.data = sides;
    const BufferHandle listVertices = driver->createBuffer(bufferDesc);
    bufferDesc.size = sizeof(whole);
    bufferDesc.data = whole;
    const BufferHandle stripVertices = driver->createBuffer(bufferDesc);

    pump(window);
    driver->beginFrame();
    driver->beginRenderPass(RenderPassDesc());
    driver->bindPipeline(list);
    driver->bindVertexBuffer(0, listVertices, 0);
    driver->draw(6, 0);
    driver->endRenderPass();
    CHECK(pixelIs(40, 120, 255, 0, 0));
    CHECK(pixelIs(280, 120, 255, 255, 255));
    driver->beginRenderPass(RenderPassDesc());
    driver->bindPipeline(strip);
    driver->bindVertexBuffer(0, stripVertices, 0);
    driver->draw(4, 0);
    driver->endRenderPass();
    CHECK(pixelIs(80, 60, 255, 0, 0));
    CHECK(pixelIs(240, 180, 0, 255, 0));
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    driver->destroy(listVertices);
    driver->destroy(stripVertices);
    driver->destroy(list);
    driver->destroy(strip);
    driver->destroy(vertex);
    driver->destroy(fragment);
}

void checkPitchedUploads(Driver* driver)
{
    const TextureType types[3] = { TextureType::Texture2DArray, TextureType::Texture3D,
        TextureType::TextureCube };
    for (TextureType type: types)
    {
        const std::uint32_t layers = type == TextureType::TextureCube ? 6 : 4;
        unsigned char initial[6 * 4 * 4 * 4];
        memset(initial, 0x11, sizeof(initial));
        TextureDesc desc;
        desc.type = type;
        desc.width = 4;
        desc.height = 4;
        desc.depth = type == TextureType::TextureCube ? 1 : layers;
        desc.usage = kTextureSampled | kTextureRenderTarget;
        desc.data = initial;
        const TextureHandle texture = driver->createTexture(desc);
        CHECK(texture.valid());

        unsigned char data[2 * 3 * 3 * 4];
        memset(data, 0xEE, sizeof(data));
        for (int z = 0; z < 2; ++z)
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x)
                    for (int c = 0; c < 4; ++c)
                        data[((z * 3 + y) * 3 + x) * 4 + c] =
                                static_cast<unsigned char>(40 + z * 80 + y * 20 + x * 10 + c);
        TextureRegion region;
        region.layer = 1;
        region.x = 1;
        region.y = 2;
        region.width = 2;
        region.height = 2;
        region.depth = 2;
        region.rowLength = 3;
        region.imageHeight = 3;
        messages = 0;
        driver->updateTextureRegion(texture, region, data);
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        bool same = true;
        for (std::uint32_t layer = 0; layer < layers; ++layer)
        {
            unsigned char texels[4 * 4 * 4] = {};
            RenderTarget target;
            target.texture = texture;
            target.layer = layer;
            Rect rect;
            rect.width = 4;
            rect.height = 4;
            same = same && driver->readPixels(target, rect, texels);
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x)
                    for (int c = 0; c < 4; ++c)
                    {
                        const bool inside = layer >= 1 && layer <= 2 && x >= 1 && x <= 2 && y >= 2;
                        const int z = static_cast<int>(layer) - 1;
                        const int expected =
                                inside ? 40 + z * 80 + (y - 2) * 20 + (x - 1) * 10 + c : 0x11;
                        same = same && texels[(y * 4 + x) * 4 + c] == expected;
                    }
        }
        CHECK(same);

        TextureRegion past = region;
        past.layer = layers - 1;
        driver->updateTextureRegion(texture, past, data);
        TextureRegion narrow = region;
        narrow.rowLength = 1;
        driver->updateTextureRegion(texture, narrow, data);
        CHECK(messages == 2);
        if (messages != 2) printf("unexpected: %s\n", lastMessage);
        messages = 0;
        driver->destroy(texture);
    }
}

void checkRegionHeights(Driver* driver)
{
    const TextureType types[3] = { TextureType::Texture2DArray, TextureType::TextureCube,
        TextureType::Texture3D };
    for (TextureType type: types)
    {
        for (std::uint32_t height = 1; height <= 3; height += 2)
        {
            const std::uint32_t layers = type == TextureType::TextureCube ? 6 : 4;
            unsigned char initial[6 * 8 * 8 * 4];
            memset(initial, 0x11, sizeof(initial));
            TextureDesc desc;
            desc.type = type;
            desc.width = 8;
            desc.height = 8;
            desc.depth = type == TextureType::TextureCube ? 1 : layers;
            desc.usage = kTextureSampled;
            desc.data = initial;
            const TextureHandle texture = driver->createTexture(desc);
            CHECK(texture.valid());

            unsigned char data[2 * 3 * 3 * 4];
            for (std::uint32_t i = 0; i < sizeof(data); ++i)
                data[i] = static_cast<unsigned char>(40 + i);
            TextureRegion region;
            region.layer = 1;
            region.x = 1;
            region.y = 2;
            region.width = 3;
            region.height = height;
            region.depth = 2;
            messages = 0;
            driver->updateTextureRegion(texture, region, data);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            bool same = true;
            for (std::uint32_t layer = 0; layer < layers; ++layer)
            {
                unsigned char texels[8 * 8 * 4] = {};
                RenderTarget target;
                target.texture = texture;
                target.layer = layer;
                Rect rect;
                rect.width = 8;
                rect.height = 8;
                same = same && driver->readPixels(target, rect, texels);
                for (std::uint32_t y = 0; y < 8; ++y)
                    for (std::uint32_t x = 0; x < 8; ++x)
                        for (std::uint32_t c = 0; c < 4; ++c)
                        {
                            const bool inside = layer >= 1 && layer <= 2 && x >= 1 && x <= 3 &&
                                                y >= 2 && y < 2 + height;
                            const std::uint32_t source =
                                    ((layer - 1) * height + (y - 2)) * 3 * 4 + (x - 1) * 4 + c;
                            const int expected = inside ? 40 + static_cast<int>(source) : 0x11;
                            same = same && texels[(y * 8 + x) * 4 + c] == expected;
                        }
            }
            CHECK(same);
            if (!same)
                printf("region heights: type %d height %u\n", static_cast<int>(type), height);
            driver->destroy(texture);
        }
    }
}

double srgbToLinear(int value)
{
    const double c = value / 255.0;
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

int linearToSrgb(double value)
{
    const double c = value <= 0.0031308 ? value * 12.92 : 1.055 * pow(value, 1.0 / 2.4) - 0.055;
    return static_cast<int>(c * 255.0 + 0.5);
}

void checkOddMipmaps(Driver* driver)
{
    struct Case
    {
        TextureType type;
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t layers;
    };
    const Case cases[] = { { TextureType::Texture2D, 45, 45, 1 },
        { TextureType::Texture2D, 80, 45, 1 }, { TextureType::Texture2D, 45, 80, 1 },
        { TextureType::Texture2D, 1, 45, 1 }, { TextureType::Texture2DArray, 80, 45, 3 },
        { TextureType::TextureCube, 45, 45, 6 } };
    for (const Case& item: cases)
    {
        const std::uint32_t width = item.width;
        const std::uint32_t height = item.height;
        ct::Vector<unsigned char> texels;
        texels.resize(width * height * 4 * item.layers);
        for (std::uint32_t layer = 0; layer < item.layers; ++layer)
            for (std::uint32_t y = 0; y < height; ++y)
                for (std::uint32_t x = 0; x < width; ++x)
                {
                    unsigned char* texel =
                            texels.data() + ((layer * height + y) * width + x) * 4;
                    texel[0] = static_cast<unsigned char>(x * 3 + layer);
                    texel[1] = static_cast<unsigned char>(y * 3 + layer * 2);
                    texel[2] = static_cast<unsigned char>((x + y) * 2);
                    texel[3] = 255;
                }
        TextureDesc desc;
        desc.type = item.type;
        desc.depth = item.type == TextureType::Texture2DArray ? item.layers : 1;
        desc.format = TextureFormat::RGBA8;
        desc.width = width;
        desc.height = height;
        desc.mipLevels = 0;
        desc.usage = kTextureSampled;
        desc.data = texels.data();
        messages = 0;
        const TextureHandle texture = driver->createTexture(desc);
        CHECK(texture.valid());
        driver->generateMipmaps(texture);
        CHECK(messages == 0);
        const std::uint32_t outWidth = width > 1 ? width / 2 : 1;
        const std::uint32_t outHeight = height / 2;
        ct::Vector<unsigned char> mip;
        mip.resize(outWidth * outHeight * 4);
        RenderTarget target;
        target.texture = texture;
        target.mip = 1;
        Rect rect;
        rect.width = outWidth;
        rect.height = outHeight;
        std::uint32_t wrong = 0;
        for (std::uint32_t layer = 0; layer < item.layers; ++layer)
        {
            target.layer = layer;
            CHECK(driver->readPixels(target, rect, mip.data()));
            const unsigned char* source = texels.data() + layer * width * height * 4;
            for (std::uint32_t y = 0; y < outHeight; ++y)
                for (std::uint32_t x = 0; x < outWidth; ++x)
                {
                    const float sx = (x + 0.5f) * width / outWidth - 0.5f;
                    const float sy = (y + 0.5f) * height / outHeight - 0.5f;
                    int x0 = static_cast<int>(sx < 0 ? -1.0f : sx);
                    int y0 = static_cast<int>(sy < 0 ? -1.0f : sy);
                    const float fx = sx - x0;
                    const float fy = sy - y0;
                    const int xs[2] = { x0 < 0 ? 0 : x0,
                        x0 + 1 >= static_cast<int>(width) ? static_cast<int>(width) - 1 : x0 + 1 };
                    const int ys[2] = { y0 < 0 ? 0 : y0,
                        y0 + 1 >= static_cast<int>(height) ? static_cast<int>(height) - 1 : y0 + 1 };
                    for (int c = 0; c < 3; ++c)
                    {
                        const float top = source[(ys[0] * width + xs[0]) * 4 + c] * (1 - fx) +
                                          source[(ys[0] * width + xs[1]) * 4 + c] * fx;
                        const float bottom = source[(ys[1] * width + xs[0]) * 4 + c] * (1 - fx) +
                                             source[(ys[1] * width + xs[1]) * 4 + c] * fx;
                        const float expected = top * (1 - fy) + bottom * fy;
                        const float difference = mip[(y * outWidth + x) * 4 + c] - expected;
                        if (difference < -1.5f || difference > 1.5f) ++wrong;
                    }
                }
        }
        if (wrong)
            printf("odd mip type %d %ux%u: %u wrong channels\n", static_cast<int>(item.type), width,
                    height, wrong);
        CHECK(wrong == 0);
        driver->destroy(texture);
    }
}

void checkMipmapsInsidePass(Driver* driver)
{
    TextureDesc targetDesc;
    targetDesc.width = 8;
    targetDesc.height = 8;
    targetDesc.usage = kTextureRenderTarget | kTextureSampled;
    const TextureHandle target = driver->createTexture(targetDesc);
    const ShaderHandle vertex = makeShader(driver, no_buffer_vert);
    const ShaderHandle fragment = makeShader(driver, red_frag);
    PipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertex;
    pipelineDesc.fragmentShader = fragment;
    pipelineDesc.targets.window = false;
    pipelineDesc.targets.colors[0] = TextureFormat::RGBA8;
    pipelineDesc.targets.colorCount = 1;
    const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
    CHECK(pipeline.valid());

    unsigned char texels[8 * 8 * 4];
    memset(texels, 90, sizeof(texels));
    TextureDesc desc;
    desc.width = 8;
    desc.height = 8;
    desc.mipLevels = 0;
    desc.data = texels;
    desc.generateMipmaps = true;

    RenderPassDesc pass;
    pass.colors[0].texture = target;
    pass.colorCount = 1;
    driver->beginRenderPass(pass);
    Rect left;
    left.width = 4;
    left.height = 8;
    driver->setScissor(left);
    const TextureHandle texture = driver->createTexture(desc);
    CHECK(texture.valid());
    driver->bindPipeline(pipeline);
    driver->draw(3, 0);
    driver->endRenderPass();

    unsigned char pixels[8 * 8 * 4] = {};
    Rect whole;
    whole.width = 8;
    whole.height = 8;
    RenderTarget source;
    source.texture = target;
    CHECK(driver->readPixels(source, whole, pixels));
    CHECK(pixels[0] == 255);
    CHECK(pixels[3 * 4] == 255);
    CHECK(pixels[4 * 4] == 0);

    unsigned char mip[4] = {};
    source.texture = texture;
    source.mip = 3;
    whole.width = 1;
    whole.height = 1;
    CHECK(driver->readPixels(source, whole, mip));
    CHECK(mip[0] == 90);
    driver->destroy(texture);
    driver->destroy(pipeline);
    driver->destroy(vertex);
    driver->destroy(fragment);
    driver->destroy(target);
}

void checkSrgbMipmaps(Driver* driver)
{
    const TextureType types[3] = { TextureType::Texture2D, TextureType::TextureCube,
        TextureType::Texture3D };
    const int colorA[3] = { 220, 255, 130 };
    const int colorB[3] = { 40, 0, 250 };
    for (TextureType type: types)
    {
        const std::uint32_t layers =
                type == TextureType::TextureCube ? 6 : (type == TextureType::Texture3D ? 4 : 1);
        unsigned char texels[6 * 4 * 4 * 4];
        for (std::uint32_t layer = 0; layer < layers; ++layer)
            for (std::uint32_t y = 0; y < 4; ++y)
                for (std::uint32_t x = 0; x < 4; ++x)
                {
                    const bool first = (layer + x + y) % 2 == 0;
                    unsigned char* texel = texels + ((layer * 4 + y) * 4 + x) * 4;
                    for (int c = 0; c < 3; ++c)
                        texel[c] = static_cast<unsigned char>(first ? colorA[c] : colorB[c]);
                    texel[3] = 255;
                }
        TextureDesc desc;
        desc.type = type;
        desc.format = TextureFormat::RGBA8Srgb;
        desc.width = 4;
        desc.height = 4;
        desc.depth = type == TextureType::Texture3D ? 4 : 1;
        desc.mipLevels = 0;
        desc.usage = kTextureSampled;
        desc.data = texels;
        messages = 0;
        const TextureHandle texture = driver->createTexture(desc);
        CHECK(texture.valid());
        driver->generateMipmaps(texture);
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        const std::uint32_t mipLayers =
                type == TextureType::TextureCube ? 6 : (type == TextureType::Texture3D ? 2 : 1);
        bool same = true;
        for (std::uint32_t layer = 0; layer < mipLayers; ++layer)
        {
            unsigned char mip[2 * 2 * 4] = {};
            RenderTarget target;
            target.texture = texture;
            target.mip = 1;
            target.layer = layer;
            Rect rect;
            rect.width = 2;
            rect.height = 2;
            same = same && driver->readPixels(target, rect, mip);
            for (int texel = 0; texel < 4; ++texel)
            {
                for (int c = 0; c < 3; ++c)
                {
                    const int expected =
                            linearToSrgb((srgbToLinear(colorA[c]) + srgbToLinear(colorB[c])) * 0.5);
                    const int difference = mip[texel * 4 + c] - expected;
                    if (difference < -1 || difference > 1)
                    {
                        same = false;
                        printf("srgb mip: type %d layer %u texel %d channel %d is %d, expected "
                               "%d\n",
                                static_cast<int>(type), layer, texel, c, mip[texel * 4 + c],
                                expected);
                    }
                }
                same = same && mip[texel * 4 + 3] == 255;
            }
        }
        CHECK(same);
        driver->destroy(texture);
    }
}

struct DepthProbe
{
    BufferHandle covering;
    ShaderHandle vertex;
    ShaderHandle fragment;
    PipelineHandle pipeline;
    SamplerHandle nearest;
};

DepthProbe makeDepthProbe(Driver* driver)
{
    DepthProbe probe;
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(kCoveringTriangle);
    bufferDesc.data = kCoveringTriangle;
    probe.covering = driver->createBuffer(bufferDesc);
    probe.vertex = makeShader(driver, textured_vert);
    probe.fragment = makeShader(driver, textured_frag);
    PipelineDesc viewDesc;
    viewDesc.vertexShader = probe.vertex;
    viewDesc.fragmentShader = probe.fragment;
    viewDesc.vertexBuffers[0].stride = sizeof(float) * 2;
    viewDesc.vertexBufferCount = 1;
    viewDesc.attributeCount = 1;
    viewDesc.attributes[0].format = VertexFormat::Float2;
    viewDesc.textureCount = 1;
    viewDesc.textures[0].name = "uTexture";
    viewDesc.textures[0].slot = 3;
    viewDesc.targets.window = false;
    viewDesc.targets.colorCount = 1;
    viewDesc.targets.colors[0] = TextureFormat::RGBA8;
    probe.pipeline = driver->createPipeline(viewDesc);
    SamplerDesc samplerDesc;
    samplerDesc.minFilter = Filter::Nearest;
    samplerDesc.magFilter = Filter::Nearest;
    samplerDesc.mipFilter = MipFilter::None;
    samplerDesc.addressU = AddressMode::ClampToEdge;
    samplerDesc.addressV = AddressMode::ClampToEdge;
    probe.nearest = driver->createSampler(samplerDesc);
    CHECK(probe.covering.valid() && probe.pipeline.valid() && probe.nearest.valid());
    return probe;
}

void destroyDepthProbe(Driver* driver, const DepthProbe& probe)
{
    driver->destroy(probe.nearest);
    driver->destroy(probe.pipeline);
    driver->destroy(probe.fragment);
    driver->destroy(probe.vertex);
    driver->destroy(probe.covering);
}

void drawDepthProbe(Driver* driver, const DepthProbe& probe, TextureHandle view,
        TextureHandle depth)
{
    RenderPassDesc pass;
    pass.colors[0].texture = view;
    pass.colorCount = 1;
    driver->beginRenderPass(pass);
    driver->bindPipeline(probe.pipeline);
    driver->bindVertexBuffer(0, probe.covering, 0);
    driver->bindTexture(3, depth, probe.nearest);
    driver->draw(3, 0);
    driver->endRenderPass();
}

void checkDepthResolve(Driver* driver, PlatformWindow* window, TextureFormat format)
{
    const DepthProbe probe = makeDepthProbe(driver);
    const float kWedge[6] = { -1.0f, -1.0f, 1.0f, 0.0f, -1.0f, 1.0f };
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(kWedge);
    bufferDesc.data = kWedge;
    const BufferHandle wedge = driver->createBuffer(bufferDesc);
    const ShaderHandle plainVertex = makeShader(driver, plain_vert);
    const ShaderHandle redFragment = makeShader(driver, red_frag);
    PipelineDesc wedgeDesc;
    wedgeDesc.vertexShader = plainVertex;
    wedgeDesc.fragmentShader = redFragment;
    wedgeDesc.vertexBuffers[0].stride = sizeof(float) * 2;
    wedgeDesc.vertexBufferCount = 1;
    wedgeDesc.attributeCount = 1;
    wedgeDesc.attributes[0].format = VertexFormat::Float2;
    wedgeDesc.depthTest = true;
    wedgeDesc.targets.window = false;
    wedgeDesc.targets.colorCount = 1;
    wedgeDesc.targets.colors[0] = TextureFormat::RGBA8;
    wedgeDesc.targets.depth = format;
    wedgeDesc.targets.samples = 4;
    const PipelineHandle wedgePipeline = driver->createPipeline(wedgeDesc);
    CHECK(wedge.valid() && wedgePipeline.valid());

    TextureDesc desc;
    desc.width = 64;
    desc.height = 64;
    desc.usage = kTextureSampled | kTextureRenderTarget;
    const TextureHandle view = driver->createTexture(desc);
    desc.format = format;
    const TextureHandle resolvedDepth = driver->createTexture(desc);
    desc.usage = kTextureRenderTarget;
    desc.samples = 4;
    const TextureHandle msaaDepth = driver->createTexture(desc);
    desc.format = TextureFormat::RGBA8;
    const TextureHandle msaaColor = driver->createTexture(desc);
    CHECK(view.valid() && resolvedDepth.valid() && msaaDepth.valid() && msaaColor.valid());

    RenderPassDesc msaaPass;
    msaaPass.colors[0].texture = msaaColor;
    msaaPass.colorCount = 1;
    msaaPass.depth.texture = msaaDepth;
    msaaPass.depthResolve.texture = resolvedDepth;
    msaaPass.colorStore = StoreOp::Discard;

    messages = 0;
    pump(window);
    driver->beginFrame();
    driver->beginRenderPass(msaaPass);
    driver->bindPipeline(wedgePipeline);
    driver->bindVertexBuffer(0, wedge, 0);
    driver->draw(3, 0);
    driver->endRenderPass();
    drawDepthProbe(driver, probe, view, resolvedDepth);
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);

    unsigned char texels[64 * 64 * 4] = {};
    RenderTarget target;
    target.texture = view;
    Rect rect;
    rect.width = 64;
    rect.height = 64;
    CHECK(driver->readPixels(target, rect, texels));
    const int inside = texels[(32 * 64 + 8) * 4];
    const int outside = texels[(4 * 64 + 60) * 4];
    int insideCount = 0;
    int outsideCount = 0;
    int between = 0;
    for (int i = 0; i < 64 * 64; ++i)
    {
        const int value = texels[i * 4];
        if (value >= inside - 2 && value <= inside + 2) ++insideCount;
        else if (value >= outside - 2 && value <= outside + 2)
            ++outsideCount;
        else
            ++between;
    }
    CHECK(outside >= 250 && inside < 200);
    CHECK(insideCount > 500 && outsideCount > 500);
    CHECK(between == 0);
    if (between)
        printf("depth resolve (format %d): %d pixels neither inside (%d) nor outside (%d)\n",
                static_cast<int>(format), between, inside, outside);

    driver->destroy(msaaColor);
    driver->destroy(msaaDepth);
    driver->destroy(resolvedDepth);
    driver->destroy(view);
    driver->destroy(wedgePipeline);
    driver->destroy(redFragment);
    driver->destroy(plainVertex);
    driver->destroy(wedge);
    destroyDepthProbe(driver, probe);
}

// The samples of a multisampled target read one by one, against the resolve of the driver.
void checkSampledMultisample(Driver* driver, const PipelineDesc& flat, BufferHandle wedge,
        BufferHandle params, std::uint64_t offset, SamplerHandle sampler, bool web)
{
    const bool supported = driver->caps().sampledMultisample;
    CHECK(supported || web || driver->caps().gles);
    TextureDesc desc;
    desc.width = 320;
    desc.height = 240;
    desc.samples = 4;
    desc.usage = kTextureSampled | kTextureRenderTarget;
    messages = 0;
    const TextureHandle color = driver->createTexture(desc);
    CHECK(color.valid() == supported && messages == (supported ? 0 : 1));
    messages = 0;
    if (!supported) return;
    desc.format = TextureFormat::Depth32F;
    const TextureHandle depth = driver->createTexture(desc);
    desc.usage = kTextureRenderTarget;
    const TextureHandle plainDepth = driver->createTexture(desc);
    desc.format = TextureFormat::RGBA8;
    desc.samples = 1;
    desc.usage = kTextureSampled | kTextureRenderTarget;
    const TextureHandle resolved = driver->createTexture(desc);
    const TextureHandle read = driver->createTexture(desc);

    PipelineDesc drawDesc = flat;
    drawDesc.blend = false;
    drawDesc.depthTest = true;
    drawDesc.targets.window = false;
    drawDesc.targets.colorCount = 1;
    drawDesc.targets.colors[0] = TextureFormat::RGBA8;
    drawDesc.targets.depth = TextureFormat::Depth32F;
    drawDesc.targets.samples = 4;
    const PipelineHandle draw = driver->createPipeline(drawDesc);
    PipelineDesc readDesc;
    readDesc.vertexShader = makeShader(driver, no_buffer_vert);
    readDesc.fragmentShader = makeShader(driver, samples_frag);
    readDesc.textures[0].name = "uImage";
    readDesc.textures[0].slot = 3;
    readDesc.textureCount = 1;
    readDesc.targets.window = false;
    readDesc.targets.colorCount = 1;
    readDesc.targets.colors[0] = TextureFormat::RGBA8;
    const PipelineHandle samples = driver->createPipeline(readDesc);
    CHECK(depth.valid() && plainDepth.valid() && resolved.valid() && read.valid());
    CHECK(draw.valid() && samples.valid());

    const auto texel = [&](TextureHandle texture, int x, int y, unsigned char* out) {
        RenderTarget target;
        target.texture = texture;
        Rect one;
        one.x = x;
        one.y = y;
        one.width = 1;
        one.height = 1;
        CHECK(driver->readPixels(target, one, out));
    };
    const int points[3][2] = { { 40, 120 }, { 300, 20 }, { 161, 179 } };
    // The second round pairs the texture with a depth buffer no shader reads.
    for (int round = 0; round < 2; ++round)
    {
        driver->beginFrame();
        RenderPassDesc pass;
        pass.colors[0].texture = color;
        pass.colorCount = 1;
        pass.depth.texture = round == 0 ? depth : plainDepth;
        pass.resolves[0].texture = resolved;
        driver->beginRenderPass(pass);
        driver->bindPipeline(draw);
        driver->bindUniformBuffer(2, params, offset, sizeof(Params));
        driver->bindVertexBuffer(0, wedge, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        RenderPassDesc readPass;
        readPass.colors[0].texture = read;
        readPass.colorCount = 1;
        for (int source = 0; source < (round == 0 ? 2 : 1); ++source)
        {
            driver->beginRenderPass(readPass);
            driver->bindPipeline(samples);
            driver->bindTexture(3, source == 0 ? color : depth, sampler);
            driver->draw(3, 0);
            driver->endRenderPass();
            for (int i = 0; i < 3; ++i)
            {
                unsigned char own[4] = {};
                unsigned char expected[4] = {};
                texel(read, points[i][0], points[i][1], own);
                texel(resolved, points[i][0], points[i][1], expected);
                CHECK(own[1] == (i == 2 ? 255 : 0));
                if (source == 0) CHECK(abs(own[0] - expected[0]) <= 1);
                else if (i == 1) CHECK(own[0] == 255 && own[2] == 255);
                else CHECK(own[0] > 0 && own[0] < 255);
                if (failures)
                    printf("samples: round %d source %d point %d: %d %d %d, resolve %d\n", round,
                            source, i, own[0], own[1], own[2], expected[0]);
            }
        }
        driver->endFrame();
        driver->present();
    }
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    driver->destroy(samples);
    driver->destroy(draw);
    driver->destroy(readDesc.vertexShader);
    driver->destroy(readDesc.fragmentShader);
    for (TextureHandle texture: { color, depth, plainDepth, resolved, read })
        driver->destroy(texture);
    messages = 0;
}

void checkDepthCopy(Driver* driver, PlatformWindow* window)
{
    const DepthProbe probe = makeDepthProbe(driver);
    TextureDesc desc;
    desc.format = TextureFormat::Depth32F;
    desc.width = 32;
    desc.height = 32;
    desc.usage = kTextureRenderTarget;
    const TextureHandle source = driver->createTexture(desc);
    desc.usage = kTextureSampled | kTextureRenderTarget;
    const TextureHandle destination = driver->createTexture(desc);
    desc.format = TextureFormat::RGBA8;
    const TextureHandle view = driver->createTexture(desc);
    CHECK(source.valid() && destination.valid() && view.valid());

    RenderPassDesc fillSource;
    fillSource.depth.texture = source;
    fillSource.clearDepth = 0.25f;
    RenderPassDesc fillDestination;
    fillDestination.depth.texture = destination;
    fillDestination.clearDepth = 1.0f;
    TextureCopy partial;
    partial.source = source;
    partial.sourceX = 8;
    partial.sourceY = 8;
    partial.destination = destination;
    partial.destinationX = 16;
    partial.destinationY = 12;
    partial.width = 8;
    partial.height = 8;

    messages = 0;
    pump(window);
    driver->beginFrame();
    driver->beginRenderPass(fillSource);
    driver->endRenderPass();
    driver->beginRenderPass(fillDestination);
    driver->endRenderPass();
    driver->copyTexture(partial);
    const int refused = messages;
    drawDepthProbe(driver, probe, view, destination);
    driver->endFrame();
    driver->present();

    unsigned char texels[32 * 32 * 4] = {};
    RenderTarget target;
    target.texture = view;
    Rect rect;
    rect.width = 32;
    rect.height = 32;
    CHECK(driver->readPixels(target, rect, texels));
    bool right = true;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
        {
            const bool copied = refused == 0 && x >= 16 && x < 24 && y >= 12 && y < 20;
            const int value = texels[(y * 32 + x) * 4];
            right = right && (copied ? value >= 62 && value <= 66 : value >= 254);
        }
    CHECK(refused <= 1);
    CHECK(right);
    if (!right) printf("partial depth copy: refused %d, destination is wrong\n", refused);
    driver->destroy(view);
    driver->destroy(destination);
    driver->destroy(source);
    destroyDepthProbe(driver, probe);
}

void checkDepthOnly(Driver* driver, PlatformWindow* window)
{
    const DepthProbe probe = makeDepthProbe(driver);
    const float kWedge[6] = { -1.0f, -1.0f, 1.0f, 0.0f, -1.0f, 1.0f };
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(kWedge);
    bufferDesc.data = kWedge;
    const BufferHandle wedge = driver->createBuffer(bufferDesc);
    const ShaderHandle plainVertex = makeShader(driver, plain_vert);
    PipelineDesc wedgeDesc;
    wedgeDesc.vertexShader = plainVertex;
    wedgeDesc.vertexBuffers[0].stride = sizeof(float) * 2;
    wedgeDesc.vertexBufferCount = 1;
    wedgeDesc.attributeCount = 1;
    wedgeDesc.attributes[0].format = VertexFormat::Float2;
    wedgeDesc.depthTest = true;
    wedgeDesc.targets.window = false;
    wedgeDesc.targets.colorCount = 0;
    wedgeDesc.targets.depth = TextureFormat::Depth32F;
    const PipelineHandle wedgePipeline = driver->createPipeline(wedgeDesc);
    CHECK(wedge.valid() && wedgePipeline.valid());

    TextureDesc desc;
    desc.width = 64;
    desc.height = 64;
    desc.usage = kTextureSampled | kTextureRenderTarget;
    const TextureHandle view = driver->createTexture(desc);
    desc.format = TextureFormat::Depth32F;
    const TextureHandle depth = driver->createTexture(desc);
    CHECK(view.valid() && depth.valid());

    RenderPassDesc depthPass;
    depthPass.depth.texture = depth;
    depthPass.clearDepth = 1.0f;

    messages = 0;
    pump(window);
    driver->beginFrame();
    driver->beginRenderPass(depthPass);
    driver->bindPipeline(wedgePipeline);
    driver->bindVertexBuffer(0, wedge, 0);
    driver->draw(3, 0);
    driver->endRenderPass();
    drawDepthProbe(driver, probe, view, depth);
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);

    unsigned char texels[64 * 64 * 4] = {};
    RenderTarget target;
    target.texture = view;
    Rect rect;
    rect.width = 64;
    rect.height = 64;
    CHECK(driver->readPixels(target, rect, texels));
    int insideCount = 0;
    int outsideCount = 0;
    int between = 0;
    for (int i = 0; i < 64 * 64; ++i)
    {
        const int value = texels[i * 4];
        if (value >= 126 && value <= 130) ++insideCount;
        else if (value >= 254)
            ++outsideCount;
        else
            ++between;
    }
    CHECK(insideCount > 500 && outsideCount > 500 && between == 0);
    if (insideCount <= 500 || outsideCount <= 500 || between)
        printf("depth-only pipeline: %d at 0.5, %d at 1.0, %d other\n", insideCount, outsideCount,
                between);

    driver->destroy(depth);
    driver->destroy(view);
    driver->destroy(wedgePipeline);
    driver->destroy(plainVertex);
    driver->destroy(wedge);
    destroyDepthProbe(driver, probe);
}

void checkUnreadVaryings(Driver* driver, PlatformWindow* window)
{
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(kCoveringTriangle);
    bufferDesc.data = kCoveringTriangle;
    const BufferHandle covering = driver->createBuffer(bufferDesc);
    const ShaderHandle vertex = makeShader(driver, textured_vert);
    const ShaderHandle fragment = makeShader(driver, frag_coord_frag);
    PipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertex;
    pipelineDesc.fragmentShader = fragment;
    pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 2;
    pipelineDesc.vertexBufferCount = 1;
    pipelineDesc.attributeCount = 1;
    pipelineDesc.attributes[0].format = VertexFormat::Float2;
    pipelineDesc.targets.window = false;
    pipelineDesc.targets.colorCount = 1;
    pipelineDesc.targets.colors[0] = TextureFormat::RGBA8;
    const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
    TextureDesc desc;
    desc.width = 32;
    desc.height = 32;
    desc.usage = kTextureRenderTarget;
    const TextureHandle color = driver->createTexture(desc);
    CHECK(covering.valid() && pipeline.valid() && color.valid());

    RenderPassDesc pass;
    pass.colors[0].texture = color;
    pass.colorCount = 1;
    messages = 0;
    pump(window);
    driver->beginFrame();
    driver->beginRenderPass(pass);
    driver->bindPipeline(pipeline);
    driver->bindVertexBuffer(0, covering, 0);
    driver->draw(3, 0);
    driver->endRenderPass();
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);

    unsigned char texels[32 * 32 * 4] = {};
    RenderTarget target;
    target.texture = color;
    Rect rect;
    rect.width = 32;
    rect.height = 32;
    CHECK(driver->readPixels(target, rect, texels));
    bool right = true;
    for (int i = 0; i < 32 * 32; ++i)
    {
        const bool left = i % 32 < 16;
        right = right && texels[i * 4] == (left ? 255 : 0) &&
                texels[i * 4 + 1] == (left ? 0 : 255) && texels[i * 4 + 3] == 255;
    }
    CHECK(right);
    if (!right) printf("fragment shader that reads no vertex output: wrong colours\n");

    driver->destroy(color);
    driver->destroy(pipeline);
    driver->destroy(fragment);
    driver->destroy(vertex);
    driver->destroy(covering);
}

// The same point and the same gl_FragCoord test in the window and in a texture, and the samples
// a point covers.
void checkPoints(Driver* driver, PlatformWindow* window)
{
    const Caps& caps = driver->caps();
    CHECK(caps.deviceName[0] != 0);
    printf("device: %s (%s)%s\n", caps.deviceName, caps.deviceVendor,
            caps.softwareDevice ? ", software" : "");

    const ShaderHandle pointVertex = makeShader(driver, point_vert);
    const ShaderHandle pointFragment = makeShader(driver, point_frag);
    const ShaderHandle rowsVertex = makeShader(driver, no_buffer_vert);
    const ShaderHandle rowsFragment = makeShader(driver, frag_coord_y_frag);
    TextureDesc textureDesc;
    textureDesc.width = 320;
    textureDesc.height = 240;
    textureDesc.usage = kTextureRenderTarget;
    const TextureHandle color = driver->createTexture(textureDesc);
    const QueryHandle samples = driver->createQuery(QueryType::Samples);
    CHECK(samples.valid() == caps.sampleQueries);

    static unsigned char pixels[320 * 240 * 4];
    for (int offscreen = 0; offscreen < 2; ++offscreen)
        for (int rows = 0; rows < 2; ++rows)
        {
            PipelineDesc desc;
            desc.vertexShader = rows ? rowsVertex : pointVertex;
            desc.fragmentShader = rows ? rowsFragment : pointFragment;
            desc.topology = rows ? Topology::Triangles : Topology::Points;
            if (offscreen)
            {
                desc.targets.window = false;
                desc.targets.colorCount = 1;
                desc.targets.colors[0] = TextureFormat::RGBA8;
            }
            const PipelineHandle pipeline = driver->createPipeline(desc);
            CHECK(pipeline.valid());
            RenderPassDesc pass;
            if (offscreen)
            {
                pass.colors[0].texture = color;
                pass.colorCount = 1;
            }
            RenderTarget target;
            if (offscreen) target.texture = color;
            Rect rect;
            rect.width = 320;
            rect.height = 240;
            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(pass);
            driver->bindPipeline(pipeline);
            if (samples.valid()) driver->beginQuery(samples);
            driver->draw(rows ? 3 : 1, 0);
            if (samples.valid()) driver->endQuery(samples);
            driver->endRenderPass();
            CHECK(driver->readPixels(target, rect, pixels));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            // Rows of the picture from the top of clip space down.
            const auto at = [&](int x, int y) {
                return pixels + ((offscreen ? 239 - y : y) * 320 + x) * 4;
            };
            std::uint64_t passed = 0;
            if (samples.valid())
            {
                CHECK(driver->queryResult(samples, &passed, true));
                CHECK(passed == (rows ? 320u * 240u : 16u * 16u));
            }
            bool right = true;
            if (rows)
            {
                const bool fromTop = !offscreen && caps.windowFragCoordFromTop;
                for (int y = 0; y < 240; ++y)
                    right = right &&
                            (at(5, y)[0] == 255) == ((fromTop ? y : 239 - y) < 8);
            }
            else
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x)
                    {
                        const unsigned char* pixel = at(152 + x, 112 + y);
                        const int s = (x * 2 + 1) * 255 / 32;
                        const int t = (y * 2 + 1) * 255 / 32;
                        right = right && abs(pixel[0] - s) <= 2 && abs(pixel[1] - t) <= 2 &&
                                abs(pixel[2] - (255 - t)) <= 2;
                    }
            CHECK(right);
            if (!right)
                printf("%s in the %s: wrong picture\n", rows ? "gl_FragCoord" : "gl_PointCoord",
                        offscreen ? "texture" : "window");
            driver->destroy(pipeline);
        }
    if (samples.valid()) driver->destroy(samples);
    driver->destroy(color);
    driver->destroy(rowsFragment);
    driver->destroy(rowsVertex);
    driver->destroy(pointFragment);
    driver->destroy(pointVertex);
}

void checkDepthTextures(Driver* driver, PlatformWindow* window)
{
    if (driver->caps().maxSamples >= 4)
    {
        checkDepthResolve(driver, window, TextureFormat::Depth32F);
        checkDepthResolve(driver, window, TextureFormat::Depth24Stencil8);
    }
    checkDepthCopy(driver, window);
    checkDepthOnly(driver, window);
    checkUnreadVaryings(driver, window);
    checkPoints(driver, window);
}

void checkSameImageCopy(Driver* driver)
{
    if (!driver->caps().textureViews) return;
    const TextureFormat formats[2] = { TextureFormat::RGBA8, TextureFormat::RGBA8Srgb };
    TextureDesc desc;
    desc.width = 4;
    desc.height = 4;
    desc.mipLevels = 2;
    desc.usage = kTextureSampled;
    desc.viewFormats = formats;
    desc.viewFormatCount = 2;
    const TextureHandle texture = driver->createTexture(desc);
    const TextureHandle alias = driver->createTextureView(texture, TextureFormat::RGBA8);
    CHECK(texture.valid() && alias.valid());
    TextureCopy copy;
    copy.source = texture;
    copy.destination = alias;
    copy.width = 2;
    copy.height = 2;
    copy.destinationX = 2;
    messages = 0;
    driver->copyTexture(copy);
    CHECK(messages == 1);
    copy.destinationMip = 1;
    copy.width = 1;
    copy.height = 1;
    copy.destinationX = 0;
    driver->copyTexture(copy);
    CHECK(messages == 1);
    messages = 0;
    driver->destroy(alias);
    driver->destroy(texture);
}

TextureHandle makeColor(Driver* driver, std::uint32_t rgba, std::uint32_t layers = 1)
{
    std::uint32_t texels[2] = { 0, rgba };
    TextureDesc desc;
    desc.type = layers > 1 ? TextureType::Texture2DArray : TextureType::Texture2D;
    desc.width = 1;
    desc.height = 1;
    desc.depth = layers;
    desc.data = layers > 1 ? texels : texels + 1;
    return driver->createTexture(desc);
}

void drawBindless(Driver* driver, PlatformWindow* window, PipelineHandle pipeline,
        BufferHandle quad, BufferHandle quadIndices, const std::uint32_t (&indices)[4])
{
    const float left = 0.0f;
    const float right = 1.0f;
    const std::uint32_t twoTextures[4] = { indices[0], indices[1], 0, indices[3] };
    pump(window);
    driver->beginFrame();
    driver->beginRenderPass(RenderPassDesc());
    driver->bindPipeline(pipeline);
    driver->bindVertexBuffer(0, quad, 0);
    driver->bindIndexBuffer(quadIndices);
    driver->setPushConstants(0, &left, sizeof(left));
    driver->setPushConstants(4, twoTextures, sizeof(twoTextures));
    driver->drawIndexed(6, 0);
    driver->setPushConstants(0, &right, sizeof(right));
    driver->setPushConstants(4, indices, sizeof(indices));
    driver->drawIndexed(6, 0);
    driver->endRenderPass();
}

void checkBindless(Driver* driver, PlatformWindow* window, BufferHandle quad,
        BufferHandle quadIndices)
{
    CHECK(driver->bindlessIndex(TextureHandle()) == 0);
    CHECK(driver->bindlessIndex(SamplerHandle()) == 0);
    messages = 0;
    const ShaderHandle fragment = makeShader(driver, bindless_frag);
    if (!driver->caps().bindless)
    {
        CHECK(!fragment.valid() && messages == 1);
        messages = 0;
        return;
    }
    CHECK(fragment.valid());
    printf("bindless: %u textures, %u samplers\n", driver->caps().maxBindlessTextures,
            driver->caps().maxBindlessSamplers);
    CHECK(driver->caps().maxBindlessTextures >= 2 && driver->caps().maxBindlessSamplers >= 2);
    const ShaderHandle vertex = makeShader(driver, push_vert);
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    desc.vertexBuffers[0].stride = sizeof(float) * 2;
    desc.vertexBufferCount = 1;
    desc.attributeCount = 1;
    desc.attributes[0].format = VertexFormat::Float2;
    const PipelineHandle pipeline = driver->createPipeline(desc);
    CHECK(pipeline.valid());

    const TextureHandle red = makeColor(driver, 0xFF0000FFu);
    const TextureHandle green = makeColor(driver, 0xFF00FF00u);
    const TextureHandle blue = makeColor(driver, 0xFFFF0000u, 2);
    SamplerDesc samplerDesc;
    samplerDesc.minFilter = Filter::Nearest;
    samplerDesc.magFilter = Filter::Nearest;
    const SamplerHandle sampler = driver->createSampler(samplerDesc);
    const std::uint32_t redIndex = driver->bindlessIndex(red);
    std::uint32_t indices[4] = { redIndex, driver->bindlessIndex(green),
        driver->bindlessIndex(blue), driver->bindlessIndex(sampler) };
    CHECK(indices[0] != 0 && indices[1] != 0 && indices[2] != 0 && indices[3] != 0);
    CHECK(indices[0] != indices[1] && indices[1] != indices[2] && indices[0] != indices[2]);

    drawBindless(driver, window, pipeline, quad, quadIndices, indices);
    CHECK(pixelIs(20, 120, 255, 0, 0));
    CHECK(pixelIs(100, 120, 0, 255, 0));
    CHECK(pixelIs(240, 120, 0, 0, 255));
    driver->endFrame();
    driver->present();

    driver->destroy(red);
    const TextureHandle early = makeColor(driver, 0xFFFFFFFFu);
    CHECK(driver->bindlessIndex(early) != redIndex);
    for (int frame = 0; frame < 3; ++frame)
    {
        pump(window);
        driver->beginFrame();
        driver->endFrame();
        driver->present();
    }
    const TextureHandle yellow = makeColor(driver, 0xFF00FFFFu);
    CHECK(driver->bindlessIndex(yellow) == redIndex);
    indices[0] = driver->bindlessIndex(yellow);
    drawBindless(driver, window, pipeline, quad, quadIndices, indices);
    CHECK(pixelIs(20, 120, 255, 255, 0));
    CHECK(pixelIs(100, 120, 0, 255, 0));
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    driver->destroy(pipeline);
    driver->destroy(vertex);
    driver->destroy(fragment);
    driver->destroy(yellow);
    driver->destroy(early);
    driver->destroy(green);
    driver->destroy(blue);
    driver->destroy(sampler);
}

void dispatchAddresses(Driver* driver, std::uint64_t source, std::uint64_t target,
        std::uint32_t add)
{
    const std::uint32_t push[5] = { static_cast<std::uint32_t>(source),
        static_cast<std::uint32_t>(source >> 32), static_cast<std::uint32_t>(target),
        static_cast<std::uint32_t>(target >> 32), add };
    driver->setPushConstants(0, push, sizeof(push));
    driver->dispatch(1, 1, 1);
}

void checkBufferAddresses(Driver* driver, PlatformWindow* window)
{
    CHECK(driver->bufferAddress(BufferHandle()) == 0);
    messages = 0;
    const ShaderHandle shader = makeShader(driver, address_comp);
    if (!driver->caps().bufferAddress)
    {
        CHECK(!shader.valid() && messages == 1);
        messages = 0;
        return;
    }
    CHECK(shader.valid());
    ComputePipelineDesc desc;
    desc.shader = shader;
    const PipelineHandle pipeline = driver->createComputePipeline(desc);
    CHECK(pipeline.valid());

    std::uint32_t values[64];
    for (std::uint32_t i = 0; i < 64; ++i) values[i] = i;
    BufferDesc bufferDesc;
    bufferDesc.usage = BufferUsage::Storage;
    bufferDesc.size = sizeof(values);
    bufferDesc.data = values;
    const BufferHandle first = driver->createBuffer(bufferDesc);
    bufferDesc.data = nullptr;
    const BufferHandle second = driver->createBuffer(bufferDesc);
    const std::uint64_t firstAddress = driver->bufferAddress(first);
    const std::uint64_t secondAddress = driver->bufferAddress(second);
    CHECK(firstAddress != 0 && secondAddress != 0 && firstAddress != secondAddress);

    pump(window);
    driver->beginFrame();
    driver->beginComputePass();
    driver->bindPipeline(pipeline);
    dispatchAddresses(driver, firstAddress, secondAddress, 100);
    dispatchAddresses(driver, secondAddress, firstAddress, 1000);
    dispatchAddresses(driver, firstAddress, secondAddress, 10000);
    driver->endComputePass();
    driver->endFrame();
    driver->present();

    std::uint32_t firstValues[64] = {};
    std::uint32_t secondValues[64] = {};
    CHECK(driver->readBuffer(first, 0, sizeof(firstValues), firstValues));
    CHECK(driver->readBuffer(second, 0, sizeof(secondValues), secondValues));
    bool same = true;
    for (std::uint32_t i = 0; i < 64; ++i)
        same = same && firstValues[i] == i + 1100 && secondValues[i] == i + 11100;
    CHECK(same);
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
    driver->destroy(first);
    driver->destroy(second);
    driver->destroy(pipeline);
    driver->destroy(shader);
}

bool holds(Driver* driver, BufferHandle buffer, const std::uint32_t (&expected)[64])
{
    std::uint32_t values[64] = {};
    if (!driver->readBuffer(buffer, 0, sizeof(values), values)) return false;
    for (std::uint32_t i = 0; i < 64; ++i)
        if (values[i] != expected[i])
        {
            printf("word %u is %u, not %u\n", i, values[i], expected[i]);
            return false;
        }
    return true;
}

void pushAddress(Driver* driver, std::uint64_t address, std::uint32_t add)
{
    const std::uint32_t push[3] = { static_cast<std::uint32_t>(address),
        static_cast<std::uint32_t>(address >> 32), add };
    driver->setPushConstants(0, push, sizeof(push));
}

// What shaders write and read through addresses, around updates of the same buffers.
void checkAddressUpdates(Driver* driver, PlatformWindow* window)
{
    if (!driver->caps().bufferAddress) return;
    messages = 0;
    const ShaderHandle writeShader = makeShader(driver, address_comp);
    const ShaderHandle readShader = makeShader(driver, address_read_comp);
    const ShaderHandle atomicShader = makeShader(driver, address_atomic_comp);
    ComputePipelineDesc pipelineDesc;
    pipelineDesc.shader = writeShader;
    const PipelineHandle writer = driver->createComputePipeline(pipelineDesc);
    pipelineDesc.shader = readShader;
    const PipelineHandle reader = driver->createComputePipeline(pipelineDesc);
    pipelineDesc.shader = atomicShader;
    const PipelineHandle adder = driver->createComputePipeline(pipelineDesc);
    CHECK(writer.valid() && reader.valid() && adder.valid());

    std::uint32_t initial[64];
    for (std::uint32_t i = 0; i < 64; ++i) initial[i] = i;
    BufferDesc desc;
    desc.usage = BufferUsage::Storage;
    desc.size = sizeof(initial);
    desc.data = initial;
    const BufferHandle input = driver->createBuffer(desc);
    const BufferHandle sink = driver->createBuffer(desc);
    BufferHandle results[3];
    for (BufferHandle& result: results) result = driver->createBuffer(desc);
    const std::uint32_t arguments[3] = { 1, 1, 1 };
    BufferDesc argumentDesc;
    argumentDesc.usage = BufferUsage::Indirect;
    argumentDesc.size = sizeof(arguments);
    argumentDesc.data = arguments;
    const BufferHandle indirect =
            driver->caps().indirectDraw ? driver->createBuffer(argumentDesc) : BufferHandle();

    const auto begin = [&]() {
        pump(window);
        driver->beginFrame();
    };
    const auto end = [&]() {
        driver->endFrame();
        driver->present();
    };
    const auto readInto = [&](std::uint64_t address, BufferHandle result) {
        driver->bindPipeline(reader);
        driver->bindStorageBuffer(0, result, 0, sizeof(initial));
        pushAddress(driver, address, 0);
        driver->dispatch(1, 1, 1);
    };

    for (BufferUpdate update: { BufferUpdate::Dynamic, BufferUpdate::Stream })
    {
        desc.update = update;
        std::uint32_t expected[64];
        const auto make = [&]() {
            memcpy(expected, initial, sizeof(expected));
            return driver->createBuffer(desc);
        };
        // A use the driver sees, so that the next update cannot simply go in place.
        const auto touch = [&](BufferHandle buffer) {
            driver->copyBuffer(buffer, 0, sink, 0, sizeof(initial));
        };
        const auto change = [&](BufferHandle buffer, std::uint32_t first, std::uint32_t value) {
            for (std::uint32_t i = first; i < first + 4; ++i) expected[i] = value + i;
            driver->updateBuffer(buffer, first * 4, expected + first, 16);
        };
        const auto map = [&](BufferHandle buffer, std::uint32_t first, std::uint32_t value) {
            for (std::uint32_t i = first; i < first + 4; ++i) expected[i] = value + i;
            void* mapped = driver->mapBuffer(buffer, first * 4, 16);
            CHECK(mapped != nullptr);
            if (mapped) memcpy(mapped, expected + first, 16);
            driver->unmapBuffer(buffer);
        };
        const auto written = [&](std::uint32_t add) {
            for (std::uint32_t i = 0; i < 64; ++i) expected[i] = i + add;
        };

        // A partial update or mapping keeps what a shader wrote: an address taken just before
        // the dispatch, one taken frames before, one taken after the pipeline was bound, an
        // indirect dispatch, and an atomic in a function.
        for (int how = 0; how < 7; ++how)
        {
            if (how == 4 && !indirect.valid()) continue;
            const BufferHandle target = make();
            std::uint64_t address = how == 3 ? 0 : driver->bufferAddress(target);
            for (int frame = 0; how == 2 && frame < 4; ++frame)
            {
                begin();
                end();
            }
            begin();
            driver->beginComputePass();
            driver->bindPipeline(how == 5 ? adder : writer);
            if (how == 3) address = driver->bufferAddress(target);
            if (how == 5)
            {
                pushAddress(driver, address, 100);
                driver->dispatch(1, 1, 1);
            }
            else if (how == 4)
            {
                const std::uint64_t source = driver->bufferAddress(input);
                const std::uint32_t push[5] = { static_cast<std::uint32_t>(source),
                    static_cast<std::uint32_t>(source >> 32), static_cast<std::uint32_t>(address),
                    static_cast<std::uint32_t>(address >> 32), 100 };
                driver->setPushConstants(0, push, sizeof(push));
                driver->dispatchIndirect(indirect, 0);
            }
            else
                dispatchAddresses(driver, driver->bufferAddress(input), address, 100);
            driver->endComputePass();
            written(100);
            touch(target);
            if (how == 1) map(target, 8, 2000);
            else if (how == 6)
            {
                const ReadbackHandle readback =
                        driver->requestBufferReadback(target, 0, sizeof(initial));
                end();
                std::uint32_t late[64] = {};
                const double start = nowSeconds();
                bool ready = false;
                while (!(ready = driver->readbackResult(readback, late)) &&
                        nowSeconds() - start < 10.0)
                {
                    begin();
                    end();
                }
                CHECK(ready && memcmp(late, expected, sizeof(late)) == 0);
                driver->destroy(readback);
                begin();
                change(target, 8, 2000);
            }
            else
                change(target, 8, 2000);
            end();
            CHECK(holds(driver, target, expected));
            driver->destroy(target);
        }

        // Mapped before the dispatch that writes, unmapped after it.
        {
            const BufferHandle target = make();
            const std::uint64_t address = driver->bufferAddress(target);
            begin();
            touch(target);
            void* mapped = driver->mapBuffer(target, 32, 16);
            CHECK(mapped != nullptr);
            driver->beginComputePass();
            driver->bindPipeline(writer);
            dispatchAddresses(driver, driver->bufferAddress(input), address, 100);
            driver->endComputePass();
            written(100);
            for (std::uint32_t i = 8; i < 12; ++i) expected[i] = 3000 + i;
            if (mapped) memcpy(mapped, expected + 8, 16);
            driver->unmapBuffer(target);
            end();
            CHECK(holds(driver, target, expected));
            driver->destroy(target);
        }

        // A dispatch recorded on a command list.
        {
            const BufferHandle target = make();
            begin();
            const CommandListHandle list = driver->createCommandList();
            CHECK(list.valid());
            driver->setCommandList(list);
            driver->beginComputePass();
            driver->bindPipeline(writer);
            dispatchAddresses(driver, driver->bufferAddress(input), driver->bufferAddress(target),
                    100);
            driver->endComputePass();
            driver->setCommandList(CommandListHandle());
            written(100);
            touch(target);
            change(target, 8, 2000);
            end();
            CHECK(holds(driver, target, expected));
            driver->destroy(target);
        }

        // A shader that only reads: each dispatch sees the contents of when it was recorded,
        // and the buffer still moves to another address when updated or mapped.
        {
            const BufferHandle source = make();
            std::uint64_t address = driver->bufferAddress(source);
            // The same address for several frames.
            for (int frame = 0; frame < 5; ++frame)
            {
                begin();
                driver->beginComputePass();
                readInto(address, results[0]);
                driver->endComputePass();
                end();
                CHECK(holds(driver, results[0], expected));
            }
            for (std::uint32_t frame = 0; frame < 8; ++frame)
            {
                std::uint32_t seen[3][64];
                begin();
                driver->beginComputePass();
                for (std::uint32_t part = 0; part < 3; ++part)
                {
                    if (part)
                    {
                        if (part == 1) change(source, frame * 4, 1000 * frame + 100);
                        else
                            map(source, 60 - frame * 4, 1000 * frame + 500);
                        const std::uint64_t next = driver->bufferAddress(source);
                        CHECK(next != address);
                        address = next;
                    }
                    readInto(address, results[part]);
                    memcpy(seen[part], expected, sizeof(expected));
                }
                driver->endComputePass();
                end();
                for (std::uint32_t part = 0; part < 3; ++part)
                    CHECK(holds(driver, results[part], seen[part]));
            }
            CHECK(holds(driver, source, expected));
            driver->destroy(source);
        }

        // Destroyed while the recorded dispatch still has to read it.
        {
            const BufferHandle source = make();
            begin();
            driver->beginComputePass();
            readInto(driver->bufferAddress(source), results[0]);
            driver->endComputePass();
            driver->destroy(source);
            const BufferHandle reused = driver->createBuffer(desc);
            const std::uint32_t zeros[64] = {};
            driver->updateBuffer(reused, 0, zeros, sizeof(zeros));
            end();
            CHECK(holds(driver, results[0], expected));
            driver->destroy(reused);
        }
    }

    // A fragment shader writes, the update comes after the pass.
    if (driver->caps().storageWritesInGraphics)
    {
        const ShaderHandle vertex = makeShader(driver, no_buffer_vert);
        const ShaderHandle fragment = makeShader(driver, address_write_frag);
        PipelineDesc draw;
        draw.vertexShader = vertex;
        draw.fragmentShader = fragment;
        draw.depthTest = false;
        const PipelineHandle pipeline = driver->createPipeline(draw);
        CHECK(pipeline.valid());
        for (BufferUpdate update: { BufferUpdate::Dynamic, BufferUpdate::Stream })
        {
            desc.update = update;
            const BufferHandle target = driver->createBuffer(desc);
            const std::uint64_t address = driver->bufferAddress(target);
            std::uint32_t expected[64];
            for (std::uint32_t i = 0; i < 64; ++i) expected[i] = i + 300;
            begin();
            driver->beginRenderPass(RenderPassDesc());
            driver->bindPipeline(pipeline);
            pushAddress(driver, address, 300);
            driver->draw(3, 0);
            driver->endRenderPass();
            driver->copyBuffer(target, 0, sink, 0, sizeof(initial));
            for (std::uint32_t i = 8; i < 12; ++i) expected[i] = 4000 + i;
            driver->updateBuffer(target, 32, expected + 8, 16);
            end();
            CHECK(holds(driver, target, expected));
            driver->destroy(target);
        }
        driver->destroy(pipeline);
        driver->destroy(vertex);
        driver->destroy(fragment);
    }

    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
    driver->destroy(input);
    driver->destroy(sink);
    for (BufferHandle result: results) driver->destroy(result);
    if (indirect.valid()) driver->destroy(indirect);
    driver->destroy(writer);
    driver->destroy(reader);
    driver->destroy(adder);
    driver->destroy(writeShader);
    driver->destroy(readShader);
    driver->destroy(atomicShader);
}

// A partial update after a pass keeps what any stage of its pipeline wrote through an address.
void checkAddressStages(Driver* driver, PlatformWindow* window)
{
    const Caps& caps = driver->caps();
    if (!caps.bufferAddress || !caps.storageWritesInGraphics || !caps.storageWritesInVertexStages)
        return;
    messages = 0;
    const ShaderHandle plain = makeShader(driver, no_buffer_vert);
    const ShaderHandle red = makeShader(driver, red_frag);
    ShaderHandle shaders[7];
    PipelineHandle pipelines[7];
    PipelineDesc base;
    base.vertexShader = plain;
    base.fragmentShader = red;
    base.depthTest = false;

    PipelineDesc desc = base;
    shaders[0] = makeShader(driver, address_write_vert);
    desc.vertexShader = shaders[0];
    pipelines[0] = driver->createPipeline(desc);
    const PipelineHandle deferred = driver->createPipelineDeferred(desc);
    const double compiling = nowSeconds();
    PipelineStatus status = driver->pipelineStatus(deferred);
    while (status == PipelineStatus::Pending && nowSeconds() - compiling < 10.0)
    {
        ct::Thread::yield();
        status = driver->pipelineStatus(deferred);
    }
    CHECK(status == PipelineStatus::Ready);
    if (caps.geometryShaders)
    {
        shaders[1] = makeShader(driver, address_write_geom);
        desc = base;
        desc.geometryShader = shaders[1];
        pipelines[1] = driver->createPipeline(desc);
    }
    ShaderHandle quietControl;
    ShaderHandle quietEvaluation;
    if (caps.tessellation)
    {
        quietControl = makeShader(driver, address_patch_tesc);
        quietEvaluation = makeShader(driver, notch_tese);
        shaders[2] = makeShader(driver, address_write_tesc);
        shaders[3] = makeShader(driver, address_write_tese);
        desc = base;
        desc.topology = Topology::Patches;
        desc.patchControlPoints = 3;
        desc.tessControlShader = shaders[2];
        desc.tessEvalShader = quietEvaluation;
        pipelines[2] = driver->createPipeline(desc);
        desc.tessControlShader = quietControl;
        desc.tessEvalShader = shaders[3];
        pipelines[3] = driver->createPipeline(desc);
    }
    ShaderHandle halves;
    if (caps.meshShaders)
    {
        shaders[4] = makeShader(driver, address_write_mesh);
        shaders[5] = makeShader(driver, address_write_task);
        halves = makeShader(driver, halves_mesh);
        desc = PipelineDesc();
        desc.fragmentShader = red;
        desc.depthTest = false;
        desc.meshShader = shaders[4];
        pipelines[4] = driver->createPipeline(desc);
        desc.meshShader = halves;
        desc.taskShader = shaders[5];
        pipelines[5] = driver->createPipeline(desc);
    }

    const DrawIndirectCommand three = { 3, 1, 0, 0 };
    BufferDesc argumentsDesc;
    argumentsDesc.usage = BufferUsage::Indirect;
    argumentsDesc.size = sizeof(three);
    argumentsDesc.data = &three;
    const BufferHandle arguments =
            caps.indirectDraw ? driver->createBuffer(argumentsDesc) : BufferHandle();
    BufferDesc targetDesc;
    targetDesc.usage = BufferUsage::Storage;
    targetDesc.size = 64 * sizeof(std::uint32_t);
    const BufferHandle sink = driver->createBuffer(targetDesc);

    // 0 to 5 are the stages, 6 a deferred pipeline and 7 an indirect draw.
    for (int how = 0; how < 8; ++how)
    {
        const PipelineHandle pipeline = how == 6 ? deferred : pipelines[how == 7 ? 0 : how];
        if ((how == 7 && !arguments.valid()) || (how == 1 && !caps.geometryShaders) ||
                ((how == 2 || how == 3) && !caps.tessellation) ||
                ((how == 4 || how == 5) && !caps.meshShaders))
            continue;
        CHECK(pipeline.valid());
        for (BufferUpdate update: { BufferUpdate::Dynamic, BufferUpdate::Stream })
        {
            targetDesc.update = update;
            const BufferHandle target = driver->createBuffer(targetDesc);
            const std::uint32_t add = 500 + how * 100;
            std::uint32_t expected[64];
            for (std::uint32_t i = 0; i < 64; ++i) expected[i] = i + add;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(RenderPassDesc());
            driver->bindPipeline(pipeline);
            pushAddress(driver, driver->bufferAddress(target), add);
            if (how == 4 || how == 5) driver->drawMesh(1, 1, 1);
            else if (how == 7)
                driver->drawIndirect(arguments, 0, 1);
            else
                driver->draw(3, 0);
            driver->endRenderPass();
            driver->copyBuffer(target, 0, sink, 0, sizeof(expected));
            for (std::uint32_t i = 8; i < 12; ++i) expected[i] = 9000 + i;
            driver->updateBuffer(target, 32, expected + 8, 16);
            driver->endFrame();
            driver->present();
            const bool kept = holds(driver, target, expected);
            if (!kept) printf("address writer %d\n", how);
            CHECK(kept);
            driver->destroy(target);
        }
    }

    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
    for (PipelineHandle pipeline: pipelines)
        if (pipeline.valid()) driver->destroy(pipeline);
    driver->destroy(deferred);
    for (ShaderHandle shader: shaders)
        if (shader.valid()) driver->destroy(shader);
    if (quietControl.valid()) driver->destroy(quietControl);
    if (quietEvaluation.valid()) driver->destroy(quietEvaluation);
    if (halves.valid()) driver->destroy(halves);
    driver->destroy(plain);
    driver->destroy(red);
    driver->destroy(sink);
    if (arguments.valid()) driver->destroy(arguments);
}

// The struct copy of address_copy.comp, which glslang writes as a load, the access chain of
// the target and a store, turned into an OpCopyMemory.
ct::Vector<std::uint32_t> withCopyMemory(const ShaderBlob& blob)
{
    const std::uint32_t count = blob.spirvSize / 4;
    ct::Vector<std::uint32_t> words;
    for (std::uint32_t i = 0; i < 5; ++i) words.push_back(blob.spirv[i]);
    bool replaced = false;
    for (std::uint32_t i = 5; i < count;)
    {
        const std::uint32_t* load = blob.spirv + i;
        std::uint32_t length = load[0] >> 16;
        // OpLoad with Aligned, then OpAccessChain, then OpStore of what was loaded.
        if (load[0] == ((6u << 16) | 61u) && i + 6 < count)
        {
            const std::uint32_t* chain = load + 6;
            const std::uint32_t* store = chain + (chain[0] >> 16);
            if ((chain[0] & 0xFFFFu) == 65u && (store[0] & 0xFFFFu) == 62u && store[2] == load[2])
            {
                for (std::uint32_t w = 0; w < (chain[0] >> 16); ++w) words.push_back(chain[w]);
                words.push_back((5u << 16) | 63u);
                words.push_back(store[1]);
                words.push_back(load[3]);
                words.push_back(load[4]);
                words.push_back(load[5]);
                i += 6 + (chain[0] >> 16) + (store[0] >> 16);
                replaced = true;
                continue;
            }
        }
        for (std::uint32_t w = 0; w < length; ++w) words.push_back(load[w]);
        i += length;
    }
    if (!replaced) words.clear();
    return words;
}

// Writes the analysis of the SPIR-V has to find: through a pointer read from another buffer,
// a whole struct, OpCopyMemory, and a function called by a function.
void checkAddressForms(Driver* driver, PlatformWindow* window)
{
    if (!driver->caps().bufferAddress) return;
    messages = 0;
    const ShaderHandle table = makeShader(driver, address_table_comp);
    const ShaderHandle tableRead = makeShader(driver, address_table_read_comp);
    const ShaderHandle structCopy = makeShader(driver, address_copy_comp);
    const ShaderHandle deep = makeShader(driver, address_deep_comp);
    const ct::Vector<std::uint32_t> copyWords = withCopyMemory(address_copy_comp);
    CHECK(!copyWords.empty());
    ShaderDesc copyDesc = shaderDesc(address_copy_comp, driver->caps());
    copyDesc.spirv = copyWords.data();
    copyDesc.spirvSize = static_cast<std::uint32_t>(copyWords.size() * 4);
    const ShaderHandle memoryCopy = driver->createShader(copyDesc);
    const ShaderHandle shaders[5] = { table, tableRead, structCopy, memoryCopy, deep };
    PipelineHandle pipelines[5];
    for (int i = 0; i < 5; ++i)
    {
        ComputePipelineDesc desc;
        desc.shader = shaders[i];
        pipelines[i] = driver->createComputePipeline(desc);
        CHECK(pipelines[i].valid());
    }

    std::uint32_t initial[64];
    for (std::uint32_t i = 0; i < 64; ++i) initial[i] = i;
    std::uint32_t contents[64];
    for (std::uint32_t i = 0; i < 64; ++i) contents[i] = i + 700;
    BufferDesc desc;
    desc.usage = BufferUsage::Storage;
    desc.size = sizeof(initial);
    desc.data = contents;
    const BufferHandle input = driver->createBuffer(desc);
    desc.data = initial;
    const BufferHandle sink = driver->createBuffer(desc);
    const BufferHandle result = driver->createBuffer(desc);

    for (BufferUpdate update: { BufferUpdate::Dynamic, BufferUpdate::Stream })
    {
        desc.update = update;
        // 0 a table, 2 a struct copy, 3 a copy of memory, 4 nested calls; 1 only reads
        // through the table.
        for (int how = 0; how < 5; ++how)
        {
            const BufferHandle target = driver->createBuffer(desc);
            const std::uint64_t address = driver->bufferAddress(target);
            const std::uint32_t pointer[2] = { static_cast<std::uint32_t>(address),
                static_cast<std::uint32_t>(address >> 32) };
            BufferDesc tableDesc;
            tableDesc.usage = BufferUsage::Storage;
            tableDesc.size = sizeof(pointer);
            tableDesc.data = pointer;
            const BufferHandle pointers = driver->createBuffer(tableDesc);
            std::uint32_t expected[64];
            memcpy(expected, initial, sizeof(expected));
            pump(window);
            driver->beginFrame();
            driver->beginComputePass();
            driver->bindPipeline(pipelines[how]);
            if (how == 0 || how == 1)
            {
                if (how == 1) driver->bindStorageBuffer(0, result, 0, sizeof(initial));
                pushAddress(driver, driver->bufferAddress(pointers), 100);
                driver->dispatch(1, 1, 1);
            }
            else if (how == 4)
            {
                pushAddress(driver, address, 100);
                driver->dispatch(1, 1, 1);
            }
            else
                dispatchAddresses(driver, driver->bufferAddress(input), address, 0);
            driver->endComputePass();
            for (std::uint32_t i = 0; i < 64; ++i)
                if (how != 1) expected[i] = how == 2 || how == 3 ? i + 700 : i + 100;
            driver->copyBuffer(target, 0, sink, 0, sizeof(initial));
            for (std::uint32_t i = 8; i < 12; ++i) expected[i] = 9000 + i;
            driver->updateBuffer(target, 32, expected + 8, 16);
            // Only reading through the table leaves the buffer it points to free to move.
            if (how == 1) CHECK(driver->bufferAddress(target) != address);
            driver->endFrame();
            driver->present();
            const bool kept = holds(driver, target, expected);
            if (!kept) printf("address form %d\n", how);
            CHECK(kept);
            if (how == 1) CHECK(holds(driver, result, initial));
            driver->destroy(pointers);
            driver->destroy(target);
        }
    }

    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
    for (PipelineHandle pipeline: pipelines) driver->destroy(pipeline);
    for (ShaderHandle shader: shaders) driver->destroy(shader);
    driver->destroy(input);
    driver->destroy(sink);
    driver->destroy(result);
}

// Several threads record lists that take the addresses of shared and own buffers and dispatch
// shaders that write and read through them. Updates happen while no thread records.
void checkAddressThreads(Driver* driver, PlatformWindow* window)
{
    if (!driver->caps().bufferAddress || !driver->caps().commandLists) return;
    messages = 0;
    const int kThreads = 4;
    const int kRounds = 8;
    const ShaderHandle writeShader = makeShader(driver, address_comp);
    const ShaderHandle readShader = makeShader(driver, address_read_comp);
    ComputePipelineDesc pipelineDesc;
    pipelineDesc.shader = writeShader;
    const PipelineHandle writer = driver->createComputePipeline(pipelineDesc);
    pipelineDesc.shader = readShader;
    const PipelineHandle reader = driver->createComputePipeline(pipelineDesc);
    CHECK(writer.valid() && reader.valid());

    std::uint32_t initial[64];
    for (std::uint32_t i = 0; i < 64; ++i) initial[i] = i;
    BufferDesc desc;
    desc.usage = BufferUsage::Storage;
    desc.size = sizeof(initial);
    desc.data = initial;
    desc.update = BufferUpdate::Dynamic;
    const BufferHandle shared = driver->createBuffer(desc);
    BufferHandle own[kThreads];
    BufferHandle results[kThreads];
    for (int t = 0; t < kThreads; ++t)
    {
        desc.update = t % 2 ? BufferUpdate::Stream : BufferUpdate::Dynamic;
        own[t] = driver->createBuffer(desc);
        desc.update = BufferUpdate::Static;
        results[t] = driver->createBuffer(desc);
    }
    std::uint32_t values[64];
    memcpy(values, initial, sizeof(values));

    bool fine = true;
    for (std::uint32_t frame = 0; frame < 40; ++frame)
    {
        // A buffer of this frame only, so that its address is new to every thread.
        desc.update = BufferUpdate::Dynamic;
        const BufferHandle fresh = driver->createBuffer(desc);
        const BufferHandle filled = driver->createBuffer(desc);
        const BufferHandle copied = driver->createBuffer(desc);
        pump(window);
        driver->beginFrame();
        const std::uint32_t changed = (frame % 16) * 4;
        for (std::uint32_t i = changed; i < changed + 4; ++i) values[i] = frame * 1000 + i;
        driver->updateBuffer(shared, changed * 4, values + changed, 16);
        CommandListHandle lists[kThreads];
        for (CommandListHandle& list: lists) list = driver->createCommandList();
        ct::Atomic<int> ready;
        const auto record = [&](int t) {
            driver->setCommandList(lists[t]);
            ready.fetch_add(1);
            while (ready.load() < kThreads) ct::Thread::yield();
            // Writes recorded by one thread while others take the addresses.
            if (t == 0) driver->fillBuffer(filled, 0, 16, 7);
            if (t == 1) driver->copyBuffer(shared, 0, copied, 0, 16);
            driver->beginComputePass();
            for (int round = 0; round < kRounds; ++round)
            {
                driver->bufferAddress(fresh);
                driver->bufferAddress(filled);
                driver->bufferAddress(copied);
                driver->bufferAddress(results[(t + 1) % kThreads]);
                driver->bindPipeline(reader);
                driver->bindStorageBuffer(0, results[t], 0, sizeof(initial));
                pushAddress(driver, driver->bufferAddress(shared), 0);
                driver->dispatch(1, 1, 1);
                // The last thread only reads.
                if (t == kThreads - 1) continue;
                driver->bindPipeline(writer);
                dispatchAddresses(driver, driver->bufferAddress(shared),
                        driver->bufferAddress(own[t]), frame * 100 + t + round);
            }
            driver->endComputePass();
            driver->setCommandList(CommandListHandle());
        };
        {
            ct::Thread one([&]() { record(0); });
            ct::Thread two([&]() { record(1); });
            ct::Thread three([&]() { record(2); });
            ct::Thread four([&]() { record(3); });
            // A list may be created while the workers record into theirs.
            while (ready.load() < kThreads) ct::Thread::yield();
            CHECK(driver->createCommandList().valid());
            for (int round = 0; round < kRounds; ++round)
            {
                driver->bufferAddress(shared);
                driver->bufferAddress(fresh);
            }
            one.join();
            two.join();
            three.join();
            four.join();
        }
        for (CommandListHandle list: lists) driver->waitCommandList(list);
        std::uint32_t expected[kThreads][64];
        for (int t = 0; t < kThreads; ++t)
        {
            for (std::uint32_t i = 0; i < 64; ++i)
                expected[t][i] = t == kThreads - 1 ? i : values[i] + frame * 100 + t + kRounds - 1;
            const std::uint32_t part = ((frame + t) % 16) * 4;
            for (std::uint32_t i = part; i < part + 4; ++i) expected[t][i] = 90000 + frame + i;
            if (t == kThreads - 1)
            {
                // Nothing but updates writes this one.
                driver->updateBuffer(own[t], 0, expected[t], sizeof(initial));
            }
            else
                driver->updateBuffer(own[t], part * 4, expected[t] + part, 16);
        }
        driver->endFrame();
        driver->present();
        for (int t = 0; t < kThreads; ++t)
        {
            fine = holds(driver, own[t], expected[t]) && fine;
            fine = holds(driver, results[t], values) && fine;
        }
        driver->destroy(fresh);
        driver->destroy(filled);
        driver->destroy(copied);
        if (!fine) break;
    }
    CHECK(fine);
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    driver->destroy(shared);
    for (int t = 0; t < kThreads; ++t)
    {
        driver->destroy(own[t]);
        driver->destroy(results[t]);
    }
    driver->destroy(writer);
    driver->destroy(reader);
    driver->destroy(writeShader);
    driver->destroy(readShader);
}

void checkMemoryUsage(Driver* driver)
{
    messages = 0;
    const MemoryUsage before = driver->memoryUsage();
    const std::uint32_t size = 64u * 1024u * 1024u;
    BufferDesc desc;
    desc.usage = BufferUsage::Vertex;
    desc.size = size;
    const BufferHandle buffer = driver->createBuffer(desc);
    CHECK(buffer.valid());
    const MemoryUsage during = driver->memoryUsage();
    driver->destroy(buffer);
    const MemoryUsage after = driver->memoryUsage();
    printf("memory: budget %llu MB, used %llu MB, %llu MB with a 64 MB buffer, system budget %d\n",
            static_cast<unsigned long long>(during.budget >> 20),
            static_cast<unsigned long long>(before.usage >> 20),
            static_cast<unsigned long long>(during.usage >> 20), driver->caps().memoryBudget);
    // The system's figure is an estimate (lavapipe counts pages touched), so only our own bytes
    // are certain.
    CHECK(during.usage >= size);
    if (driver->type() != DriverType::Vulkan) CHECK(during.usage == before.usage + size);
    CHECK(driver->type() != DriverType::Vulkan || during.budget > during.usage);
    if (driver->type() != DriverType::Vulkan) CHECK(after.usage == before.usage);
    CHECK(messages == 0);
}

bool clearAndRead(Driver* driver, PlatformWindow* window, TextureHandle texture, float red,
        float green, float blue)
{
    pump(window);
    driver->beginFrame();
    RenderPassDesc pass;
    pass.colors[0].texture = texture;
    pass.colorCount = 1;
    pass.clearColor[0] = red;
    pass.clearColor[1] = green;
    pass.clearColor[2] = blue;
    driver->beginRenderPass(pass);
    driver->endRenderPass();
    driver->endFrame();
    driver->present();
    RenderTarget target;
    target.texture = texture;
    Rect rect;
    rect.x = 7;
    rect.y = 9;
    rect.width = 1;
    rect.height = 1;
    unsigned char texel[4] = {};
    return driver->readPixels(target, rect, texel) && texel[0] == red * 255 &&
           texel[1] == green * 255 && texel[2] == blue * 255;
}

// Many small writes, overlapping ones and copies between them arrive in order.
void checkSmallWrites(Driver* driver)
{
    messages = 0;
    const std::uint32_t kCount = 64;
    const BufferUpdate kUpdates[] = { BufferUpdate::Static, BufferUpdate::Dynamic,
        BufferUpdate::Stream };
    for (BufferUpdate update: kUpdates)
    {
        BufferDesc desc;
        desc.usage = BufferUsage::Uniform;
        desc.size = kCount * 4;
        desc.update = update;
        const BufferHandle first = driver->createBuffer(desc);
        const BufferHandle second = driver->createBuffer(desc);
        std::uint32_t expected[kCount] = {};
        std::uint32_t read[kCount] = {};
        for (std::uint32_t frame = 0; frame < 5; ++frame)
        {
            driver->beginFrame();
            // Less each frame: what is not written again stays.
            for (std::uint32_t i = 0; i < kCount - frame * 8; ++i)
            {
                expected[i] = frame * 1000 + i;
                driver->updateBuffer(first, i * 4, &expected[i], 4);
                if (i % 8 == 0) driver->updateBuffer(second, i * 4, &expected[i], 4);
            }
            const std::uint32_t late = 77 + frame;
            driver->updateBuffer(first, 12, &late, 4);
            driver->copyBuffer(first, 0, second, 0, kCount * 4);
            driver->updateBuffer(first, 12, &expected[3], 4);
            driver->endFrame();
            driver->present();
            CHECK(driver->readBuffer(first, 0, sizeof(read), read));
            CHECK(memcmp(read, expected, sizeof(read)) == 0);
            CHECK(driver->readBuffer(second, 0, sizeof(read), read));
            CHECK(read[3] == late && read[2] == expected[2]);
            CHECK(read[kCount - 1] == expected[kCount - 1]);
        }
        driver->updateBuffer(first, 0, expected, 4);
        driver->destroy(first);
        driver->destroy(second);
    }
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
}

// What the GPU reads from a buffer: a copy of it, read back.
bool gpuHolds(Driver* driver, BufferHandle buffer, BufferUsage usage,
        const std::uint32_t* expected, std::uint32_t count)
{
    BufferDesc desc;
    desc.usage = usage;
    desc.size = count * 4;
    const BufferHandle copy = driver->createBuffer(desc);
    driver->copyBuffer(buffer, 0, copy, 0, desc.size);
    std::uint32_t read[64] = {};
    const bool done = driver->readBuffer(copy, 0, desc.size, read);
    driver->destroy(copy);
    return done && memcmp(read, expected, desc.size) == 0;
}

// Updates that follow a GPU copy, a fill or a read back of the same buffer arrive.
void checkWritesAfterCopies(Driver* driver)
{
    messages = 0;
    const std::uint32_t kCount = 64;
    const BufferUsage kUsages[] = { BufferUsage::Vertex, BufferUsage::Index, BufferUsage::Uniform,
        BufferUsage::Storage };
    const BufferUpdate kUpdates[] = { BufferUpdate::Static, BufferUpdate::Dynamic,
        BufferUpdate::Stream };
    for (BufferUsage usage: kUsages)
    {
        if (usage == BufferUsage::Storage && !driver->caps().compute) continue;
        for (BufferUpdate update: kUpdates)
        {
            std::uint32_t expected[kCount] = {};
            std::uint32_t copied[kCount];
            for (std::uint32_t i = 0; i < kCount; ++i) copied[i] = 100 + i;
            BufferDesc desc;
            desc.usage = usage;
            desc.size = kCount * 4;
            desc.data = copied;
            const BufferHandle source = driver->createBuffer(desc);
            desc.data = nullptr;
            desc.update = update;
            const BufferHandle buffer = driver->createBuffer(desc);
            const auto write = [&](std::uint32_t first, std::uint32_t count, std::uint32_t value) {
                for (std::uint32_t i = first; i < first + count; ++i) expected[i] = value + i;
                driver->updateBuffer(buffer, first * 4, expected + first, count * 4);
            };
            for (int round = 0; round < 3; ++round)
            {
                driver->beginFrame();
                driver->copyBuffer(source, 0, buffer, 0, desc.size);
                memcpy(expected, copied, sizeof(expected));
                write(2, 2, 1000);
                CHECK(gpuHolds(driver, buffer, usage, expected, kCount));
                write(4, 2, 2000);
                write(3, 2, 3000);
                CHECK(gpuHolds(driver, buffer, usage, expected, kCount));
                write(0, kCount, 4000);
                CHECK(gpuHolds(driver, buffer, usage, expected, kCount));
                driver->fillBuffer(buffer, 0, 64, 7);
                for (std::uint32_t i = 0; i < 16; ++i) expected[i] = 7;
                write(1, 2, 5000);
                CHECK(gpuHolds(driver, buffer, usage, expected, kCount));
                std::uint32_t read[kCount] = {};
                CHECK(driver->readBuffer(buffer, 0, desc.size, read));
                CHECK(driver->readBuffer(source, 0, desc.size, read));
                write(8, 4, 6000);
                CHECK(gpuHolds(driver, buffer, usage, expected, kCount));
                driver->endFrame();
                driver->present();
            }
            // A read back asked for right after a write holds it.
            driver->beginFrame();
            driver->copyBuffer(source, 0, buffer, 0, desc.size);
            memcpy(expected, copied, sizeof(expected));
            write(6, 2, 7000);
            const ReadbackHandle readback = driver->requestBufferReadback(buffer, 0, desc.size);
            CHECK(readback.valid());
            driver->endFrame();
            driver->present();
            std::uint32_t late[kCount] = {};
            const std::uint64_t start = ct::Thread::monotonic_ms();
            bool ready = false;
            while (!(ready = driver->readbackResult(readback, late)) &&
                    ct::Thread::monotonic_ms() - start < 10000)
                ct::Thread::yield();
            CHECK(ready && memcmp(late, expected, sizeof(late)) == 0);
            driver->destroy(readback);
            driver->destroy(buffer);
            driver->destroy(source);
        }
        // A new version of a Stream buffer takes the rest of the old one with a copy, and
        // later writes of the frame go over it.
        BufferDesc streamDesc;
        streamDesc.usage = usage;
        streamDesc.size = kCount * 4;
        streamDesc.update = BufferUpdate::Stream;
        if (usage == BufferUsage::Storage) continue;
        const BufferHandle stream = driver->createBuffer(streamDesc);
        std::uint32_t expected[kCount] = {};
        for (std::uint32_t frame = 0; frame < 8; ++frame)
        {
            driver->beginFrame();
            const std::uint32_t parts = frame ? 3 : 1;
            for (std::uint32_t part = 0; part < parts; ++part)
            {
                const std::uint32_t count = frame ? 4 : kCount;
                const std::uint32_t first = part * 4;
                for (std::uint32_t i = first; i < first + count; ++i)
                    expected[i] = frame * 1000 + i;
                // Every other frame the first write, the one that rotates, is a mapping.
                if (part == 0 && frame % 2 == 1)
                {
                    void* mapped = driver->mapBuffer(stream, 0, count * 4);
                    CHECK(mapped != nullptr);
                    if (mapped) memcpy(mapped, expected, count * 4);
                    driver->unmapBuffer(stream);
                }
                else
                    driver->updateBuffer(stream, first * 4, expected + first, count * 4);
            }
            CHECK(gpuHolds(driver, stream, usage, expected, kCount));
            driver->endFrame();
            driver->present();
        }
        driver->destroy(stream);
    }
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
}

// What replaceBuffer leaves in a buffer, and what it refuses afterwards.
void checkReplaceContents(Driver* driver)
{
    messages = 0;
    const std::uint32_t kCount = 64;
    // Direct3D 12 takes replaceBuffer as an update and refuses nothing afterwards.
    const bool refuses = driver->type() != DriverType::D3D12;
    const BufferUsage kUsages[] = { BufferUsage::Vertex, BufferUsage::Index, BufferUsage::Uniform,
        BufferUsage::Storage };
    const BufferUpdate kUpdates[] = { BufferUpdate::Static, BufferUpdate::Dynamic,
        BufferUpdate::Stream };
    const std::uint32_t kSizes[] = { 64, 8, 40, 64, 4, 16, 64, 1, 33, 64 };
    std::uint32_t values[kCount];
    const auto fill = [&](std::uint32_t base) {
        for (std::uint32_t i = 0; i < kCount; ++i) values[i] = base + i;
    };
    const auto refused = [&]() {
        CHECK(messages == 1 && strstr(lastMessage, "replaceBuffer") != nullptr);
        messages = 0;
    };
    for (BufferUsage usage: kUsages)
    {
        if (usage == BufferUsage::Storage && !driver->caps().compute) continue;
        for (BufferUpdate update: kUpdates)
        {
            BufferDesc desc;
            desc.usage = usage;
            desc.size = kCount * 4;
            desc.update = update;
            // With and without initial data.
            fill(100);
            const BufferHandle empty = driver->createBuffer(desc);
            desc.data = values;
            const BufferHandle buffer = driver->createBuffer(desc);
            desc.data = nullptr;
            desc.update = BufferUpdate::Static;
            const BufferHandle before = driver->createBuffer(desc);

            // On Vulkan a part written to a buffer never written keeps zeros around it.
            std::uint32_t expected[kCount] = {};
            expected[9] = 7;
            driver->beginFrame();
            driver->updateBuffer(empty, 36, &expected[9], 4);
            if (driver->type() == DriverType::Vulkan && update != BufferUpdate::Static)
                CHECK(gpuHolds(driver, empty, usage, expected, kCount));

            // Sizes that shrink and grow, twice in each frame with a use between.
            std::uint32_t round = 0;
            for (const std::uint32_t size: kSizes)
            {
                const BufferHandle target = round % 2 ? buffer : empty;
                std::uint32_t first[kCount];
                fill(1000 * ++round);
                memcpy(first, values, sizeof(first));
                driver->replaceBuffer(target, values, size * 4);
                driver->copyBuffer(target, 0, before, 0, size * 4);
                fill(1000 * round + 500);
                driver->replaceBuffer(target, values, size * 4);
                CHECK(gpuHolds(driver, target, usage, values, size));
                std::uint32_t read[kCount] = {};
                CHECK(driver->readBuffer(before, 0, size * 4, read));
                CHECK(memcmp(read, first, size * 4) == 0);
                driver->endFrame();
                driver->present();
                driver->beginFrame();
            }

            fill(20000);
            driver->replaceBuffer(buffer, values, 128);
            if (refuses)
            {
                messages = 0;
                const std::uint32_t late = 5;
                driver->updateBuffer(buffer, 0, &late, 4);
                refused();
                driver->updateBuffer(buffer, 4, values, desc.size - 4);
                refused();
                CHECK(driver->mapBuffer(buffer, 0, 128) == nullptr);
                refused();
                CHECK(driver->mapBuffer(buffer, 4, desc.size - 4) == nullptr);
                refused();
                CHECK(gpuHolds(driver, buffer, usage, values, 32));
            }

            // A whole update ends it, then parts may be written again.
            fill(30000);
            driver->updateBuffer(buffer, 0, values, desc.size);
            values[3] = 9;
            driver->updateBuffer(buffer, 12, &values[3], 4);
            CHECK(gpuHolds(driver, buffer, usage, values, kCount));
            driver->endFrame();
            driver->present();

            // So does a mapping of the whole buffer.
            driver->beginFrame();
            driver->replaceBuffer(buffer, values, 16);
            fill(40000);
            void* mapped = driver->mapBuffer(buffer, 0, desc.size);
            CHECK(mapped != nullptr);
            if (mapped) memcpy(mapped, values, desc.size);
            driver->unmapBuffer(buffer);
            values[5] = 11;
            driver->updateBuffer(buffer, 20, &values[5], 4);
            // NVIDIA's OpenGL (580.196) loses a partial update that follows a mapping, whether
            // the buffer was ever replaced or not; storage buffers are written with copies.
            if (driver->type() != DriverType::OpenGL || usage == BufferUsage::Storage)
                CHECK(gpuHolds(driver, buffer, usage, values, kCount));

            // Written by the GPU: before the replace, and between it and the whole update.
            driver->fillBuffer(buffer, 0, 64, 3);
            fill(50000);
            driver->replaceBuffer(buffer, values, 96);
            CHECK(gpuHolds(driver, buffer, usage, values, 24));
            driver->copyBuffer(before, 0, buffer, 0, 16);
            driver->fillBuffer(buffer, 0, 16, 4);
            for (std::uint32_t i = 0; i < 4; ++i) values[i] = 4;
            CHECK(gpuHolds(driver, buffer, usage, values, 24));
            fill(60000);
            driver->replaceBuffer(buffer, values, 96);
            CHECK(gpuHolds(driver, buffer, usage, values, 24));
            if (refuses)
            {
                driver->updateBuffer(buffer, 0, values, 4);
                refused();
            }
            fill(70000);
            driver->updateBuffer(buffer, 0, values, desc.size);
            values[2] = 13;
            driver->updateBuffer(buffer, 8, &values[2], 4);
            CHECK(gpuHolds(driver, buffer, usage, values, kCount));
            // Small writes not sent yet do not land on the new contents.
            driver->updateBuffer(buffer, 0, expected, 16);
            fill(80000);
            driver->replaceBuffer(buffer, values, desc.size);
            CHECK(gpuHolds(driver, buffer, usage, values, kCount));
            driver->replaceBuffer(buffer, values, 0);
            CHECK(messages == 0);

            driver->replaceBuffer(buffer, nullptr, 4);
            driver->replaceBuffer(buffer, values, desc.size + 4);
            driver->replaceBuffer(BufferHandle(), values, 4);
            driver->beginRenderPass(RenderPassDesc());
            driver->replaceBuffer(buffer, values, 4);
            driver->endRenderPass();
            CHECK(messages == 4);
            messages = 0;
            CHECK(gpuHolds(driver, buffer, usage, values, kCount));
            driver->endFrame();
            driver->present();

            driver->destroy(before);
            driver->destroy(buffer);
            driver->destroy(empty);
        }
    }
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
}

// Draws that follow one another in a frame see the contents replaced before each, over enough
// frames for the versions to be used again.
void checkReplaceDraws(Driver* driver, PlatformWindow* window, PipelineHandle flat)
{
    messages = 0;
    const float places[] = { -1.0f, -1.0f, 0.0f, -1.0f, 0.0f, 1.0f, -1.0f, 1.0f, 0.0f, -1.0f, 1.0f,
        -1.0f, 1.0f, 1.0f, 0.0f, 1.0f };
    const std::uint16_t left[] = { 0, 1, 2, 0, 2, 3 };
    const std::uint16_t right[] = { 4, 5, 6, 4, 6, 7 };
    float sides[2][12];
    for (int side = 0; side < 2; ++side)
        for (int i = 0; i < 6; ++i)
            memcpy(&sides[side][i * 2], &places[(side ? right : left)[i] * 2], sizeof(float) * 2);
    const Params green = { { 0.0f, 1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
    const Params red = { { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };

    for (BufferUpdate update: { BufferUpdate::Static, BufferUpdate::Dynamic, BufferUpdate::Stream })
    {
        BufferDesc desc;
        desc.size = sizeof(places);
        desc.data = places;
        const BufferHandle corners = driver->createBuffer(desc);
        desc.data = nullptr;
        desc.update = update;
        desc.size = 256;
        const BufferHandle vertices = driver->createBuffer(desc);
        desc.usage = BufferUsage::Index;
        const BufferHandle indices = driver->createBuffer(desc);
        desc.usage = BufferUsage::Uniform;
        const BufferHandle params = driver->createBuffer(desc);
        for (int frame = 0; frame < 12; ++frame)
        {
            const Params& first = frame % 2 ? red : green;
            const Params& second = frame % 2 ? green : red;
            pump(window);
            driver->beginFrame();
            driver->replaceBuffer(vertices, sides[0], sizeof(sides[0]));
            driver->replaceBuffer(params, &first, sizeof(Params));
            const auto bind = [&](BufferHandle corners) {
                driver->bindPipeline(flat);
                driver->bindUniformBuffer(2, params, 0, sizeof(Params));
                driver->bindVertexBuffer(0, corners, 0);
            };
            driver->beginRenderPass(RenderPassDesc());
            bind(vertices);
            driver->draw(6, 0);
            driver->endRenderPass();
            driver->replaceBuffer(vertices, sides[1], sizeof(sides[1]));
            driver->replaceBuffer(params, &second, sizeof(Params));
            driver->beginRenderPass(keep(RenderPassDesc()));
            bind(vertices);
            driver->draw(6, 0);
            driver->endRenderPass();
            CHECK(pixelIs(80, 120, frame % 2 ? 255 : 0, frame % 2 ? 0 : 255, 0));
            CHECK(pixelIs(240, 120, frame % 2 ? 0 : 255, frame % 2 ? 255 : 0, 0));

            driver->replaceBuffer(indices, left, sizeof(left));
            driver->beginRenderPass(RenderPassDesc());
            bind(corners);
            driver->bindIndexBuffer(indices);
            driver->drawIndexed(6, 0);
            driver->endRenderPass();
            driver->replaceBuffer(indices, right, sizeof(right));
            driver->replaceBuffer(params, &first, sizeof(Params));
            driver->beginRenderPass(keep(RenderPassDesc()));
            bind(corners);
            driver->bindIndexBuffer(indices);
            driver->drawIndexed(6, 0);
            driver->endRenderPass();
            CHECK(pixelIs(80, 120, frame % 2 ? 0 : 255, frame % 2 ? 255 : 0, 0));
            CHECK(pixelIs(240, 120, frame % 2 ? 255 : 0, frame % 2 ? 0 : 255, 0));
            driver->endFrame();
            driver->present();
        }
        driver->destroy(params);
        driver->destroy(indices);
        driver->destroy(vertices);
        driver->destroy(corners);
    }
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
}

// Readbacks destroyed early or late hand their buffers on to later ones: each still holds what
// the source held when it was asked for.
void checkReadbackReuse(Driver* driver)
{
    messages = 0;
    const std::uint32_t kCount = 64;
    BufferDesc desc;
    desc.usage = BufferUsage::Vertex;
    desc.size = kCount * 4;
    const BufferHandle source = driver->createBuffer(desc);
    ReadbackHandle pending[3] = {};
    std::uint32_t asked[3] = {};
    std::uint32_t read = 0;
    for (std::uint32_t frame = 0; frame < 40; ++frame)
    {
        std::uint32_t values[kCount];
        for (std::uint32_t i = 0; i < kCount; ++i) values[i] = frame * 1000 + i;
        driver->beginFrame();
        driver->updateBuffer(source, 0, values, desc.size);
        for (std::uint32_t p = 0; p < 3; ++p)
        {
            std::uint32_t late[kCount] = {};
            if (pending[p].valid() && driver->readbackResult(pending[p], late))
            {
                bool right = true;
                for (std::uint32_t i = 0; i < kCount; ++i)
                    right = right && late[i] == asked[p] * 1000 + i;
                CHECK(right);
                ++read;
                driver->destroy(pending[p]);
                pending[p] = ReadbackHandle();
            }
        }
        // One dropped before the GPU is done with it, so its buffer must wait.
        driver->destroy(driver->requestBufferReadback(source, 0, desc.size));
        for (std::uint32_t p = 0; p < 3; ++p)
        {
            if (pending[p].valid()) continue;
            pending[p] = driver->requestBufferReadback(source, 0, desc.size);
            CHECK(pending[p].valid());
            asked[p] = frame;
            break;
        }
        driver->endFrame();
        driver->present();
        breathe();
    }
    CHECK(read > 8);
    for (const ReadbackHandle readback: pending)
        if (readback.valid()) driver->destroy(readback);
    driver->destroy(source);
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;
}

void checkAliasing(Driver* driver, PlatformWindow* window)
{
    messages = 0;
    TextureDesc desc;
    desc.width = 512;
    desc.height = 512;
    desc.format = TextureFormat::RGBA8;
    desc.usage = kTextureSampled | kTextureRenderTarget;
    const TextureHandle alone = driver->createTexture(desc);
    desc.alias = alone;
    const TextureHandle guest = driver->createTexture(desc);
    CHECK(alone.valid() && guest.valid());
    CHECK(clearAndRead(driver, window, alone, 1.0f, 0.0f, 0.0f));
    CHECK(clearAndRead(driver, window, guest, 0.0f, 1.0f, 0.0f));
    driver->destroy(alone);
    CHECK(clearAndRead(driver, window, guest, 0.0f, 0.0f, 1.0f));
    driver->destroy(guest);
    desc.alias = TextureHandle();
    desc.usage |= kTextureAliasable;
    const TextureHandle first = driver->createTexture(desc);
    const MemoryUsage before = driver->memoryUsage();
    desc.alias = first;
    const TextureHandle second = driver->createTexture(desc);
    const MemoryUsage after = driver->memoryUsage();
    CHECK(first.valid() && second.valid());
    if (driver->caps().memoryAliasing) CHECK(after.usage < before.usage + 512 * 512 * 4);
    printf("memory aliasing %d\n", driver->caps().memoryAliasing);

    CHECK(clearAndRead(driver, window, first, 1.0f, 0.0f, 0.0f));
    CHECK(clearAndRead(driver, window, second, 0.0f, 1.0f, 0.0f));
    CHECK(clearAndRead(driver, window, first, 0.0f, 0.0f, 1.0f));
    driver->destroy(first);
    for (int frame = 0; frame < 3; ++frame)
        CHECK(clearAndRead(driver, window, second, 1.0f, 1.0f, 0.0f));
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    TextureDesc sampled;
    sampled.width = 16;
    sampled.height = 16;
    const TextureHandle plain = driver->createTexture(sampled);
    desc.alias = plain;
    CHECK(!driver->createTexture(desc).valid());
    desc.alias = second;
    const unsigned char texels[4] = {};
    desc.data = texels;
    CHECK(!driver->createTexture(desc).valid());
    desc.data = nullptr;
    desc.width = 1024;
    const TextureHandle larger = driver->createTexture(desc);
    CHECK(larger.valid() != driver->caps().memoryAliasing);
    CHECK(messages == (driver->caps().memoryAliasing ? 3 : 2));
    messages = 0;
    driver->destroy(larger);
    driver->destroy(plain);
    driver->destroy(second);
}

void checkPipelineExtras(Driver* driver, PlatformWindow* window)
{
    messages = 0;
    const ShaderHandle vertex = makeShader(driver, spec_vert);
    const ShaderHandle fragment = makeShader(driver, spec_frag);
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    desc.vertexBuffers[0].stride = sizeof(float) * 2;
    desc.vertexBufferCount = 1;
    desc.attributeCount = 1;
    desc.attributes[0].format = VertexFormat::Float2;
    desc.specializationConstantCount = 1;
    desc.specializationConstants[0].id = 1;
    desc.specializationConstants[0].f = 1.0f;
    desc.blend = true;
    desc.srcColor = BlendFactor::ConstantColor;
    desc.dstColor = BlendFactor::Zero;
    desc.srcAlpha = BlendFactor::One;
    desc.dstAlpha = BlendFactor::Zero;
    const PipelineHandle tinted = driver->createPipeline(desc);
    const float corners[] = { -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f,
        -1.0f, 1.0f };
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(corners);
    bufferDesc.data = corners;
    const BufferHandle quad = driver->createBuffer(bufferDesc);
    CHECK(tinted.valid() && quad.valid());

    const float half[4] = { 0.5f, 1.0f, 0.0f, 1.0f };
    pump(window);
    driver->beginFrame();
    for (int pass = 0; pass < 2; ++pass)
    {
        driver->beginRenderPass(RenderPassDesc());
        if (pass == 0) driver->setBlendConstants(half);
        driver->bindPipeline(tinted);
        driver->bindVertexBuffer(0, quad, 0);
        driver->draw(6, 0);
        driver->endRenderPass();
        if (pass == 0) CHECK(pixelIs(160, 120, 128, 255, 0, 2));
        else
            CHECK(pixelIs(160, 120, 0, 0, 0));
    }
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    const Caps& caps = driver->caps();
    printf("depth clamp %d, bias clamp %d, sample shading %d\n", caps.depthClamp,
            caps.depthBiasClamp, caps.sampleShading);
    desc.blend = false;
    desc.depthClamp = true;
    PipelineHandle extra = driver->createPipeline(desc);
    CHECK(extra.valid() == caps.depthClamp);
    driver->destroy(extra);
    desc.depthClamp = false;
    desc.depthBiasConstant = 4.0f;
    desc.depthBiasClamp = 0.01f;
    extra = driver->createPipeline(desc);
    CHECK(extra.valid() == caps.depthBiasClamp);
    driver->destroy(extra);
    desc.depthBiasClamp = 0.0f;
    desc.minSampleShading = 0.5f;
    extra = driver->createPipeline(desc);
    CHECK(extra.valid() == caps.sampleShading);
    driver->destroy(extra);
    desc.minSampleShading = 2.0f;
    CHECK(!driver->createPipeline(desc).valid());
    const int refused = 1 + !caps.depthClamp + !caps.depthBiasClamp + !caps.sampleShading;
    CHECK(messages == refused);
    messages = 0;

    printf("dual source blend %d\n", caps.dualSourceBlend);
    const ShaderHandle dual = makeShader(driver, dual_frag);
    desc.minSampleShading = 0.0f;
    desc.specializationConstantCount = 0;
    desc.fragmentShader = dual;
    desc.blend = true;
    desc.srcColor = BlendFactor::Src1Color;
    desc.dstColor = BlendFactor::Zero;
    desc.srcAlpha = BlendFactor::Src1Alpha;
    desc.dstAlpha = BlendFactor::Zero;
    const PipelineHandle mixed = driver->createPipeline(desc);
    CHECK(mixed.valid() == caps.dualSourceBlend);
    if (mixed.valid())
    {
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(RenderPassDesc());
        driver->bindPipeline(mixed);
        driver->bindVertexBuffer(0, quad, 0);
        driver->draw(6, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 64, 128, 191, 2));
        driver->endFrame();
        driver->present();
    }
    desc.targets.window = false;
    desc.targets.colors[0] = TextureFormat::RGBA8;
    desc.targets.colors[1] = TextureFormat::RGBA8;
    desc.targets.colorCount = 2;
    CHECK(!driver->createPipeline(desc).valid());
    CHECK(messages == 1 + !caps.dualSourceBlend);
    messages = 0;
    driver->destroy(mixed);
    driver->destroy(dual);

    driver->destroy(quad);
    driver->destroy(tinted);
    driver->destroy(vertex);
    driver->destroy(fragment);
}

void checkMeshShaders(Driver* driver, PlatformWindow* window, BufferHandle quad)
{
    messages = 0;
    const Caps& caps = driver->caps();
    printf("mesh shaders %d, %u groups a dimension\n", caps.meshShaders, caps.maxMeshGroups);
    const ShaderHandle halves = makeShader(driver, halves_mesh);
    const ShaderHandle tasked = makeShader(driver, tasked_mesh);
    const ShaderHandle green = makeShader(driver, green_task);
    if (!caps.meshShaders)
    {
        CHECK(!halves.valid() && !tasked.valid() && !green.valid());
        CHECK(messages == 3);
        messages = 0;
        return;
    }
    const ShaderHandle color = makeShader(driver, mesh_color_frag);
    PipelineDesc desc;
    desc.meshShader = halves;
    desc.fragmentShader = color;
    const PipelineHandle split = driver->createPipeline(desc);
    desc.meshShader = tasked;
    desc.taskShader = green;
    const PipelineHandle fed = driver->createPipeline(desc);
    CHECK(split.valid() && fed.valid());

    const DispatchIndirectCommand two = { 2, 1, 1 };
    BufferDesc argumentsDesc;
    argumentsDesc.usage = BufferUsage::Indirect;
    argumentsDesc.size = sizeof(two);
    argumentsDesc.data = &two;
    const BufferHandle arguments = driver->createBuffer(argumentsDesc);
    CHECK(arguments.valid());

    pump(window);
    driver->beginFrame();
    driver->beginRenderPass(RenderPassDesc());
    driver->bindPipeline(split);
    driver->drawMesh(2, 1, 1);
    driver->endRenderPass();
    CHECK(pixelIs(80, 120, 0, 0, 255));
    CHECK(pixelIs(240, 120, 255, 0, 255));
    driver->beginRenderPass(RenderPassDesc());
    driver->bindPipeline(fed);
    driver->drawMesh(1, 1, 1);
    driver->endRenderPass();
    CHECK(pixelIs(80, 120, 0, 255, 255));
    CHECK(pixelIs(240, 120, 0, 255, 255));
    driver->beginRenderPass(RenderPassDesc());
    driver->bindPipeline(split);
    driver->drawMeshIndirect(arguments, 0, 1);
    driver->endRenderPass();
    CHECK(pixelIs(80, 120, 0, 0, 255));
    CHECK(pixelIs(240, 120, 255, 0, 255));
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    const ShaderHandle vertex = makeShader(driver, plain_vert);
    const ShaderHandle red = makeShader(driver, red_frag);
    PipelineDesc plainDesc;
    plainDesc.vertexShader = vertex;
    plainDesc.fragmentShader = red;
    plainDesc.vertexBuffers[0].stride = sizeof(float) * 2;
    plainDesc.vertexBufferCount = 1;
    plainDesc.attributeCount = 1;
    plainDesc.attributes[0].format = VertexFormat::Float2;
    const PipelineHandle plain = driver->createPipeline(plainDesc);
    CHECK(plain.valid());
    plainDesc.meshShader = halves;
    CHECK(!driver->createPipeline(plainDesc).valid());
    driver->beginRenderPass(RenderPassDesc());
    driver->bindPipeline(split);
    driver->draw(6, 0);
    driver->drawMesh(caps.maxMeshGroups + 1, 1, 1);
    driver->bindPipeline(plain);
    driver->bindVertexBuffer(0, quad, 0);
    driver->drawMesh(1, 1, 1);
    driver->endRenderPass();
    driver->endFrame();
    driver->present();
    CHECK(messages == 4);
    messages = 0;

    driver->destroy(plain);
    driver->destroy(vertex);
    driver->destroy(red);
    driver->destroy(arguments);
    driver->destroy(split);
    driver->destroy(fed);
    driver->destroy(color);
    driver->destroy(halves);
    driver->destroy(tasked);
    driver->destroy(green);
}

// Eight rays along +z at x = -0.875 .. 0.875: the indexed quad over x < 0 at z = 0 (id 51,
// mask 1) and a quad over x > 0 without an index buffer, moved to z = 0.5 (id 7, mask 2).
void checkRayCompute(Driver* driver, PlatformWindow* window, AccelerationStructureHandle left,
        AccelerationStructureHandle top)
{
    messages = 0;
    const float right[] = { 0.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, -1.0f,
        0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f };
    BufferDesc vertexDesc;
    vertexDesc.usage = BufferUsage::Storage;
    vertexDesc.size = sizeof(right);
    vertexDesc.data = right;
    const BufferHandle vertices = driver->createBuffer(vertexDesc);
    RayGeometry geometry;
    geometry.vertexBuffer = vertices;
    geometry.vertexCount = 6;
    AccelerationStructureDesc bottomDesc;
    bottomDesc.geometries = &geometry;
    bottomDesc.geometryCount = 1;
    const AccelerationStructureHandle second = driver->createAccelerationStructure(bottomDesc);

    const ShaderHandle shader = makeShader(driver, ray_comp);
    ComputePipelineDesc desc;
    desc.shader = shader;
    desc.storageBufferCount = 1;
    desc.storageBuffers[0].name = "Results";
    desc.storageBuffers[0].slot = 0;
    const PipelineHandle pipeline = driver->createComputePipeline(desc);
    BufferHandle results[3];
    BufferDesc resultsDesc;
    resultsDesc.usage = BufferUsage::Storage;
    resultsDesc.size = sizeof(std::uint32_t) * 16;
    for (BufferHandle& each: results) each = driver->createBuffer(resultsDesc);
    CHECK(second.valid() && pipeline.valid() && results[2].valid());

    RayInstance instances[2];
    instances[0].bottom = left;
    instances[0].id = 51;
    instances[0].mask = 0x01;
    instances[1].bottom = second;
    instances[1].id = 7;
    instances[1].mask = 0x02;
    instances[1].transform[11] = 0.5f;
    const std::uint32_t masks[3] = { 0xFF, 0x02, 0xFF };
    pump(window);
    driver->beginFrame();
    for (int run = 0; run < 3; ++run)
    {
        if (run != 1) driver->buildTopLevel(top, instances, run == 0 ? 2 : 0);
        driver->setPushConstants(0, &masks[run], sizeof(masks[run]));
        driver->beginComputePass();
        driver->bindPipeline(pipeline);
        driver->bindAccelerationStructure(0, top);
        driver->bindStorageBuffer(0, results[run], 0, sizeof(std::uint32_t) * 16);
        driver->dispatch(1, 1, 1);
        driver->endComputePass();
    }
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    const std::uint32_t miss = 0xFFFFFFFFu;
    bool expected = true;
    for (int run = 0; run < 3; ++run)
    {
        std::uint32_t values[16] = {};
        CHECK(driver->readBuffer(results[run], 0, sizeof(values), values));
        for (int i = 0; i < 8; ++i)
        {
            const bool leftSide = i < 4;
            std::uint32_t id = leftSide ? 51 : 7;
            std::uint32_t distance = leftSide ? 1000 : 1500;
            if ((run == 1 && leftSide) || run == 2)
            {
                id = miss;
                distance = 0;
            }
            if (values[i] != id || values[8 + i] != distance)
            {
                printf("ray compute: run %d ray %d gave id %u t %u, wanted %u t %u\n", run, i,
                        values[i], values[8 + i], id, distance);
                expected = false;
            }
        }
    }
    CHECK(expected);

    for (BufferHandle each: results) driver->destroy(each);
    driver->destroy(pipeline);
    driver->destroy(shader);
    driver->destroy(second);
    driver->destroy(vertices);
}

// A refittable quad over x < 0 at z = 0 moves to x > 0, z = 0.25; the same rays must follow it.
void checkRayRefit(Driver* driver, PlatformWindow* window, AccelerationStructureHandle fixed,
        AccelerationStructureHandle top)
{
    messages = 0;
    float corners[] = { -1.0f, -1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, -1.0f, -1.0f, 0.0f,
        0.0f, 1.0f, 0.0f, -1.0f, 1.0f, 0.0f };
    BufferDesc vertexDesc;
    vertexDesc.update = BufferUpdate::Dynamic;
    vertexDesc.size = sizeof(corners);
    vertexDesc.data = corners;
    const BufferHandle vertices = driver->createBuffer(vertexDesc);
    RayGeometry geometry;
    geometry.vertexBuffer = vertices;
    geometry.vertexCount = 6;
    AccelerationStructureDesc bottomDesc;
    bottomDesc.geometries = &geometry;
    bottomDesc.geometryCount = 1;
    bottomDesc.allowUpdate = true;
    const AccelerationStructureHandle moving = driver->createAccelerationStructure(bottomDesc);

    const ShaderHandle shader = makeShader(driver, ray_comp);
    ComputePipelineDesc desc;
    desc.shader = shader;
    desc.storageBufferCount = 1;
    desc.storageBuffers[0].name = "Results";
    desc.storageBuffers[0].slot = 0;
    const PipelineHandle pipeline = driver->createComputePipeline(desc);
    BufferHandle results[2];
    BufferDesc resultsDesc;
    resultsDesc.usage = BufferUsage::Storage;
    resultsDesc.size = sizeof(std::uint32_t) * 16;
    for (BufferHandle& each: results) each = driver->createBuffer(resultsDesc);
    CHECK(moving.valid() && pipeline.valid() && results[1].valid());

    RayInstance instance;
    instance.bottom = moving;
    instance.id = 9;
    const std::uint32_t mask = 0xFF;
    pump(window);
    driver->beginFrame();
    for (int run = 0; run < 2; ++run)
    {
        if (run == 1)
        {
            for (int v = 0; v < 6; ++v)
            {
                corners[v * 3] += 1.0f;
                corners[v * 3 + 2] = 0.25f;
            }
            driver->updateBuffer(vertices, 0, corners, sizeof(corners));
            driver->refitBottomLevel(moving);
        }
        driver->buildTopLevel(top, &instance, 1);
        driver->setPushConstants(0, &mask, sizeof(mask));
        driver->beginComputePass();
        driver->bindPipeline(pipeline);
        driver->bindAccelerationStructure(0, top);
        driver->bindStorageBuffer(0, results[run], 0, sizeof(std::uint32_t) * 16);
        driver->dispatch(1, 1, 1);
        driver->endComputePass();
    }
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    bool expected = true;
    for (int run = 0; run < 2; ++run)
    {
        std::uint32_t values[16] = {};
        CHECK(driver->readBuffer(results[run], 0, sizeof(values), values));
        for (int i = 0; i < 8; ++i)
        {
            const bool hit = run == 0 ? i < 4 : i >= 4;
            const std::uint32_t id = hit ? 9 : 0xFFFFFFFFu;
            const std::uint32_t distance = hit ? (run == 0 ? 1000 : 1250) : 0;
            if (values[i] != id || values[8 + i] != distance)
            {
                printf("ray refit: run %d ray %d gave id %u t %u, wanted %u t %u\n", run, i,
                        values[i], values[8 + i], id, distance);
                expected = false;
            }
        }
    }
    CHECK(expected);

    driver->refitBottomLevel(fixed);
    driver->refitBottomLevel(top);
    CHECK(messages == 2);
    messages = 0;

    for (BufferHandle each: results) driver->destroy(each);
    driver->destroy(pipeline);
    driver->destroy(shader);
    driver->destroy(moving);
    driver->destroy(vertices);
}

void checkRayQueries(Driver* driver, PlatformWindow* window)
{
    messages = 0;
    const Caps& caps = driver->caps();
    printf("ray queries %d\n", caps.rayQuery);
    const ShaderHandle fragment = makeShader(driver, ray_frag);
    AccelerationStructureDesc topDesc;
    topDesc.top = true;
    topDesc.maxInstances = 4;
    const AccelerationStructureHandle refused = driver->createAccelerationStructure(topDesc);
    if (!caps.rayQuery)
    {
        CHECK(!fragment.valid() && !refused.valid());
        CHECK(messages == 2);
        messages = 0;
        return;
    }
    driver->destroy(refused);

    const float corners[] = { -1.0f, -1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, -1.0f, 1.0f,
        0.0f };
    const std::uint16_t order[] = { 0, 1, 2, 0, 2, 3 };
    BufferDesc vertexDesc;
    vertexDesc.size = sizeof(corners);
    vertexDesc.data = corners;
    const BufferHandle vertices = driver->createBuffer(vertexDesc);
    BufferDesc indexDesc;
    indexDesc.usage = BufferUsage::Index;
    indexDesc.indexFormat = IndexFormat::UInt16;
    indexDesc.size = sizeof(order);
    indexDesc.data = order;
    const BufferHandle indices = driver->createBuffer(indexDesc);
    RayGeometry geometry;
    geometry.vertexBuffer = vertices;
    geometry.vertexCount = 4;
    geometry.indexBuffer = indices;
    geometry.indexCount = 6;
    AccelerationStructureDesc bottomDesc;
    bottomDesc.geometries = &geometry;
    bottomDesc.geometryCount = 1;
    const AccelerationStructureHandle bottom = driver->createAccelerationStructure(bottomDesc);
    const AccelerationStructureHandle top = driver->createAccelerationStructure(topDesc);
    CHECK(bottom.valid() && top.valid());

    const ShaderHandle vertex = makeShader(driver, plain_vert);
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    desc.vertexBuffers[0].stride = sizeof(float) * 2;
    desc.vertexBufferCount = 1;
    desc.attributeCount = 1;
    desc.attributes[0].format = VertexFormat::Float2;
    const PipelineHandle pipeline = driver->createPipeline(desc);
    const float screen[] = { -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, -1.0f,
        1.0f };
    BufferDesc screenDesc;
    screenDesc.size = sizeof(screen);
    screenDesc.data = screen;
    const BufferHandle quad = driver->createBuffer(screenDesc);
    CHECK(pipeline.valid() && quad.valid());

    RayInstance instance;
    instance.bottom = bottom;
    instance.id = 51;
    for (int pass = 0; pass < 2; ++pass)
    {
        pump(window);
        driver->beginFrame();
        instance.transform[3] = pass == 0 ? 0.0f : 1.0f;
        driver->buildTopLevel(top, &instance, 1);
        driver->beginRenderPass(RenderPassDesc());
        driver->bindPipeline(pipeline);
        driver->bindAccelerationStructure(1, top);
        driver->bindVertexBuffer(0, quad, 0);
        driver->draw(6, 0);
        driver->endRenderPass();
        CHECK(pixelIs(80, 120, pass == 0 ? 51 : 0, pass == 0 ? 255 : 0, 0));
        CHECK(pixelIs(240, 120, pass == 1 ? 51 : 0, pass == 1 ? 255 : 0, 0));
        driver->endFrame();
        driver->present();
    }
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    messages = 0;

    driver->buildTopLevel(bottom, &instance, 1);
    driver->bindAccelerationStructure(0, bottom);
    RayInstance twice[5];
    for (RayInstance& each: twice) each.bottom = bottom;
    driver->buildTopLevel(top, twice, 5);
    geometry.indexCount = 5;
    CHECK(!driver->createAccelerationStructure(bottomDesc).valid());
    CHECK(messages == 4);
    messages = 0;

    checkRayCompute(driver, window, bottom, top);
    checkRayRefit(driver, window, bottom, top);

    driver->destroy(pipeline);
    driver->destroy(quad);
    driver->destroy(vertex);
    driver->destroy(fragment);
    driver->destroy(top);
    driver->destroy(bottom);
    driver->destroy(vertices);
    driver->destroy(indices);
}

struct CellPush
{
    float red;
    std::int32_t green;
    std::uint32_t blue;
    std::uint32_t on;
};

void recordCells(Driver* driver, CommandListHandle list, PipelineHandle pipeline, BufferHandle quad,
        BufferHandle quadIndices, const TextureHandle* cells, std::uint32_t first,
        std::uint32_t count)
{
    driver->setCommandList(list);
    const float shift = 0.0f;
    for (std::uint32_t i = first; i < first + count; ++i)
    {
        RenderPassDesc pass;
        pass.colors[0].texture = cells[i];
        pass.colorCount = 1;
        driver->beginRenderPass(pass);
        driver->bindPipeline(pipeline);
        driver->bindVertexBuffer(0, quad, 0);
        driver->bindIndexBuffer(quadIndices);
        const CellPush push = { 1.0f, static_cast<std::int32_t>(i * 10), i, 1 };
        driver->setPushConstants(0, &shift, sizeof(shift));
        driver->setPushConstants(4, &push, sizeof(push));
        driver->drawIndexed(6, 0);
        driver->endRenderPass();
    }
    driver->setCommandList(CommandListHandle());
}

std::uint32_t wrongCells(Driver* driver, const TextureHandle* cells, std::uint32_t count)
{
    std::uint32_t wrong = 0;
    Rect rect;
    rect.width = 1;
    rect.height = 1;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        RenderTarget target;
        target.texture = cells[i];
        unsigned char texel[4] = {};
        if (!driver->readPixels(target, rect, texel) || texel[0] != 255 || texel[1] != i * 10 + 1 ||
                texel[2] != i)
            ++wrong;
    }
    return wrong;
}

void checkCommandLists(Driver* driver, PlatformWindow* window, BufferHandle quad,
        BufferHandle quadIndices)
{
    messages = 0;
    if (!driver->caps().commandLists)
    {
        CHECK(!driver->createCommandList().valid());
        return;
    }
    printf("command lists: async compute %d, async transfer %d\n", driver->caps().asyncCompute,
            driver->caps().asyncTransfer);
    const ShaderHandle vertex = makeShader(driver, push_vert);
    const ShaderHandle fragment = makeShader(driver, push_frag);
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    desc.vertexBuffers[0].stride = sizeof(float) * 2;
    desc.vertexBufferCount = 1;
    desc.attributeCount = 1;
    desc.attributes[0].format = VertexFormat::Float2;
    desc.targets.window = false;
    desc.targets.colorCount = 1;
    desc.targets.colors[0] = TextureFormat::RGBA8;
    const PipelineHandle pipeline = driver->createPipeline(desc);

    const ShaderHandle compute = makeShader(driver, push_comp);
    ComputePipelineDesc computeDesc;
    computeDesc.shader = compute;
    computeDesc.storageBufferCount = 1;
    computeDesc.storageBuffers[0].name = "Results";
    computeDesc.storageBuffers[0].slot = 0;
    const PipelineHandle computePipeline = driver->createComputePipeline(computeDesc);
    BufferDesc resultsDesc;
    resultsDesc.usage = BufferUsage::Storage;
    resultsDesc.size = sizeof(std::uint32_t) * 4;
    const BufferHandle results = driver->createBuffer(resultsDesc);

    const std::uint32_t kCells = 9;
    TextureHandle cells[kCells];
    TextureDesc cellDesc;
    cellDesc.width = 4;
    cellDesc.height = 4;
    cellDesc.format = TextureFormat::RGBA8;
    cellDesc.usage = kTextureSampled | kTextureRenderTarget;
    for (TextureHandle& cell: cells) cell = driver->createTexture(cellDesc);
    CHECK(pipeline.valid() && computePipeline.valid() && results.valid() && cells[8].valid());

    pump(window);
    driver->beginFrame();
    recordCells(driver, CommandListHandle(), pipeline, quad, quadIndices, cells, 0, 1);
    const CommandListHandle computeList = driver->createCommandList(Queue::Compute);
    const CommandListHandle first = driver->createCommandList();
    const CommandListHandle second = driver->createCommandList();
    CHECK(computeList.valid() && first.valid() && second.valid());
    {
        ct::Thread one(
                [&]()
                {
                    driver->setCommandList(first);
                    driver->waitCommandList(computeList);
                    recordCells(driver, first, pipeline, quad, quadIndices, cells, 1, 4);
                });
        ct::Thread two(
                [&]() { recordCells(driver, second, pipeline, quad, quadIndices, cells, 5, 3); });
        driver->setCommandList(computeList);
        const std::uint32_t values[3] = { 9, 11, 0x40400000u };
        driver->setPushConstants(0, values, sizeof(values));
        driver->beginComputePass();
        driver->bindPipeline(computePipeline);
        driver->bindStorageBuffer(0, results, 0, sizeof(std::uint32_t) * 4);
        driver->dispatch(1, 1, 1);
        driver->endComputePass();
        RenderPassDesc refused;
        refused.colors[0].texture = cells[8];
        refused.colorCount = 1;
        driver->beginRenderPass(refused);
        driver->setCommandList(CommandListHandle());
        one.join();
        two.join();
    }
    CHECK(messages == 1);
    messages = 0;
    driver->waitCommandList(second);
    recordCells(driver, CommandListHandle(), pipeline, quad, quadIndices, cells, 8, 1);
    driver->endFrame();
    driver->present();
    CHECK(wrongCells(driver, cells, kCells) == 0);
    std::uint32_t values[4] = {};
    CHECK(driver->readBuffer(results, 0, sizeof(values), values));
    CHECK(values[0] == 9 && values[1] == 111 && values[2] == 12 && values[3] == 7);

    for (int frame = 0; frame < 3; ++frame)
    {
        pump(window);
        driver->beginFrame();
        driver->setCommandList(first);
        const CommandListHandle list = driver->createCommandList();
        CHECK(list.valid());
        recordCells(driver, list, pipeline, quad, quadIndices, cells, 0, 2);
        driver->endFrame();
        driver->present();
    }
    CHECK(messages == 3);
    CHECK(wrongCells(driver, cells, 2) == 0);
    messages = 0;

    pump(window);
    driver->beginFrame();
    const CommandListHandle held = driver->createCommandList();
    const CommandListHandle forgotten = driver->createCommandList();
    driver->setCommandList(held);
    {
        CommandListHandle fromWorker;
        ct::Thread worker(
                [&]()
                {
                    fromWorker = driver->createCommandList();
                    driver->setCommandList(held);
                    driver->setCommandList(forgotten);
                });
        worker.join();
        CHECK(!fromWorker.valid());
    }
    driver->setCommandList(CommandListHandle());
    recordCells(driver, held, pipeline, quad, quadIndices, cells, 0, 2);
    driver->endFrame();
    driver->present();
    CHECK(messages == 3);
    CHECK(wrongCells(driver, cells, 2) == 0);
    messages = 0;

    driver->destroy(pipeline);
    driver->destroy(vertex);
    driver->destroy(fragment);
    driver->destroy(computePipeline);
    driver->destroy(compute);
    driver->destroy(results);
    for (TextureHandle cell: cells) driver->destroy(cell);
}

void recordIndirectCell(Driver* driver, CommandListHandle list, PipelineHandle pipeline,
        BufferHandle quad, BufferHandle quadIndices, BufferHandle arguments,
        BufferHandle indexedArguments, TextureHandle cell, std::uint32_t index,
        std::uint32_t firstStride)
{
    driver->setCommandList(list);
    const float shift = 0.0f;
    RenderPassDesc pass;
    pass.colors[0].texture = cell;
    pass.colorCount = 1;
    driver->beginRenderPass(pass);
    driver->bindPipeline(pipeline);
    driver->bindVertexBuffer(0, quad, 0);
    driver->bindIndexBuffer(quadIndices);
    const CellPush push = { 1.0f, static_cast<std::int32_t>(index * 10), index, 1 };
    driver->setPushConstants(0, &shift, sizeof(shift));
    driver->setPushConstants(4, &push, sizeof(push));
    for (std::uint32_t step = 0; step < 200; ++step)
    {
        const std::uint32_t stride = firstStride + 8 * step;
        driver->drawIndirect(arguments, 0, 1, stride);
        driver->drawIndexedIndirect(indexedArguments, 0, 1, stride);
    }
    driver->endRenderPass();
    driver->setCommandList(CommandListHandle());
}

void checkWorkerIndirect(Driver* driver, PlatformWindow* window, BufferHandle quad,
        BufferHandle quadIndices)
{
    if (!driver->caps().commandLists || !driver->caps().indirectDraw) return;
    messages = 0;
    const ShaderHandle vertex = makeShader(driver, push_vert);
    const ShaderHandle fragment = makeShader(driver, push_frag);
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    desc.vertexBuffers[0].stride = sizeof(float) * 2;
    desc.vertexBufferCount = 1;
    desc.attributeCount = 1;
    desc.attributes[0].format = VertexFormat::Float2;
    desc.targets.window = false;
    desc.targets.colorCount = 1;
    desc.targets.colors[0] = TextureFormat::RGBA8;
    const PipelineHandle pipeline = driver->createPipeline(desc);

    DrawIndirectCommand drawCommand;
    drawCommand.vertexCount = 3;
    unsigned char drawBytes[512] = {};
    memcpy(drawBytes, &drawCommand, sizeof(drawCommand));
    DrawIndexedIndirectCommand indexedCommand;
    indexedCommand.indexCount = 6;
    unsigned char indexedBytes[512] = {};
    memcpy(indexedBytes, &indexedCommand, sizeof(indexedCommand));
    BufferDesc argumentsDesc;
    argumentsDesc.usage = BufferUsage::Indirect;
    argumentsDesc.size = sizeof(drawBytes);
    argumentsDesc.data = drawBytes;
    const BufferHandle arguments = driver->createBuffer(argumentsDesc);
    argumentsDesc.data = indexedBytes;
    const BufferHandle indexedArguments = driver->createBuffer(argumentsDesc);

    TextureHandle cells[2];
    TextureDesc cellDesc;
    cellDesc.width = 4;
    cellDesc.height = 4;
    cellDesc.format = TextureFormat::RGBA8;
    cellDesc.usage = kTextureSampled | kTextureRenderTarget;
    for (TextureHandle& cell: cells) cell = driver->createTexture(cellDesc);
    CHECK(pipeline.valid() && arguments.valid() && indexedArguments.valid() && cells[1].valid());

    pump(window);
    driver->beginFrame();
    const CommandListHandle first = driver->createCommandList();
    const CommandListHandle second = driver->createCommandList();
    CHECK(first.valid() && second.valid());
    {
        ct::Atomic<int> ready;
        ct::Thread one(
                [&]()
                {
                    ready.fetch_add(1);
                    while (ready.load() < 2)
                    {
                    }
                    recordIndirectCell(driver, first, pipeline, quad, quadIndices, arguments,
                            indexedArguments, cells[0], 0, 20);
                });
        ct::Thread two(
                [&]()
                {
                    ready.fetch_add(1);
                    while (ready.load() < 2)
                    {
                    }
                    recordIndirectCell(driver, second, pipeline, quad, quadIndices, arguments,
                            indexedArguments, cells[1], 1, 24);
                });
        one.join();
        two.join();
    }
    driver->endFrame();
    driver->present();
    CHECK(messages == 0);
    if (messages) printf("unexpected: %s\n", lastMessage);
    CHECK(wrongCells(driver, cells, 2) == 0);

    driver->destroy(pipeline);
    driver->destroy(vertex);
    driver->destroy(fragment);
    driver->destroy(arguments);
    driver->destroy(indexedArguments);
    for (TextureHandle cell: cells) driver->destroy(cell);
}

void checkListLimit(Driver* driver, PlatformWindow* window)
{
    if (driver->type() != DriverType::D3D12 || !driver->caps().commandLists) return;
    messages = 0;
    BufferDesc desc;
    desc.usage = BufferUsage::Storage;
    desc.size = 64;
    const BufferHandle buffer = driver->createBuffer(desc);
    CHECK(buffer.valid());
    pump(window);
    driver->beginFrame();
    CommandListHandle last;
    std::uint32_t created = 0;
    for (;;)
    {
        const CommandListHandle list = driver->createCommandList();
        if (!list.valid()) break;
        last = list;
        ++created;
    }
    CHECK(created > 100 && messages == 1);
    messages = 0;
    const std::uint32_t value = 7;
    for (int round = 0; round < 40; ++round)
    {
        driver->updateBuffer(buffer, 0, &value, sizeof(value));
        driver->waitCommandList(last);
    }
    CHECK(messages > 0);
    driver->endFrame();
    driver->present();
    std::uint32_t read = 0;
    CHECK(driver->readBuffer(buffer, 0, sizeof(read), &read) && read == value);
    driver->destroy(buffer);
}

} // namespace

int main(int argc, char** argv)
{
    using namespace prisma;

    static unsigned char paramBytes[kMaxParamStride * kParamCount];

    const bool useVulkan = hasArgument(argc, argv, "vulkan");
    const bool useD3D12 = hasArgument(argc, argv, "d3d12");
#ifndef PRISMA_TEST_D3D12
    if (useD3D12)
    {
        printf("d3d12 is not built (PRISMA_D3D12 is OFF)\n");
        return 1;
    }
#endif
    const bool headlessMode = hasArgument(argc, argv, "headless");

    WindowConfig config = {};
    config.title = "prisma test";
    config.width = 320;
    config.height = 240;
    config.x = WINDOW_POS_CENTERED;
    config.y = WINDOW_POS_CENTERED;
    config.monitor = MONITOR_CURRENT;

    PlatformWindow* window = nullptr;
    headless::Context headlessContext;
    headless::Surface headlessMain;
    GLPlatform gl;
    VulkanPlatform vulkan;
    D3D12Platform d3d12platform;
    if (useD3D12 && !headlessMode)
    {
        printf("d3d12 runs only in headless mode\n");
        return 1;
    }
    if (headlessMode)
    {
        headlessMain.width = 320;
        headlessMain.height = 240;
        d3d12platform = headless::d3d12Platform(&headlessMain);
        if (!useVulkan && !useD3D12)
        {
#ifdef PRISMA_GLES
            const bool es = true;
#else
            const bool es = false;
#endif
            if (!headless::openContext(&headlessContext, es, true) ||
                    !headless::openSurface(&headlessContext, 320, 240, &headlessMain))
            {
                printf("headless OpenGL context could not be created\n");
                return 1;
            }
        }
#ifdef PRISMA_TEST_VULKAN
        gl = headless::glPlatform(&headlessMain);
        vulkan = headless::vulkanPlatform(&headlessMain);
        if (hasArgument(argc, argv, "offscreen")) vulkan.createSurface = nullptr;
#else
        gl = headless::glPlatform(&headlessMain);
#endif
    }
    else
    {
        if (!platform_init())
        {
            printf("platform: %s\n", platform_get_error());
            return 1;
        }
        if (useVulkan)
        {
            if (!vulkan_supported())
            {
                printf("vulkan is not supported\n");
                platform_shutdown();
                return 1;
            }
            config.render = RENDER_VULKAN;
            window = window_create(&config);
        }
        else
        {
            config.render = RENDER_GL;
            config.gl.debug = true;
#ifdef PRISMA_GLES
            config.gl.profile = GL_PROFILE_ES;
            config.gl.major = 3;
            for (int minor = 2; minor >= 0 && !window; --minor)
            {
                config.gl.minor = minor;
                window = window_create(&config);
            }
#else
            config.gl.profile = GL_PROFILE_CORE;
            config.gl.major = 4;
            config.gl.minor = 6;
            window = window_create(&config);
#endif
        }
        if (!window)
        {
            printf("window: %s\n", platform_get_error());
            platform_shutdown();
            return 1;
        }

        gl.user = window;
        gl.makeCurrent = makeCurrent;
        gl.swapBuffers = swapBuffers;
        gl.framebufferSize = framebufferSize;
        gl.getProcAddress = gl_proc_address;

        vulkan.user = window;
        vulkan.instanceExtensions = instanceExtensions;
        vulkan.createSurface = createSurface;
        vulkan.framebufferSize = framebufferSize;
    }

    DriverDesc desc;
    desc.type = useVulkan ? DriverType::Vulkan : useD3D12 ? DriverType::D3D12 : DriverType::OpenGL;
    desc.gl = &gl;
    desc.vulkan = &vulkan;
    desc.d3d12 = &d3d12platform;
    desc.log = captureLog;
    desc.debug = true;
    desc.asyncQueues = true;
    desc.webProfile = hasArgument(argc, argv, "web");

    DriverError error = DriverError::None;
    Driver* driver = createDriver(desc, &error);
    CHECK(driver != nullptr);
    CHECK(error == DriverError::None);

    if (driver)
    {
        readDriver = driver;
        CHECK(driver->type() == desc.type);
        CHECK(driver->caps().maxTextureSize >= 2048);
        CHECK(driver->caps().maxColorTargets >= 4);

        if (driver->type() == DriverType::OpenGL)
        {
#ifdef PRISMA_GLES
            CHECK(driver->caps().gles);
            CHECK(driver->caps().versionMajor == 3);
#else
            CHECK(!driver->caps().gles);
            CHECK(driver->caps().versionMajor == 4 && driver->caps().versionMinor == 6);
#endif
            if (driver->caps().debugOutput)
            {
                messages = 0;
                glEnable(0xDEAD);
                CHECK(messages == 1);
                CHECK(strstr(lastMessage, "GL error") != nullptr);
            }
        }
        else if (driver->type() == DriverType::D3D12)
        {
            CHECK(!driver->caps().gles);
            CHECK(driver->caps().versionMajor == 12);
        }
        else
        {
            CHECK(!driver->caps().gles);
            CHECK(driver->caps().versionMajor == 1 && driver->caps().versionMinor >= 3);
        }

        messages = 0;
        ShaderDesc broken;
        broken.source = "this is not a shader";
        broken.debugName = "broken shader";
        const ShaderHandle refused = driver->createShader(broken);
        // A driver that compiles in the background only tells when a pipeline is linked.
        if (refused.valid())
        {
            PipelineDesc brokenPipeline;
            brokenPipeline.vertexShader = refused;
            brokenPipeline.debugName = "broken pipeline";
            CHECK(!driver->createPipeline(brokenPipeline).valid());
            driver->destroy(refused);
        }
        CHECK(messages >= 1);

        BufferDesc bufferDesc;
        bufferDesc.size = sizeof(kCoveringTriangle);
        bufferDesc.data = kCoveringTriangle;
        bufferDesc.debugName = "test vertices";
        const BufferHandle buffer = driver->createBuffer(bufferDesc);

        const ShaderHandle vertexShader = makeShader(driver, plain_vert);
        const ShaderHandle fragmentShader = makeShader(driver, red_frag);

        PipelineDesc pipelineDesc;
        pipelineDesc.vertexShader = vertexShader;
        pipelineDesc.fragmentShader = fragmentShader;
        pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 2;
        pipelineDesc.vertexBufferCount = 1;
        pipelineDesc.attributeCount = 1;
        pipelineDesc.attributes[0].format = VertexFormat::Float2;
        pipelineDesc.debugName = "test pipeline";
        const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
        CHECK(buffer.valid());
        CHECK(pipeline.valid());

        RenderPassDesc pass;
        pass.clearColor[0] = 0.10f;
        pass.clearColor[1] = 0.25f;
        pass.clearColor[2] = 0.45f;

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(pass);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 26, 64, 115));
        driver->beginRenderPass(keep(pass));
        driver->bindPipeline(pipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));
        CHECK(pixelIs(2, 2, 255, 0, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        BufferDesc quadDesc;
        quadDesc.size = sizeof(kLeftHalfQuad);
        quadDesc.data = kLeftHalfQuad;
        const BufferHandle quad = driver->createBuffer(quadDesc);

        BufferDesc indexDesc;
        indexDesc.usage = BufferUsage::Index;
        indexDesc.size = sizeof(kQuadIndices);
        indexDesc.data = kQuadIndices;
        const BufferHandle quadIndices = driver->createBuffer(indexDesc);

        const unsigned int alignment = driver->caps().uniformBufferOffsetAlignment;
        const unsigned int stride = (sizeof(Params) + alignment - 1) / alignment * alignment;
        CHECK(alignment >= 1);
        CHECK(stride * kParamCount <= sizeof(paramBytes));

        const Params green = { { 0.0f, 1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamGreen, green);
        const Params nearBlue = { { 0.0f, 0.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.2f, 0.0f } };
        setParams(paramBytes, stride, kParamNearBlue, nearBlue);
        const Params farRed = { { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.8f, 0.0f } };
        setParams(paramBytes, stride, kParamFarRed, farRed);
        const Params behindNear = { { 1.0f, 1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -0.5f, 0.0f } };
        setParams(paramBytes, stride, kParamBehindNear, behindNear);
        const Params beyondFar = { { 1.0f, 1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.5f, 0.0f } };
        setParams(paramBytes, stride, kParamBeyondFar, beyondFar);
        const Params halfWhite = { { 1.0f, 1.0f, 1.0f, 0.5f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamHalfWhite, halfWhite);
        const Params red = { { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamRed, red);
        const Params nearBright = { { 4.0f, 2.0f, 0.5f, 1.0f }, { 0.0f, 0.0f, 0.2f, 0.0f } };
        setParams(paramBytes, stride, kParamNearBright, nearBright);
        const Params farGreen = { { 0.0f, 9.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.8f, 0.0f } };
        setParams(paramBytes, stride, kParamFarGreen, farGreen);
        const Params half = { { 0.5f, 0.5f, 0.5f, 1.0f }, { 0.0f, 0.0f, 0.5f, 0.0f } };
        setParams(paramBytes, stride, kParamHalf, half);

        const Params sliceZero = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamSliceZero, sliceZero);
        const Params sliceOne = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } };
        setParams(paramBytes, stride, kParamSliceOne, sliceOne);
        const Params sliceQuarter = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.25f } };
        setParams(paramBytes, stride, kParamSliceQuarter, sliceQuarter);
        const Params sliceThreeQuarters = { { 0.0f, 0.0f, 0.0f, 0.0f },
            { 0.0f, 0.0f, 0.0f, 0.75f } };
        setParams(paramBytes, stride, kParamSliceThreeQuarters, sliceThreeQuarters);
        const Params cubePositiveX = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamCubePositiveX, cubePositiveX);
        const Params cubeNegativeY = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamCubeNegativeY, cubeNegativeY);
        const Params cubeOneNegativeY = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f, 1.0f } };
        setParams(paramBytes, stride, kParamCubeOneNegativeY, cubeOneNegativeY);
        const Params quadParams = { { 1.0f, 0.0f, 1.0f, 1.0f }, { 0.5f, 0.0f, 0.25f, 0.0f } };
        setParams(paramBytes, stride, kParamQuad, quadParams);
        const Params levelOne = { { 1.0f, 1.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.25f, 0.0f } };
        setParams(paramBytes, stride, kParamLevelOne, levelOne);
        const Params coverage = { { 1.0f, 0.0f, 0.0f, 0.5f }, { 0.0f, 0.0f, 0.5f, 0.0f } };
        setParams(paramBytes, stride, kParamCoverage, coverage);
        const Params levelTwo = { { 1.0f, 1.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 0.25f, 0.0f } };
        setParams(paramBytes, stride, kParamLevelTwo, levelTwo);
        const Params cubeNegativeZ = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f, 0.0f } };
        setParams(paramBytes, stride, kParamCubeNegativeZ, cubeNegativeZ);
        const Params cubeEdge = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamCubeEdge, cubeEdge);

        const Params white = { { 1.0f, 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamWhite, white);
        const Params maxColor = { { 0.2f, 0.8f, 0.2f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamMaxColor, maxColor);
        const Params quarterGrey = { { 0.25f, 0.25f, 0.25f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
        setParams(paramBytes, stride, kParamQuarterGrey, quarterGrey);
        const Params blueMid = { { 0.0f, 0.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.5f, 0.0f } };
        setParams(paramBytes, stride, kParamBlueMid, blueMid);
        const Params redMid = { { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.5f, 0.0f } };
        setParams(paramBytes, stride, kParamRedMid, redMid);
        const Params greenMid = { { 0.0f, 1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.5f, 0.0f } };
        setParams(paramBytes, stride, kParamGreenMid, greenMid);

        BufferDesc paramsDesc;
        paramsDesc.usage = BufferUsage::Uniform;
        paramsDesc.size = stride * kParamCount;
        paramsDesc.data = paramBytes;
        paramsDesc.update = BufferUpdate::Dynamic;
        const BufferHandle params = driver->createBuffer(paramsDesc);
        CHECK(quad.valid());
        CHECK(quadIndices.valid());
        CHECK(params.valid());

        const ShaderHandle flatVertex = makeShader(driver, flat_vert);
        const ShaderHandle flatFragment = makeShader(driver, flat_frag);

        PipelineDesc flatPipelineDesc;
        flatPipelineDesc.vertexShader = flatVertex;
        flatPipelineDesc.fragmentShader = flatFragment;
        flatPipelineDesc.vertexBuffers[0].stride = sizeof(float) * 2;
        flatPipelineDesc.vertexBufferCount = 1;
        flatPipelineDesc.attributeCount = 1;
        flatPipelineDesc.attributes[0].format = VertexFormat::Float2;
        flatPipelineDesc.uniformBlockCount = 1;
        flatPipelineDesc.uniformBlocks[0].name = "Params";
        flatPipelineDesc.uniformBlocks[0].slot = 2;
        const PipelineHandle flat = driver->createPipeline(flatPipelineDesc);
        flatPipelineDesc.depthTest = true;
        const PipelineHandle flatDepth = driver->createPipeline(flatPipelineDesc);
        flatPipelineDesc.depthTest = false;
        flatPipelineDesc.blend = true;
        flatPipelineDesc.srcColor = BlendFactor::SrcAlpha;
        flatPipelineDesc.dstColor = BlendFactor::OneMinusSrcAlpha;
        const PipelineHandle flatBlend = driver->createPipeline(flatPipelineDesc);
        CHECK(flat.valid());
        CHECK(flatDepth.valid());
        CHECK(flatBlend.valid());

        {
            const float shifted[16] = { 9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f, -1.0f,
                -1.0f, 0.0f, -1.0f, 0.0f, 1.0f, -1.0f, 1.0f };
            BufferDesc shiftedDesc;
            shiftedDesc.size = sizeof(shifted);
            shiftedDesc.data = shifted;
            const BufferHandle shiftedQuad = driver->createBuffer(shiftedDesc);
            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(RenderPassDesc());
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(flat);
            driver->bindVertexBuffer(0, shiftedQuad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexed(6, 0, 1, 4);
            driver->endRenderPass();
            if (driver->caps().baseVertex)
            {
                CHECK(messages == 0);
                CHECK(pixelIs(80, 120, 0, 255, 0));
                CHECK(pixelIs(240, 120, 0, 0, 0));
            }
            else
                CHECK(messages == 1);
            driver->endFrame();
            driver->present();
            messages = 0;
            driver->destroy(shiftedQuad);
        }

        {
            const ShaderHandle pushVertex = makeShader(driver, push_vert);
            const ShaderHandle pushFragment = makeShader(driver, push_frag);
            PipelineDesc pushDesc;
            pushDesc.vertexShader = pushVertex;
            pushDesc.fragmentShader = pushFragment;
            pushDesc.vertexBuffers[0].stride = sizeof(float) * 2;
            pushDesc.vertexBufferCount = 1;
            pushDesc.attributeCount = 1;
            pushDesc.attributes[0].format = VertexFormat::Float2;
            const PipelineHandle pushPipeline = driver->createPipeline(pushDesc);
            CHECK(pushPipeline.valid());
            struct FragmentPush
            {
                float red;
                std::int32_t green;
                std::uint32_t blue;
                std::uint32_t on;
            };
            const float right = 1.0f;
            const float left = 0.0f;
            const FragmentPush pink = { 1.0f, 127, 255, 1 };
            const FragmentPush red = { 1.0f, -1, 0, 1 };
            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(RenderPassDesc());
            driver->setPushConstants(0, &right, sizeof(right));
            driver->setPushConstants(4, &pink, sizeof(pink));
            driver->bindPipeline(pushPipeline);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexed(6, 0);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(flat);
            driver->drawIndexed(6, 0);
            driver->endRenderPass();
            CHECK(pixelIs(240, 120, 255, 128, 255));
            CHECK(pixelIs(80, 120, 0, 255, 0));
            driver->endFrame();
            driver->present();

            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(RenderPassDesc());
            driver->bindPipeline(pushPipeline);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexed(6, 0);
            driver->setPushConstants(0, &left, sizeof(left));
            driver->setPushConstants(4, &red, sizeof(red));
            driver->drawIndexed(6, 0);
            driver->endRenderPass();
            CHECK(pixelIs(240, 120, 255, 128, 255));
            CHECK(pixelIs(80, 120, 255, 0, 0));
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->setPushConstants(2, &left, sizeof(left));
            driver->setPushConstants(kMaxPushConstantSize, &left, sizeof(left));
            driver->setPushConstants(0, nullptr, 4);
            CHECK(messages == 3);
            messages = 0;
            driver->endFrame();
            driver->present();
            driver->destroy(pushPipeline);
            driver->destroy(pushFragment);
            driver->destroy(pushVertex);
        }

        checkBindless(driver, window, quad, quadIndices);
        if (driver->caps().compute) checkBufferAddresses(driver, window);
        if (driver->caps().compute) checkAddressUpdates(driver, window);
        if (driver->caps().compute) checkAddressStages(driver, window);
        if (driver->caps().compute) checkAddressForms(driver, window);
        if (driver->caps().compute) checkAddressThreads(driver, window);
        checkCommandLists(driver, window, quad, quadIndices);
        checkWorkerIndirect(driver, window, quad, quadIndices);
        checkListLimit(driver, window);
        checkMemoryUsage(driver);
        checkAliasing(driver, window);
        checkProvokingVertex(driver, window);
        checkSmallWrites(driver);
        checkWritesAfterCopies(driver);
        checkReplaceContents(driver);
        checkReplaceDraws(driver, window, flat);
        checkReadbackReuse(driver);
        checkDepthTextures(driver, window);
        checkPipelineExtras(driver, window);
        checkMeshShaders(driver, window, quad);
        checkRayQueries(driver, window);

        if (driver->caps().compute)
        {
            const ShaderHandle pushCompute = makeShader(driver, push_comp);
            ComputePipelineDesc pushDesc;
            pushDesc.shader = pushCompute;
            pushDesc.storageBufferCount = 1;
            pushDesc.storageBuffers[0].name = "Results";
            pushDesc.storageBuffers[0].slot = 0;
            const PipelineHandle pushPipeline = driver->createComputePipeline(pushDesc);
            BufferDesc resultsDesc;
            resultsDesc.usage = BufferUsage::Storage;
            resultsDesc.size = sizeof(std::uint32_t) * 4;
            const BufferHandle results = driver->createBuffer(resultsDesc);
            CHECK(pushPipeline.valid() && results.valid());
            const std::uint32_t first = 42;
            const std::int32_t second = -58;
            const float third = 2.5f;
            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->setPushConstants(0, &first, 4);
            driver->setPushConstants(4, &second, 4);
            driver->setPushConstants(8, &third, 4);
            driver->beginComputePass();
            driver->bindPipeline(pushPipeline);
            driver->bindStorageBuffer(0, results, 0, sizeof(std::uint32_t) * 4);
            driver->dispatch(1, 1, 1);
            driver->endComputePass();
            driver->endFrame();
            driver->present();
            std::uint32_t values[4] = {};
            CHECK(driver->readBuffer(results, 0, sizeof(values), values));
            CHECK(values[0] == 42 && values[1] == 42 && values[2] == 10 && values[3] == 7);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(results);
            driver->destroy(pushPipeline);
            driver->destroy(pushCompute);
        }

        {
            const ShaderHandle specVertex = makeShader(driver, spec_vert);
            const ShaderHandle specFragment = makeShader(driver, spec_frag);
            PipelineDesc specDesc;
            specDesc.vertexShader = specVertex;
            specDesc.fragmentShader = specFragment;
            specDesc.vertexBuffers[0].stride = sizeof(float) * 2;
            specDesc.vertexBufferCount = 1;
            specDesc.attributeCount = 1;
            specDesc.attributes[0].format = VertexFormat::Float2;
            const PipelineHandle plain = driver->createPipeline(specDesc);
            specDesc.specializationConstantCount = 5;
            SpecializationConstant* constants = specDesc.specializationConstants;
            for (std::uint32_t i = 0; i < 5; ++i) constants[i].id = i;
            constants[0].f = 1.0f;
            constants[1].f = 1.0f;
            constants[2].i = 127;
            constants[3].u = 255;
            constants[4].u = 1;
            const PipelineHandle pink = driver->createPipeline(specDesc);
            constants[0].f = 0.0f;
            constants[2].i = -1;
            constants[3].u = 0;
            constants[4].u = 7;
            const PipelineHandle red = driver->createPipeline(specDesc);
            CHECK(plain.valid() && pink.valid() && red.valid());
            messages = 0;
            for (int frame = 0; frame < 2; ++frame)
            {
                pump(window);
                driver->beginFrame();
                driver->beginRenderPass(RenderPassDesc());
                driver->bindVertexBuffer(0, quad, 0);
                driver->bindIndexBuffer(quadIndices);
                driver->bindPipeline(frame == 0 ? plain : red);
                driver->drawIndexed(6, 0);
                driver->bindPipeline(pink);
                driver->drawIndexed(6, 0);
                driver->endRenderPass();
                CHECK(pixelIs(240, 120, 255, 128, 255));
                if (frame == 0) CHECK(pixelIs(80, 120, 0, 255, 0));
                else
                    CHECK(pixelIs(80, 120, 255, 0, 0));
                driver->endFrame();
                driver->present();
            }
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            constants[4].id = 3;
            CHECK(!driver->createPipeline(specDesc).valid());
            constants[4].id = 4;
            specDesc.specializationConstantCount = kMaxSpecializationConstants + 1;
            CHECK(!driver->createPipeline(specDesc).valid());
            CHECK(messages == 2);
            messages = 0;
            driver->destroy(red);
            driver->destroy(pink);
            driver->destroy(plain);
            driver->destroy(specFragment);
            driver->destroy(specVertex);
        }

        if (driver->caps().compute)
        {
            const ShaderHandle specCompute = makeShader(driver, spec_comp);
            ComputePipelineDesc specDesc;
            specDesc.shader = specCompute;
            specDesc.storageBufferCount = 1;
            specDesc.storageBuffers[0].name = "Results";
            specDesc.storageBuffers[0].slot = 0;
            specDesc.specializationConstantCount = 5;
            SpecializationConstant* constants = specDesc.specializationConstants;
            constants[0].id = 1;
            constants[0].u = 8;
            constants[1].id = 2;
            constants[1].f = 2.5f;
            constants[2].id = 3;
            constants[2].i = -3;
            constants[3].id = 4;
            constants[3].u = 1;
            constants[4].id = 5;
            constants[4].u = 0x7F800000u;
            const PipelineHandle specPipeline = driver->createComputePipeline(specDesc);
            std::int32_t initial[9];
            for (std::int32_t& value: initial) value = -100;
            BufferDesc resultsDesc;
            resultsDesc.usage = BufferUsage::Storage;
            resultsDesc.size = sizeof(initial);
            resultsDesc.data = initial;
            const BufferHandle results = driver->createBuffer(resultsDesc);
            CHECK(specPipeline.valid() && results.valid());
            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginComputePass();
            driver->bindPipeline(specPipeline);
            driver->bindStorageBuffer(0, results, 0, sizeof(initial));
            driver->dispatch(1, 1, 1);
            driver->endComputePass();
            driver->endFrame();
            driver->present();
            std::int32_t values[9] = {};
            CHECK(driver->readBuffer(results, 0, sizeof(values), values));
            for (std::int32_t i = 0; i < 8; ++i)
                CHECK(values[i] == -(static_cast<std::int32_t>(i * 2.5f) - 3));
            CHECK(values[8] == 1);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(results);
            driver->destroy(specPipeline);
            driver->destroy(specCompute);
        }

        if (driver->caps().compute)
        {
            const ShaderHandle chainCompute = makeShader(driver, chain_comp);
            ComputePipelineDesc chainDesc;
            chainDesc.shader = chainCompute;
            chainDesc.storageBufferCount = 2;
            chainDesc.storageBuffers[0].name = "Source";
            chainDesc.storageBuffers[0].slot = 0;
            chainDesc.storageBuffers[1].name = "Target";
            chainDesc.storageBuffers[1].slot = 1;
            const PipelineHandle chainPipeline = driver->createComputePipeline(chainDesc);
            std::uint32_t start[64];
            for (std::uint32_t i = 0; i < 64; ++i) start[i] = i;
            const std::uint32_t ones[64] = { 1, 1, 1 };
            BufferDesc chainBufferDesc;
            chainBufferDesc.usage = BufferUsage::Storage;
            chainBufferDesc.size = sizeof(start);
            chainBufferDesc.data = start;
            const BufferHandle a = driver->createBuffer(chainBufferDesc);
            chainBufferDesc.data = ones;
            const BufferHandle e = driver->createBuffer(chainBufferDesc);
            chainBufferDesc.data = nullptr;
            const BufferHandle b = driver->createBuffer(chainBufferDesc);
            const BufferHandle c = driver->createBuffer(chainBufferDesc);
            const BufferHandle d = driver->createBuffer(chainBufferDesc);
            const BufferHandle f = driver->createBuffer(chainBufferDesc);
            CHECK(chainPipeline.valid() && a.valid() && b.valid() && c.valid() && d.valid() &&
                    e.valid() && f.valid());
            const auto step = [&](BufferHandle source, BufferHandle target, std::uint32_t add)
            {
                driver->bindStorageBuffer(0, source, 0, sizeof(start));
                driver->bindStorageBuffer(1, target, 0, sizeof(start));
                driver->setPushConstants(0, &add, sizeof(add));
            };
            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginComputePass();
            driver->bindPipeline(chainPipeline);
            step(a, b, 1);
            driver->dispatch(1, 1, 1);
            step(b, c, 10);
            driver->dispatch(1, 1, 1);
            step(a, b, 100);
            driver->dispatch(1, 1, 1);
            step(b, a, 1000);
            driver->dispatch(1, 1, 1);
            step(e, d, 0);
            driver->dispatch(1, 1, 1);
            step(a, f, 0);
            driver->dispatchIndirect(d, 0);
            driver->endComputePass();
            driver->endFrame();
            driver->present();
            std::uint32_t values[4][64] = {};
            CHECK(driver->readBuffer(a, 0, sizeof(start), values[0]));
            CHECK(driver->readBuffer(b, 0, sizeof(start), values[1]));
            CHECK(driver->readBuffer(c, 0, sizeof(start), values[2]));
            CHECK(driver->readBuffer(f, 0, sizeof(start), values[3]));
            bool chained = true;
            for (std::uint32_t i = 0; i < 64; ++i)
                chained = chained && values[0][i] == i + 1100 && values[1][i] == i + 100 &&
                          values[2][i] == i + 11 && values[3][i] == i + 1100;
            CHECK(chained);
            if (!chained)
                printf("chain %u %u %u %u\n", values[0][5], values[1][5], values[2][5],
                        values[3][5]);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginComputePass();
            driver->bindPipeline(chainPipeline);
            step(e, d, 0);
            driver->dispatchIndirect(d, 0);
            step(a, f, 7);
            driver->dispatch(1, 1, 1);
            driver->endComputePass();
            driver->endFrame();
            driver->present();
            CHECK(messages == (useD3D12 ? 1 : 0));
            if (messages != (useD3D12 ? 1 : 0)) printf("unexpected: %s\n", lastMessage);
            std::uint32_t added[64] = {};
            CHECK(driver->readBuffer(f, 0, sizeof(added), added));
            bool addedRight = true;
            for (std::uint32_t i = 0; i < 64; ++i) addedRight = addedRight && added[i] == i + 1107;
            CHECK(addedRight);
            for (const BufferHandle buffer: { a, b, c, d, e, f }) driver->destroy(buffer);
            driver->destroy(chainPipeline);
            driver->destroy(chainCompute);
        }

        {
            PipelineDesc twinDesc = flatPipelineDesc;
            twinDesc.blend = false;
            const PipelineHandle first = driver->createPipeline(twinDesc);
            twinDesc.cullMode = CullMode::Back;
            const PipelineHandle second = driver->createPipeline(twinDesc);
            CHECK(first.valid() && second.valid());
            driver->destroy(first);
            for (int round = 0; round < 2; ++round)
            {
                messages = 0;
                pump(window);
                driver->beginFrame();
                driver->beginRenderPass(RenderPassDesc());
                driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                driver->bindPipeline(round == 0 ? second : flat);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 0, 255, 0));
                driver->endFrame();
                driver->present();
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);
                driver->destroy(second);
            }
        }

        {
            TextureDesc targetDesc;
            targetDesc.width = 4;
            targetDesc.height = 4;
            targetDesc.usage = kTextureRenderTarget | kTextureSampled;
            const TextureHandle targetA = driver->createTexture(targetDesc);
            const TextureHandle targetB = driver->createTexture(targetDesc);
            PipelineDesc targetFlatDesc = flatPipelineDesc;
            targetFlatDesc.blend = false;
            targetFlatDesc.depthTest = false;
            targetFlatDesc.targets = TargetFormats();
            targetFlatDesc.targets.window = false;
            targetFlatDesc.targets.colorCount = 1;
            targetFlatDesc.targets.colors[0] = TextureFormat::RGBA8;
            const PipelineHandle targetFlat = driver->createPipeline(targetFlatDesc);
            CHECK(targetA.valid() && targetB.valid() && targetFlat.valid());

            RenderTarget readA;
            readA.texture = targetA;
            RenderTarget readB;
            readB.texture = targetB;
            Rect texel;
            texel.width = 1;
            texel.height = 1;
            unsigned char first[4] = {};
            unsigned char second[4] = {};

            for (int round = 0; round < 2; ++round)
            {
                BufferDesc changingDesc;
                changingDesc.usage = BufferUsage::Uniform;
                changingDesc.size = sizeof(Params);
                changingDesc.data = &green;
                changingDesc.update = BufferUpdate::Dynamic;
                const BufferHandle changing = driver->createBuffer(changingDesc);
                CHECK(changing.valid());
                messages = 0;
                pump(window);
                driver->beginFrame();
                RenderPassDesc targetPass;
                targetPass.colors[0].texture = targetA;
                targetPass.colorCount = 1;
                driver->beginRenderPass(targetPass);
                driver->bindUniformBuffer(2, changing, 0, sizeof(Params));
                driver->bindPipeline(targetFlat);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                if (round == 0) driver->updateBuffer(changing, 0, &red, sizeof(Params));
                else
                {
                    Params* value =
                            static_cast<Params*>(driver->mapBuffer(changing, 0, sizeof(Params)));
                    CHECK(value != nullptr);
                    if (value) *value = red;
                    driver->unmapBuffer(changing);
                }
                targetPass.colors[0].texture = targetB;
                driver->beginRenderPass(targetPass);
                driver->bindPipeline(targetFlat);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                driver->beginRenderPass(RenderPassDesc());
                driver->bindPipeline(flat);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 255, 0, 0));
                CHECK(driver->readPixels(readA, texel, first));
                CHECK(driver->readPixels(readB, texel, second));
                const bool updated =
                        first[0] == 0 && first[1] == 255 && second[0] == 255 && second[1] == 0;
                CHECK(updated);
                if (!updated)
                    printf("bound uniform update (round %d): first %d,%d,%d second %d,%d,%d\n",
                            round, first[0], first[1], first[2], second[0], second[1], second[2]);
                driver->endFrame();
                driver->present();
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);
                driver->destroy(changing);
            }
            driver->destroy(targetFlat);

            const float clockwise[6] = { -1.0f, -1.0f, -1.0f, 3.0f, 3.0f, -1.0f };
            BufferDesc clockwiseDesc;
            clockwiseDesc.size = sizeof(clockwise);
            clockwiseDesc.data = clockwise;
            const BufferHandle clockwiseTriangle = driver->createBuffer(clockwiseDesc);
            CHECK(clockwiseTriangle.valid());
            struct CullCase
            {
                CullMode cull;
                FrontFace front;
                bool clockwiseTriangle;
                bool visible;
            };
            const CullCase cullCases[] = {
                { CullMode::Back, FrontFace::CounterClockwise, false, true },
                { CullMode::Back, FrontFace::CounterClockwise, true, false },
                { CullMode::Front, FrontFace::CounterClockwise, true, true },
                { CullMode::Front, FrontFace::CounterClockwise, false, false },
                { CullMode::Back, FrontFace::Clockwise, true, true },
                { CullMode::Back, FrontFace::Clockwise, false, false },
                { CullMode::None, FrontFace::CounterClockwise, true, true },
            };
            for (int targetRound = 0; targetRound < 2; ++targetRound)
            {
                for (const CullCase& cullCase: cullCases)
                {
                    PipelineDesc cullDesc = flatPipelineDesc;
                    cullDesc.blend = false;
                    cullDesc.depthTest = false;
                    cullDesc.cullMode = cullCase.cull;
                    cullDesc.frontFace = cullCase.front;
                    if (targetRound == 1)
                    {
                        cullDesc.targets = TargetFormats();
                        cullDesc.targets.window = false;
                        cullDesc.targets.colorCount = 1;
                        cullDesc.targets.colors[0] = TextureFormat::RGBA8;
                    }
                    const PipelineHandle cullPipeline = driver->createPipeline(cullDesc);
                    CHECK(cullPipeline.valid());
                    messages = 0;
                    pump(window);
                    driver->beginFrame();
                    RenderPassDesc cullPass;
                    if (targetRound == 1)
                    {
                        cullPass.colors[0].texture = targetA;
                        cullPass.colorCount = 1;
                    }
                    driver->beginRenderPass(cullPass);
                    driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                    driver->bindPipeline(cullPipeline);
                    driver->bindVertexBuffer(0,
                            cullCase.clockwiseTriangle ? clockwiseTriangle : buffer, 0);
                    driver->draw(3, 0);
                    driver->endRenderPass();
                    if (targetRound == 0)
                        CHECK(pixelIs(160, 120, 0, cullCase.visible ? 255 : 0, 0));
                    else
                    {
                        unsigned char value[4] = {};
                        CHECK(driver->readPixels(readA, texel, value));
                        const bool shown = value[1] == 255 && value[0] == 0;
                        const bool hidden = value[1] == 0 && value[0] == 0;
                        CHECK(cullCase.visible ? shown : hidden);
                        if (!(cullCase.visible ? shown : hidden))
                            printf("cull %d front %d clockwise %d on a target: %d,%d,%d\n",
                                    static_cast<int>(cullCase.cull),
                                    static_cast<int>(cullCase.front), cullCase.clockwiseTriangle,
                                    value[0], value[1], value[2]);
                    }
                    driver->endFrame();
                    driver->present();
                    CHECK(messages == 0);
                    if (messages) printf("unexpected: %s\n", lastMessage);
                    driver->destroy(cullPipeline);
                }
            }
            driver->destroy(clockwiseTriangle);
            driver->destroy(targetA);
            driver->destroy(targetB);
        }

        {
            const float victimData[12] = { -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f, -1.0f, -1.0f,
                3.0f, -1.0f, -1.0f, 3.0f };
            messages = 0;
            for (int round = 0; round < 3; ++round)
            {
                BufferDesc victimDesc;
                victimDesc.size = sizeof(kCoveringTriangle);
                victimDesc.data = kCoveringTriangle;
                const BufferHandle victim = driver->createBuffer(victimDesc);
                BufferDesc victimUniformDesc;
                victimUniformDesc.usage = BufferUsage::Uniform;
                victimUniformDesc.size = sizeof(Params);
                victimUniformDesc.data = &red;
                const BufferHandle victimUniform = driver->createBuffer(victimUniformDesc);
                pump(window);
                driver->beginFrame();
                driver->beginRenderPass(RenderPassDesc());
                driver->bindUniformBuffer(2, victimUniform, 0, sizeof(Params));
                driver->bindPipeline(flat);
                driver->bindVertexBuffer(0, victim, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                driver->destroy(victim);
                driver->destroy(victimUniform);
                BufferDesc heirDesc;
                heirDesc.size = sizeof(victimData);
                heirDesc.data = victimData;
                const BufferHandle heir = driver->createBuffer(heirDesc);
                victimUniformDesc.data = &green;
                const BufferHandle heirUniform = driver->createBuffer(victimUniformDesc);
                CHECK(heir.valid() && heirUniform.valid());
                driver->beginRenderPass(RenderPassDesc());
                driver->bindUniformBuffer(2, heirUniform, 0, sizeof(Params));
                driver->bindPipeline(flat);
                driver->bindVertexBuffer(0, heir, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                driver->endFrame();
                driver->present();
                for (int frame = 0; frame < 4; ++frame)
                {
                    pump(window);
                    driver->beginFrame();
                    driver->beginRenderPass(RenderPassDesc());
                    driver->bindUniformBuffer(2, heirUniform, 0, sizeof(Params));
                    driver->bindPipeline(flat);
                    driver->bindVertexBuffer(0, heir, 0);
                    driver->draw(3, 3);
                    driver->endRenderPass();
                    if (frame == 3) CHECK(pixelIs(160, 120, 0, 255, 0));
                    driver->endFrame();
                    driver->present();
                }
                driver->destroy(heir);
                driver->destroy(heirUniform);
            }
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            CHECK(!driver->deviceLost());

            static unsigned char bigData[1u << 20];
            static unsigned char bigBack[1u << 20];
            BufferDesc bigDesc;
            bigDesc.size = sizeof(bigData);
            bigDesc.update = BufferUpdate::Dynamic;
            const BufferHandle big = driver->createBuffer(bigDesc);
            CHECK(big.valid());
            pump(window);
            driver->beginFrame();
            for (int i = 0; i < 12; ++i)
            {
                memset(bigData, 0x10 + i, sizeof(bigData));
                driver->updateBuffer(big, 0, bigData, sizeof(bigData));
            }
            CHECK(driver->readBuffer(big, 0, sizeof(bigBack), bigBack));
            bool allLast = true;
            for (std::size_t i = 0; i < sizeof(bigBack); ++i)
                allLast = allLast && bigBack[i] == 0x1B;
            CHECK(allLast);
            driver->endFrame();
            driver->present();
            unsigned char* head = static_cast<unsigned char*>(driver->mapBuffer(big, 0, 16));
            CHECK(head != nullptr);
            if (head) memset(head, 0x5A, 16);
            driver->unmapBuffer(big);
            CHECK(driver->readBuffer(big, 0, 32, bigBack));
            bool mapped = true;
            for (int i = 0; i < 16; ++i) mapped = mapped && bigBack[i] == 0x5A;
            for (int i = 16; i < 32; ++i) mapped = mapped && bigBack[i] == 0x1B;
            CHECK(mapped);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(big);
        }

        if (!skipIf(!driver->caps().baseVertex || !driver->caps().baseInstance,
                    "base vertex and base instance in shaders",
                    "the backend has no base vertex or instance"))
        {
            const ShaderHandle probeVertex = makeShader(driver, index_probe_vert);
            const ShaderHandle probeFragment = makeShader(driver, instanced_frag);
            PipelineDesc probeDesc;
            probeDesc.vertexShader = probeVertex;
            probeDesc.fragmentShader = probeFragment;
            probeDesc.vertexBuffers[0].stride = sizeof(float) * 2;
            probeDesc.vertexBufferCount = 1;
            probeDesc.attributeCount = 1;
            probeDesc.attributes[0].format = VertexFormat::Float2;
            const PipelineHandle probe = driver->createPipeline(probeDesc);
            CHECK(probe.valid());
            float probeVertices[24];
            for (int i = 0; i < 4; ++i)
                memcpy(probeVertices + i * 6, kCoveringTriangle, sizeof(kCoveringTriangle));
            BufferDesc probeBufferDesc;
            probeBufferDesc.size = sizeof(probeVertices);
            probeBufferDesc.data = probeVertices;
            const BufferHandle probeBuffer = driver->createBuffer(probeBufferDesc);
            const std::uint16_t probeIndexData[3] = { 0, 1, 2 };
            BufferDesc probeIndexDesc;
            probeIndexDesc.usage = BufferUsage::Index;
            probeIndexDesc.size = sizeof(probeIndexData);
            probeIndexDesc.data = probeIndexData;
            const BufferHandle probeIndices = driver->createBuffer(probeIndexDesc);
            CHECK(probeBuffer.valid() && probeIndices.valid());
            BufferHandle probeDrawArguments;
            BufferHandle probeIndexedArguments;
            if (driver->caps().indirectDraw)
            {
                DrawIndirectCommand drawArguments;
                drawArguments.vertexCount = 3;
                drawArguments.instanceCount = 2;
                drawArguments.firstVertex = 6;
                drawArguments.firstInstance = 1;
                BufferDesc drawArgumentsDesc;
                drawArgumentsDesc.usage = BufferUsage::Indirect;
                drawArgumentsDesc.size = sizeof(drawArguments);
                drawArgumentsDesc.data = &drawArguments;
                probeDrawArguments = driver->createBuffer(drawArgumentsDesc);
                DrawIndexedIndirectCommand indexedArguments;
                indexedArguments.indexCount = 3;
                indexedArguments.instanceCount = 2;
                indexedArguments.baseVertex = 9;
                indexedArguments.firstInstance = 3;
                BufferDesc indexedArgumentsDesc;
                indexedArgumentsDesc.usage = BufferUsage::Indirect;
                indexedArgumentsDesc.size = sizeof(indexedArguments);
                indexedArgumentsDesc.data = &indexedArguments;
                probeIndexedArguments = driver->createBuffer(indexedArgumentsDesc);
                CHECK(probeDrawArguments.valid() && probeIndexedArguments.valid());
            }
            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(RenderPassDesc());
            driver->bindPipeline(probe);
            driver->bindVertexBuffer(0, probeBuffer, 0);
            driver->draw(3, 6, 2, 1);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 80, 80, 0));
            driver->beginRenderPass(RenderPassDesc());
            driver->bindPipeline(probe);
            driver->bindVertexBuffer(0, probeBuffer, 0);
            driver->bindIndexBuffer(probeIndices);
            driver->drawIndexed(3, 0, 2, 9, 3);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 120, 160, 0));
            driver->beginRenderPass(RenderPassDesc());
            driver->bindPipeline(probe);
            driver->bindVertexBuffer(0, probeBuffer, 0);
            driver->draw(3, 3);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 40, 0, 0));
            if (driver->caps().indirectDraw)
            {
                driver->beginRenderPass(RenderPassDesc());
                driver->bindPipeline(probe);
                driver->bindVertexBuffer(0, probeBuffer, 0);
                driver->drawIndirect(probeDrawArguments, 0, 1);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 80, 80, 0));
                driver->beginRenderPass(RenderPassDesc());
                driver->bindPipeline(probe);
                driver->bindVertexBuffer(0, probeBuffer, 0);
                driver->bindIndexBuffer(probeIndices);
                driver->drawIndexedIndirect(probeIndexedArguments, 0, 1);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 120, 160, 0));
            }
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            if (driver->caps().indirectDraw)
            {
                const float left[6] = { -0.9f, -0.9f, -0.1f, -0.9f, -0.5f, 0.9f };
                const float right[6] = { 0.1f, -0.9f, 0.9f, -0.9f, 0.5f, 0.9f };
                float pairVertices[24];
                memcpy(pairVertices, left, sizeof(left));
                memcpy(pairVertices + 6, right, sizeof(right));
                memcpy(pairVertices + 12, left, sizeof(left));
                memcpy(pairVertices + 18, left, sizeof(left));
                BufferDesc pairBufferDesc;
                pairBufferDesc.size = sizeof(pairVertices);
                pairBufferDesc.data = pairVertices;
                const BufferHandle pairBuffer = driver->createBuffer(pairBufferDesc);
                const std::uint32_t strides[2] = { 0, 32 };
                BufferHandle pairDraws[2];
                BufferHandle pairIndexed[2];
                for (int variant = 0; variant < 2; ++variant)
                {
                    const std::uint32_t step = strides[variant] ? strides[variant] : 16;
                    unsigned char drawBytes[64] = {};
                    DrawIndirectCommand first;
                    first.vertexCount = 3;
                    first.instanceCount = 1;
                    first.firstVertex = 6;
                    first.firstInstance = 1;
                    DrawIndirectCommand second;
                    second.vertexCount = 3;
                    second.instanceCount = 2;
                    second.firstVertex = 3;
                    second.firstInstance = 3;
                    memcpy(drawBytes, &first, sizeof(first));
                    memcpy(drawBytes + step, &second, sizeof(second));
                    BufferDesc drawDesc;
                    drawDesc.usage = BufferUsage::Indirect;
                    drawDesc.size = step + sizeof(second);
                    drawDesc.data = drawBytes;
                    pairDraws[variant] = driver->createBuffer(drawDesc);
                    unsigned char indexedBytes[64] = {};
                    const std::uint32_t indexedStep = strides[variant] ? strides[variant] : 20;
                    DrawIndexedIndirectCommand firstIndexed;
                    firstIndexed.indexCount = 3;
                    firstIndexed.instanceCount = 1;
                    firstIndexed.baseVertex = 9;
                    firstIndexed.firstInstance = 1;
                    DrawIndexedIndirectCommand secondIndexed;
                    secondIndexed.indexCount = 3;
                    secondIndexed.instanceCount = 2;
                    secondIndexed.baseVertex = 3;
                    secondIndexed.firstInstance = 3;
                    memcpy(indexedBytes, &firstIndexed, sizeof(firstIndexed));
                    memcpy(indexedBytes + indexedStep, &secondIndexed, sizeof(secondIndexed));
                    BufferDesc indexedDesc;
                    indexedDesc.usage = BufferUsage::Indirect;
                    indexedDesc.size = indexedStep + sizeof(secondIndexed);
                    indexedDesc.data = indexedBytes;
                    pairIndexed[variant] = driver->createBuffer(indexedDesc);
                    CHECK(pairDraws[variant].valid() && pairIndexed[variant].valid());
                }
                messages = 0;
                pump(window);
                driver->beginFrame();
                for (int variant = 0; variant < 2; ++variant)
                {
                    driver->beginRenderPass(RenderPassDesc());
                    driver->bindPipeline(probe);
                    driver->bindVertexBuffer(0, pairBuffer, 0);
                    driver->drawIndirect(pairDraws[variant], 0, 2, strides[variant]);
                    driver->endRenderPass();
                    CHECK(pixelIs(80, 120, 80, 40, 0));
                    CHECK(pixelIs(240, 120, 40, 160, 0));
                    driver->beginRenderPass(RenderPassDesc());
                    driver->bindPipeline(probe);
                    driver->bindVertexBuffer(0, pairBuffer, 0);
                    driver->bindIndexBuffer(probeIndices);
                    driver->drawIndexedIndirect(pairIndexed[variant], 0, 2, strides[variant]);
                    driver->endRenderPass();
                    CHECK(pixelIs(80, 120, 120, 40, 0));
                    CHECK(pixelIs(240, 120, 40, 160, 0));
                }
                driver->endFrame();
                driver->present();
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);
                for (int variant = 0; variant < 2; ++variant)
                {
                    driver->destroy(pairDraws[variant]);
                    driver->destroy(pairIndexed[variant]);
                }
                driver->destroy(pairBuffer);
            }
            driver->destroy(probeDrawArguments);
            driver->destroy(probeIndexedArguments);
            driver->destroy(probe);
            driver->destroy(probeVertex);
            driver->destroy(probeFragment);
            driver->destroy(probeBuffer);
            driver->destroy(probeIndices);
        }

        RenderPassDesc black;
        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
        driver->bindPipeline(flat);
        driver->bindVertexBuffer(0, quad, 0);
        driver->bindIndexBuffer(quadIndices);
        driver->drawIndexed(12, 0);
        CHECK(messages == 1);
        messages = 0;
        driver->drawIndexed(6, 0);
        driver->endRenderPass();
        CHECK(pixelIs(80, 120, 0, 255, 0));
        CHECK(pixelIs(240, 120, 0, 0, 0));

        driver->beginRenderPass(keep(black));
        driver->bindUniformBuffer(2, params, kParamNearBlue * stride, sizeof(Params));
        driver->bindPipeline(flatDepth);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->bindUniformBuffer(2, params, kParamFarRed * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 255));

        driver->beginRenderPass(keep(black));
        driver->bindUniformBuffer(2, params, kParamBehindNear * stride, sizeof(Params));
        driver->bindPipeline(flat);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 255));

        driver->beginRenderPass(keep(black));
        driver->bindUniformBuffer(2, params, kParamBeyondFar * stride, sizeof(Params));
        driver->bindPipeline(flat);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 255));

        driver->beginRenderPass(keep(black));
        driver->bindUniformBuffer(2, params, kParamHalfWhite * stride, sizeof(Params));
        driver->bindPipeline(flatBlend);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 128, 128, 255, 2));

        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
        driver->bindPipeline(flat);
        driver->bindVertexBuffer(0, buffer, 0);

        Rect topLeft;
        topLeft.width = 160;
        topLeft.height = 120;
        driver->setScissor(topLeft);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(80, 180, 255, 0, 0));
        CHECK(pixelIs(80, 60, 0, 0, 0));
        CHECK(pixelIs(240, 180, 0, 0, 0));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(flat);
        driver->bindVertexBuffer(0, buffer, 0);
        Rect whole;
        whole.width = 320;
        whole.height = 240;
        driver->setScissor(whole);
        driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
        Viewport bottomRight;
        bottomRight.x = 160.0f;
        bottomRight.y = 120.0f;
        bottomRight.width = 160.0f;
        bottomRight.height = 120.0f;
        driver->setViewport(bottomRight);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(240, 60, 0, 255, 0));
        CHECK(pixelIs(80, 180, 255, 0, 0));
        CHECK(pixelIs(240, 180, 0, 0, 0));
        CHECK(pixelIs(80, 60, 0, 0, 0));

        driver->beginRenderPass(black);
        driver->endRenderPass();
        CHECK(pixelIs(80, 180, 0, 0, 0));
        CHECK(pixelIs(240, 60, 0, 0, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        BufferDesc instanceDesc;
        instanceDesc.size = sizeof(kInstances);
        instanceDesc.data = kInstances;
        const BufferHandle instanceBuffer = driver->createBuffer(instanceDesc);

        const ShaderHandle instancedVertex = makeShader(driver, instanced_vert);
        const ShaderHandle instancedFragment = makeShader(driver, instanced_frag);

        PipelineDesc instancedPipelineDesc;
        instancedPipelineDesc.vertexShader = instancedVertex;
        instancedPipelineDesc.fragmentShader = instancedFragment;
        instancedPipelineDesc.vertexBufferCount = 2;
        instancedPipelineDesc.vertexBuffers[0].stride = sizeof(float) * 2;
        instancedPipelineDesc.vertexBuffers[1].stride = sizeof(Instance);
        instancedPipelineDesc.vertexBuffers[1].step = VertexStep::Instance;
        instancedPipelineDesc.attributeCount = 3;
        instancedPipelineDesc.attributes[0].location = 0;
        instancedPipelineDesc.attributes[0].format = VertexFormat::Float2;
        instancedPipelineDesc.attributes[1].location = 1;
        instancedPipelineDesc.attributes[1].format = VertexFormat::Float4;
        instancedPipelineDesc.attributes[1].buffer = 1;
        instancedPipelineDesc.attributes[2].location = 2;
        instancedPipelineDesc.attributes[2].format = VertexFormat::UByte4Norm;
        instancedPipelineDesc.attributes[2].offset = sizeof(float) * 4;
        instancedPipelineDesc.attributes[2].buffer = 1;
        const PipelineHandle instanced = driver->createPipeline(instancedPipelineDesc);
        CHECK(instanceBuffer.valid());
        CHECK(instanced.valid());

        messages = 0;
        instancedPipelineDesc.attributes[2].buffer = 2;
        CHECK(!driver->createPipeline(instancedPipelineDesc).valid());
        CHECK(messages == 1);

        messages = 0;
        pump(window);
        driver->popDebugGroup();
        driver->beginFrame();
        driver->pushDebugGroup("instancing");
        driver->pushDebugGroup("two instances");
        driver->beginRenderPass(black);
        driver->bindPipeline(instanced);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindVertexBuffer(1, instanceBuffer, 0);
        driver->draw(3, 0, 2);
        driver->endRenderPass();
        driver->popDebugGroup();
        CHECK(pixelIs(64, 108, 255, 0, 0));
        CHECK(pixelIs(224, 108, 0, 0, 255));

        driver->beginRenderPass(black);
        driver->bindPipeline(instanced);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindVertexBuffer(1, instanceBuffer, sizeof(Instance));
        driver->draw(3, 0, 1);
        driver->endRenderPass();
        CHECK(pixelIs(224, 108, 0, 0, 255));
        CHECK(pixelIs(64, 108, 0, 0, 0));
        CHECK(messages == 0);

        driver->beginRenderPass(black);
        driver->bindPipeline(instanced);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindVertexBuffer(1, instanceBuffer, 0);
        driver->draw(3, 0, 1, 1);
        if (driver->caps().baseInstance)
        {
            CHECK(messages == 0);
            driver->draw(3, 0, 2, 1);
        }
        CHECK(messages == 1);
        messages = 0;
        driver->endRenderPass();
        if (driver->caps().baseInstance)
        {
            CHECK(pixelIs(224, 108, 0, 0, 255));
            CHECK(pixelIs(64, 108, 0, 0, 0));
        }

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(instanced);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindVertexBuffer(1, instanceBuffer, sizeof(Instance));
        driver->draw(3, 0, 2);
        CHECK(messages == 1);
        driver->endRenderPass();
        driver->endFrame();
        driver->present();

        driver->destroy(instanced);
        driver->destroy(instancedVertex);
        driver->destroy(instancedFragment);
        driver->destroy(instanceBuffer);

        const ShaderHandle noBufferVertex = makeShader(driver, no_buffer_vert);
        PipelineDesc noBufferPipelineDesc;
        noBufferPipelineDesc.vertexShader = noBufferVertex;
        noBufferPipelineDesc.fragmentShader = fragmentShader;
        const PipelineHandle noBuffer = driver->createPipeline(noBufferPipelineDesc);
        CHECK(noBuffer.valid());

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->draw(3, 0);
        CHECK(messages == 1);
        messages = 0;
        driver->bindPipeline(noBuffer);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));
        CHECK(pixelIs(2, 2, 255, 0, 0));
        CHECK(messages == 0);
        driver->beginRenderPass(keep(black));
        driver->bindPipeline(pipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(1000, 0);
        CHECK(messages == 1);
        messages = 0;
        driver->updateBuffer(params, 0, &green, sizeof(green));
        CHECK(messages == 1);
        messages = 0;
        driver->endRenderPass();
        driver->endFrame();
        driver->present();
        driver->updateBuffer(params, 0xFFFFFFF0u, &green, 0x20u);
        CHECK(messages == 1);
        driver->destroy(noBuffer);
        driver->destroy(noBufferVertex);

        TextureDesc textureDesc;
        textureDesc.width = 2;
        textureDesc.height = 2;
        textureDesc.data = kFourTexels;
        textureDesc.debugName = "test texture";
        const TextureHandle texture = driver->createTexture(textureDesc);
        CHECK(texture.valid());
        messages = 0;
        CHECK(!driver->createTexture(TextureDesc()).valid());
        CHECK(messages == 1);

        static unsigned char grey[16 * 16 * 4];
        TextureDesc mippedDesc;
        mippedDesc.width = 16;
        mippedDesc.height = 16;
        mippedDesc.mipLevels = 0;
        mippedDesc.data = grey;
        mippedDesc.generateMipmaps = true;
        const TextureHandle mipped = driver->createTexture(mippedDesc);
        CHECK(mipped.valid());

        SamplerDesc samplerDesc;
        samplerDesc.minFilter = Filter::Nearest;
        samplerDesc.magFilter = Filter::Nearest;
        samplerDesc.mipFilter = MipFilter::None;
        samplerDesc.addressU = AddressMode::ClampToEdge;
        samplerDesc.addressV = AddressMode::ClampToEdge;
        const SamplerHandle nearest = driver->createSampler(samplerDesc);
        CHECK(nearest.valid());

        const ShaderHandle texturedVertex = makeShader(driver, textured_vert);
        const ShaderHandle texturedFragment = makeShader(driver, textured_frag);

        PipelineDesc texturedPipelineDesc;
        texturedPipelineDesc.vertexShader = texturedVertex;
        texturedPipelineDesc.fragmentShader = texturedFragment;
        texturedPipelineDesc.vertexBuffers[0].stride = sizeof(float) * 2;
        texturedPipelineDesc.vertexBufferCount = 1;
        texturedPipelineDesc.attributeCount = 1;
        texturedPipelineDesc.attributes[0].format = VertexFormat::Float2;
        texturedPipelineDesc.textureCount = 1;
        texturedPipelineDesc.textures[0].name = "uTexture";
        texturedPipelineDesc.textures[0].slot = 3;
        const PipelineHandle textured = driver->createPipeline(texturedPipelineDesc);
        CHECK(textured.valid());

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindPipeline(textured);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, texture, nearest);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(80, 60, 255, 0, 0));
        CHECK(pixelIs(240, 60, 0, 255, 0));
        CHECK(pixelIs(80, 180, 0, 0, 255));
        CHECK(pixelIs(240, 180, 255, 255, 255));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        pump(window);
        driver->beginFrame();
        driver->bindTexture(3, texture, nearest);
        driver->beginRenderPass(black);
        driver->endRenderPass();
        driver->beginRenderPass(black);
        driver->bindPipeline(textured);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(80, 60, 255, 0, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        {
            const ShaderHandle unitZeroFragment = makeShader(driver, unit_zero_frag);
            PipelineDesc unitZeroDesc = texturedPipelineDesc;
            unitZeroDesc.fragmentShader = unitZeroFragment;
            unitZeroDesc.textures[0].slot = 0;
            const PipelineHandle unitZero = driver->createPipeline(unitZeroDesc);
            const std::uint8_t blackTexel[4] = { 0, 0, 0, 255 };
            TextureDesc blackDesc;
            blackDesc.width = 1;
            blackDesc.height = 1;
            blackDesc.data = blackTexel;
            messages = 0;
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindPipeline(unitZero);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(0, texture, nearest);
            const TextureHandle created = driver->createTexture(blackDesc);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(80, 60, 255, 0, 0));
            driver->endFrame();
            driver->present();
            CHECK(created.valid());
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(created);
            driver->destroy(unitZero);
            driver->destroy(unitZeroFragment);
        }

        {
            const TextureHandle edited = driver->createTexture(textureDesc);
            const TextureHandle bystander = driver->createTexture(textureDesc);
            CHECK(edited.valid());
            CHECK(bystander.valid());

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindPipeline(textured);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(0, edited, nearest);
            driver->bindTexture(3, bystander, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();

            driver->updateTexture(edited, 0, 0, kBlueTexels);

            driver->beginRenderPass(black);
            driver->bindPipeline(textured);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, bystander, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(80, 60, 255, 0, 0));

            driver->beginRenderPass(black);
            driver->bindPipeline(textured);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, edited, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(80, 60, 0, 0, 255));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            driver->destroy(bystander);
            driver->destroy(edited);
        }

        {
            const TextureHandle kept = driver->createTexture(textureDesc);
            TextureHandle reused = driver->createTexture(textureDesc);
            CHECK(kept.valid() && reused.valid());
            messages = 0;
            for (std::uint32_t round = 0; round < 2; ++round)
            {
                for (std::uint32_t frame = 0; frame < 4; ++frame)
                {
                    pump(window);
                    driver->beginFrame();
                    driver->beginRenderPass(black);
                    driver->bindPipeline(textured);
                    driver->bindVertexBuffer(0, buffer, 0);
                    driver->bindTexture(3, kept, nearest);
                    driver->draw(3, 0);
                    driver->bindTexture(3, reused, nearest);
                    driver->draw(3, 0);
                    driver->endRenderPass();
                    if (frame == 3) CHECK(pixelIs(80, 60, round ? 0 : 255, 0, round ? 255 : 0));
                    driver->endFrame();
                    driver->present();
                }
                driver->destroy(reused);
                reused = driver->createTexture(textureDesc);
                CHECK(reused.valid());
                driver->updateTexture(reused, 0, 0, kBlueTexels);
            }
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(reused);
            driver->destroy(kept);
        }

        {
            TextureDesc chainDesc;
            chainDesc.width = 8;
            chainDesc.height = 8;
            chainDesc.mipLevels = 2;
            chainDesc.usage = kTextureRenderTarget | kTextureSampled;
            const TextureHandle chain = driver->createTexture(chainDesc);
            PipelineDesc downDesc = texturedPipelineDesc;
            downDesc.depthTest = false;
            downDesc.targets = TargetFormats();
            downDesc.targets.window = false;
            downDesc.targets.colorCount = 1;
            downDesc.targets.colors[0] = TextureFormat::RGBA8;
            const PipelineHandle down = driver->createPipeline(downDesc);
            CHECK(chain.valid() && down.valid());

            RenderPassDesc top;
            top.colors[0].texture = chain;
            top.colorCount = 1;
            top.clearColor[0] = 1.0f;
            top.clearColor[1] = 0.0f;
            top.clearColor[2] = 0.0f;
            RenderPassDesc next;
            next.colors[0].texture = chain;
            next.colors[0].mip = 1;
            next.colorCount = 1;

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(top);
            driver->endRenderPass();
            driver->beginRenderPass(next);
            driver->bindPipeline(down);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTextureMip(3, chain, 0, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            driver->beginRenderPass(black);
            driver->bindPipeline(textured);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTextureMip(3, chain, 1, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 0, 0));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            driver->destroy(down);
            driver->destroy(chain);
        }

        {
            const std::uint32_t side = 2048;
            ct::Vector<unsigned char> texels;
            texels.resize(static_cast<size_t>(side) * side * 4);
            TextureDesc largeDesc;
            largeDesc.width = side;
            largeDesc.height = side;
            TextureHandle large[5];
            messages = 0;
            for (int t = 0; t < 5; ++t)
            {
                for (size_t i = 0; i < texels.size(); i += 4)
                {
                    texels[i] = static_cast<unsigned char>(40 * (t + 1));
                    texels[i + 1] = static_cast<unsigned char>(200 - 30 * t);
                    texels[i + 2] = static_cast<unsigned char>(10 * t);
                    texels[i + 3] = 255;
                }
                largeDesc.data = texels.data();
                large[t] = driver->createTexture(largeDesc);
                CHECK(large[t].valid());
            }
            pump(window);
            driver->beginFrame();
            for (int t = 0; t < 5; ++t)
            {
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, large[t], nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 40 * (t + 1), 200 - 30 * t, 10 * t));
            }
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            for (int t = 0; t < 5; ++t) driver->destroy(large[t]);
        }

        if (driver->caps().floatColorTargets)
        {
            TextureDesc hdrDesc;
            hdrDesc.format = TextureFormat::RGBA16F;
            hdrDesc.width = 64;
            hdrDesc.height = 64;
            hdrDesc.usage = kTextureSampled | kTextureRenderTarget;
            const TextureHandle hdr = driver->createTexture(hdrDesc);
            hdrDesc.format = TextureFormat::Depth32F;
            hdrDesc.usage = kTextureRenderTarget;
            const TextureHandle hdrDepth = driver->createTexture(hdrDesc);
            CHECK(hdr.valid());
            CHECK(hdrDepth.valid());

            const ShaderHandle scaledFragment = makeShader(driver, scaled_frag);
            texturedPipelineDesc.fragmentShader = scaledFragment;
            const PipelineHandle scaled = driver->createPipeline(texturedPipelineDesc);
            texturedPipelineDesc.fragmentShader = texturedFragment;
            CHECK(scaled.valid());

            flatPipelineDesc.blend = false;
            flatPipelineDesc.depthTest = true;
            flatPipelineDesc.targets.window = false;
            flatPipelineDesc.targets.colorCount = 1;
            flatPipelineDesc.targets.colors[0] = TextureFormat::RGBA16F;
            flatPipelineDesc.targets.depth = TextureFormat::Depth32F;
            const PipelineHandle flatHdr = driver->createPipeline(flatPipelineDesc);
            CHECK(flatHdr.valid());

            RenderPassDesc offscreen;
            offscreen.colors[0].texture = hdr;
            offscreen.colorCount = 1;
            offscreen.depth.texture = hdrDepth;
            offscreen.depthStore = StoreOp::Discard;

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(offscreen);
            driver->bindUniformBuffer(2, params, kParamNearBright * stride, sizeof(Params));
            driver->bindPipeline(flatHdr);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->draw(3, 0);
            driver->bindUniformBuffer(2, params, kParamFarGreen * stride, sizeof(Params));
            driver->draw(3, 0);
            driver->endRenderPass();

            driver->beginRenderPass(black);
            driver->bindPipeline(scaled);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, hdr, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 128, 32, 2));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            driver->destroy(flatHdr);
            driver->destroy(scaled);
            driver->destroy(scaledFragment);
            driver->destroy(hdrDepth);
            driver->destroy(hdr);
        }

        TextureDesc srgbDesc;
        srgbDesc.format = TextureFormat::RGBA8Srgb;
        srgbDesc.width = 16;
        srgbDesc.height = 16;
        srgbDesc.usage = kTextureSampled | kTextureRenderTarget;
        const TextureHandle srgbTarget = driver->createTexture(srgbDesc);
        srgbDesc.format = TextureFormat::RGB10A2;
        const TextureHandle tenBitTarget = driver->createTexture(srgbDesc);
        CHECK(srgbTarget.valid());
        CHECK(tenBitTarget.valid());

        flatPipelineDesc.blend = false;
        flatPipelineDesc.depthTest = false;
        flatPipelineDesc.targets.window = false;
        flatPipelineDesc.targets.colorCount = 1;
        flatPipelineDesc.targets.colors[0] = TextureFormat::RGBA8Srgb;
        flatPipelineDesc.targets.depth = TextureFormat::None;
        const PipelineHandle flatSrgb = driver->createPipeline(flatPipelineDesc);
        flatPipelineDesc.targets.colors[0] = TextureFormat::RGB10A2;
        const PipelineHandle flatTenBit = driver->createPipeline(flatPipelineDesc);
        CHECK(flatSrgb.valid());
        CHECK(flatTenBit.valid());

        RenderPassDesc srgbPass;
        srgbPass.colors[0].texture = srgbTarget;
        srgbPass.colorCount = 1;
        RenderPassDesc tenBitPass;
        tenBitPass.colors[0].texture = tenBitTarget;
        tenBitPass.colorCount = 1;

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(srgbPass);
        driver->bindUniformBuffer(2, params, kParamHalf * stride, sizeof(Params));
        driver->bindPipeline(flatSrgb);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        driver->beginRenderPass(tenBitPass);
        driver->bindUniformBuffer(2, params, kParamHalf * stride, sizeof(Params));
        driver->bindPipeline(flatTenBit);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
        driver->bindPipeline(flat);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        CHECK(messages == 1);
        messages = 0;
        driver->endRenderPass();

        driver->beginRenderPass(black);
        driver->bindPipeline(textured);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, srgbTarget, nearest);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 128, 128, 128, 2));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(textured);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, tenBitTarget, nearest);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 128, 128, 128, 2));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);
        driver->destroy(flatTenBit);
        driver->destroy(flatSrgb);
        driver->destroy(tenBitTarget);
        driver->destroy(srgbTarget);

        TextureDesc targetDesc;
        targetDesc.width = 32;
        targetDesc.height = 32;
        targetDesc.usage = kTextureSampled | kTextureRenderTarget;
        const TextureHandle first = driver->createTexture(targetDesc);
        const TextureHandle second = driver->createTexture(targetDesc);
        CHECK(first.valid());
        CHECK(second.valid());

        const ShaderHandle twoTargetsFragment = makeShader(driver, two_targets_frag);
        PipelineDesc twoTargetsPipelineDesc;
        twoTargetsPipelineDesc.vertexShader = vertexShader;
        twoTargetsPipelineDesc.fragmentShader = twoTargetsFragment;
        twoTargetsPipelineDesc.vertexBuffers[0].stride = sizeof(float) * 2;
        twoTargetsPipelineDesc.vertexBufferCount = 1;
        twoTargetsPipelineDesc.attributeCount = 1;
        twoTargetsPipelineDesc.attributes[0].format = VertexFormat::Float2;
        twoTargetsPipelineDesc.targets.window = false;
        twoTargetsPipelineDesc.targets.colorCount = 2;
        twoTargetsPipelineDesc.targets.colors[0] = TextureFormat::RGBA8;
        twoTargetsPipelineDesc.targets.colors[1] = TextureFormat::RGBA8;
        const PipelineHandle twoTargets = driver->createPipeline(twoTargetsPipelineDesc);
        CHECK(twoTargets.valid());

        RenderPassDesc twoTargetsPass;
        twoTargetsPass.colors[0].texture = first;
        twoTargetsPass.colors[1].texture = second;
        twoTargetsPass.colorCount = 2;

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(twoTargetsPass);
        driver->bindPipeline(twoTargets);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();

        driver->beginRenderPass(black);
        driver->bindPipeline(textured);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, first, nearest);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(textured);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, second, nearest);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 255, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        messages = 0;
        RenderPassDesc invalidPass;
        invalidPass.colors[0].texture = texture;
        invalidPass.colorCount = 1;
        driver->beginRenderPass(invalidPass);
        driver->endRenderPass();
        CHECK(messages == 1);

        CHECK(driver->caps().maxAnisotropy >= 1.0f);
        SamplerDesc anisotropicDesc;
        anisotropicDesc.maxAnisotropy = 4.0f;
        const SamplerHandle anisotropic = driver->createSampler(anisotropicDesc);
        CHECK(anisotropic.valid());

        const ShaderHandle arrayFragment = makeShader(driver, array_frag);
        const ShaderHandle cubeFragment = makeShader(driver, cube_frag);
        const ShaderHandle volumeFragment = makeShader(driver, volume_frag);
        const ShaderHandle lodFragment = makeShader(driver, lod_frag);

        texturedPipelineDesc.uniformBlockCount = 1;
        texturedPipelineDesc.uniformBlocks[0].name = "Params";
        texturedPipelineDesc.uniformBlocks[0].slot = 2;
        texturedPipelineDesc.fragmentShader = arrayFragment;
        const PipelineHandle arrayPipeline = driver->createPipeline(texturedPipelineDesc);
        texturedPipelineDesc.fragmentShader = cubeFragment;
        const PipelineHandle cubePipeline = driver->createPipeline(texturedPipelineDesc);
        texturedPipelineDesc.fragmentShader = volumeFragment;
        const PipelineHandle volumePipeline = driver->createPipeline(texturedPipelineDesc);
        texturedPipelineDesc.fragmentShader = lodFragment;
        const PipelineHandle lodPipeline = driver->createPipeline(texturedPipelineDesc);
        CHECK(arrayPipeline.valid());
        CHECK(cubePipeline.valid());
        CHECK(volumePipeline.valid());
        CHECK(lodPipeline.valid());

        SamplerDesc volumeSamplerDesc;
        volumeSamplerDesc.minFilter = Filter::Nearest;
        volumeSamplerDesc.magFilter = Filter::Nearest;
        volumeSamplerDesc.mipFilter = MipFilter::None;
        volumeSamplerDesc.addressU = AddressMode::ClampToEdge;
        volumeSamplerDesc.addressV = AddressMode::ClampToEdge;
        volumeSamplerDesc.addressW = AddressMode::ClampToEdge;
        const SamplerHandle volumeSampler = driver->createSampler(volumeSamplerDesc);
        SamplerDesc lodSamplerDesc = volumeSamplerDesc;
        lodSamplerDesc.mipFilter = MipFilter::Nearest;
        const SamplerHandle lodSampler = driver->createSampler(lodSamplerDesc);
        CHECK(volumeSampler.valid());
        CHECK(lodSampler.valid());

        unsigned char arrayTexels[32];
        for (int i = 0; i < 8; ++i)
        {
            const unsigned char color[4] = { static_cast<unsigned char>(i < 4 ? 255 : 0),
                static_cast<unsigned char>(i < 4 ? 0 : 255), 0, 255 };
            memcpy(arrayTexels + i * 4, color, 4);
        }
        TextureDesc arrayDesc;
        arrayDesc.type = TextureType::Texture2DArray;
        arrayDesc.width = 2;
        arrayDesc.height = 2;
        arrayDesc.depth = 2;
        arrayDesc.data = arrayTexels;
        const TextureHandle arrayTexture = driver->createTexture(arrayDesc);
        CHECK(arrayTexture.valid());

        static const unsigned char faceColors[6][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 },
            { 255, 255, 0 }, { 0, 255, 255 }, { 255, 0, 255 } };
        unsigned char cubeTexels[96];
        for (int i = 0; i < 24; ++i)
        {
            const unsigned char* face = faceColors[i / 4];
            const unsigned char color[4] = { face[0], face[1], face[2], 255 };
            memcpy(cubeTexels + i * 4, color, 4);
        }
        TextureDesc cubeDesc;
        cubeDesc.type = TextureType::TextureCube;
        cubeDesc.width = 2;
        cubeDesc.height = 2;
        cubeDesc.data = cubeTexels;
        const TextureHandle cubeTexture = driver->createTexture(cubeDesc);
        CHECK(cubeTexture.valid());

        unsigned char volumeTexels[32];
        for (int i = 0; i < 8; ++i)
        {
            const unsigned char color[4] = { static_cast<unsigned char>(i < 4 ? 255 : 0), 0,
                static_cast<unsigned char>(i < 4 ? 0 : 255), 255 };
            memcpy(volumeTexels + i * 4, color, 4);
        }
        TextureDesc volumeDesc;
        volumeDesc.type = TextureType::Texture3D;
        volumeDesc.width = 2;
        volumeDesc.height = 2;
        volumeDesc.depth = 2;
        volumeDesc.data = volumeTexels;
        const TextureHandle volumeTexture = driver->createTexture(volumeDesc);
        CHECK(volumeTexture.valid());

        unsigned char redTexels[16];
        for (int i = 0; i < 4; ++i)
        {
            const unsigned char color[4] = { 255, 0, 0, 255 };
            memcpy(redTexels + i * 4, color, 4);
        }
        TextureDesc explicitDesc;
        explicitDesc.width = 2;
        explicitDesc.height = 2;
        explicitDesc.mipLevels = 0;
        explicitDesc.data = redTexels;
        const TextureHandle explicitMips = driver->createTexture(explicitDesc);
        CHECK(explicitMips.valid());

        TextureDesc layersDesc;
        layersDesc.type = TextureType::Texture2DArray;
        layersDesc.width = 4;
        layersDesc.height = 4;
        layersDesc.depth = 2;
        layersDesc.usage = kTextureSampled | kTextureRenderTarget;
        const TextureHandle layers = driver->createTexture(layersDesc);
        CHECK(layers.valid());

        TextureDesc mipTargetDesc;
        mipTargetDesc.width = 4;
        mipTargetDesc.height = 4;
        mipTargetDesc.mipLevels = 0;
        mipTargetDesc.usage = kTextureSampled | kTextureRenderTarget;
        const TextureHandle mipTarget = driver->createTexture(mipTargetDesc);
        CHECK(mipTarget.valid());

        flatPipelineDesc.blend = false;
        flatPipelineDesc.depthTest = false;
        flatPipelineDesc.targets.window = false;
        flatPipelineDesc.targets.colorCount = 1;
        flatPipelineDesc.targets.colors[0] = TextureFormat::RGBA8;
        flatPipelineDesc.targets.depth = TextureFormat::None;
        const PipelineHandle flatLayer = driver->createPipeline(flatPipelineDesc);
        CHECK(flatLayer.valid());

        RenderPassDesc layerZeroPass;
        layerZeroPass.colors[0].texture = layers;
        layerZeroPass.colors[0].layer = 0;
        layerZeroPass.colorCount = 1;
        layerZeroPass.clearColor[0] = 0.0f;
        layerZeroPass.clearColor[2] = 1.0f;
        RenderPassDesc layerOnePass;
        layerOnePass.colors[0].texture = layers;
        layerOnePass.colors[0].layer = 1;
        layerOnePass.colorCount = 1;
        RenderPassDesc mipPass;
        mipPass.colors[0].texture = mipTarget;
        mipPass.colors[0].mip = 1;
        mipPass.colorCount = 1;
        mipPass.clearColor[0] = 1.0f;

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindPipeline(arrayPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, arrayTexture, nearest);
        driver->bindUniformBuffer(2, params, kParamSliceZero * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(arrayPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, arrayTexture, nearest);
        driver->bindUniformBuffer(2, params, kParamSliceOne * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 255, 0));

        driver->updateTexture(arrayTexture, 0, 1, kBlueTexels);
        driver->beginRenderPass(black);
        driver->bindPipeline(arrayPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, arrayTexture, nearest);
        driver->bindUniformBuffer(2, params, kParamSliceOne * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 255));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(arrayPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, arrayTexture, nearest);
        driver->bindUniformBuffer(2, params, kParamSliceZero * stride, sizeof(Params));
        driver->draw(3, 0);
        messages = 0;
        driver->updateTexture(arrayTexture, 0, 1, kBlueTexels);
        CHECK(messages == 1);
        messages = 0;
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));

        driver->beginRenderPass(black);
        driver->bindPipeline(cubePipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, cubeTexture, nearest);
        driver->bindUniformBuffer(2, params, kParamCubePositiveX * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(cubePipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, cubeTexture, nearest);
        driver->bindUniformBuffer(2, params, kParamCubeNegativeY * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 255, 0));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(cubePipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, cubeTexture, nearest);
        driver->bindUniformBuffer(2, params, kParamCubeNegativeZ * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 255));

        SamplerDesc seamlessDesc;
        seamlessDesc.mipFilter = MipFilter::None;
        seamlessDesc.addressU = AddressMode::ClampToEdge;
        seamlessDesc.addressV = AddressMode::ClampToEdge;
        seamlessDesc.addressW = AddressMode::ClampToEdge;
        const SamplerHandle seamless = driver->createSampler(seamlessDesc);
        CHECK(seamless.valid());
        driver->beginRenderPass(black);
        driver->bindPipeline(cubePipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, cubeTexture, seamless);
        driver->bindUniformBuffer(2, params, kParamCubeEdge * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 127, 0, 127, 4));
        driver->destroy(seamless);

        driver->beginRenderPass(black);
        driver->bindPipeline(volumePipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, volumeTexture, volumeSampler);
        driver->bindUniformBuffer(2, params, kParamSliceQuarter * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(volumePipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, volumeTexture, volumeSampler);
        driver->bindUniformBuffer(2, params, kParamSliceThreeQuarters * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 255));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        messages = 0;
        driver->updateTexture(explicitMips, 1, 0, kBlueTexels);
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindPipeline(lodPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, explicitMips, lodSampler);
        driver->bindUniformBuffer(2, params, kParamSliceZero * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(lodPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, explicitMips, lodSampler);
        driver->bindUniformBuffer(2, params, kParamSliceOne * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 255));

        unsigned char halfTexels[16];
        for (int i = 0; i < 4; ++i)
        {
            const unsigned char red[4] = { 255, 0, 0, 255 };
            const unsigned char blue[4] = { 0, 0, 255, 255 };
            memcpy(halfTexels + i * 4, i < 2 ? red : blue, 4);
        }
        driver->updateTexture(explicitMips, 0, 0, halfTexels);
        driver->generateMipmaps(explicitMips);
        driver->beginRenderPass(black);
        driver->bindPipeline(lodPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, explicitMips, lodSampler);
        driver->bindUniformBuffer(2, params, kParamSliceOne * stride, sizeof(Params));
        driver->draw(3, 0);
        messages = 0;
        driver->generateMipmaps(explicitMips);
        CHECK(messages == 1);
        messages = 0;
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 128, 0, 128, 3));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(layerZeroPass);
        driver->endRenderPass();
        driver->beginRenderPass(layerOnePass);
        driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
        driver->bindPipeline(flatLayer);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();

        driver->beginRenderPass(black);
        driver->bindPipeline(arrayPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, layers, nearest);
        driver->bindUniformBuffer(2, params, kParamSliceZero * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 255));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(arrayPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, layers, nearest);
        driver->bindUniformBuffer(2, params, kParamSliceOne * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 255, 0));

        {
            TextureDesc manyDesc;
            manyDesc.type = TextureType::Texture2DArray;
            manyDesc.width = 4;
            manyDesc.height = 4;
            manyDesc.depth = 24;
            manyDesc.usage = kTextureSampled | kTextureRenderTarget;
            const TextureHandle many = driver->createTexture(manyDesc);
            CHECK(many.valid());
            messages = 0;
            for (unsigned layer = 0; layer < 24; ++layer)
            {
                RenderPassDesc manyPass;
                manyPass.colors[0].texture = many;
                manyPass.colors[0].layer = layer;
                manyPass.colorCount = 1;
                manyPass.clearColor[0] = static_cast<float>(layer * 10) / 255.0f;
                driver->beginRenderPass(manyPass);
                driver->endRenderPass();
            }
            bool allLayers = true;
            for (unsigned layer = 0; layer < 24; ++layer)
            {
                unsigned char texel[4] = { 0, 0, 0, 0 };
                Rect rect;
                rect.width = 1;
                rect.height = 1;
                RenderTarget layerTarget;
                layerTarget.texture = many;
                layerTarget.layer = layer;
                allLayers = allLayers && driver->readPixels(layerTarget, rect, texel) &&
                            texel[0] == layer * 10;
            }
            CHECK(allLayers);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(many);
        }
        checkPitchedUploads(driver);
        checkRegionHeights(driver);
        checkSrgbMipmaps(driver);
        checkOddMipmaps(driver);
        checkMipmapsInsidePass(driver);
        checkSameImageCopy(driver);

        {
            const ShaderHandle blocksVertex = makeShader(driver, no_buffer_vert);
            const ShaderHandle blocksFragment = makeShader(driver, blocks_frag);
            PipelineDesc blocksDesc;
            blocksDesc.vertexShader = blocksVertex;
            blocksDesc.fragmentShader = blocksFragment;
            blocksDesc.debugName = "six uniform blocks";
            const char* blockNames[6] = { "A", "B", "C", "D", "E", "F" };
            const std::uint32_t blockSlots[6] = { 0, 1, 2, 3, 5, 9 };
            blocksDesc.uniformBlockCount = 6;
            for (std::uint32_t i = 0; i < 6; ++i)
            {
                blocksDesc.uniformBlocks[i].name = blockNames[i];
                blocksDesc.uniformBlocks[i].slot = blockSlots[i];
            }
            messages = 0;
            const PipelineHandle blocksPipeline = driver->createPipeline(blocksDesc);
            CHECK(blocksPipeline.valid());
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            const std::uint32_t blockStride =
                    (16 + driver->caps().uniformBufferOffsetAlignment - 1) /
                    driver->caps().uniformBufferOffsetAlignment *
                    driver->caps().uniformBufferOffsetAlignment;
            ct::Vector<unsigned char> blockBytes;
            blockBytes.resize(blockStride * 6);
            memset(blockBytes.data(), 0, blockBytes.size());
            const float blockValues[6][4] = { { 0.1f, 0, 0, 0 }, { 0, 0.2f, 0, 0 },
                { 0, 0, 0.3f, 0 }, { 0, 0, 0, 0 }, { 0, 0.1f, 0, 0 }, { 0.2f, 0, 0, 0 } };
            const float fourth[4] = { 0, 0, 0.4f, 0 };
            memcpy(blockBytes.data() + 0 * blockStride, blockValues[0], 16);
            memcpy(blockBytes.data() + 1 * blockStride, blockValues[1], 16);
            memcpy(blockBytes.data() + 2 * blockStride, blockValues[2], 16);
            memcpy(blockBytes.data() + 3 * blockStride, fourth, 16);
            memcpy(blockBytes.data() + 4 * blockStride, blockValues[4], 16);
            memcpy(blockBytes.data() + 5 * blockStride, blockValues[5], 16);
            BufferDesc blocksBufferDesc;
            blocksBufferDesc.usage = BufferUsage::Uniform;
            blocksBufferDesc.size = static_cast<std::uint32_t>(blockBytes.size());
            blocksBufferDesc.data = blockBytes.data();
            const BufferHandle blocksBuffer = driver->createBuffer(blocksBufferDesc);
            CHECK(blocksBuffer.valid());

            driver->beginRenderPass(black);
            driver->bindPipeline(blocksPipeline);
            for (std::uint32_t i = 0; i < 6; ++i)
                driver->bindUniformBuffer(blockSlots[i], blocksBuffer, i * blockStride, 16);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 77, 77, 179, 2));
            CHECK(messages == 0);
            driver->destroy(blocksBuffer);
            driver->destroy(blocksPipeline);
            driver->destroy(blocksVertex);
            driver->destroy(blocksFragment);
        }

        driver->beginRenderPass(mipPass);
        driver->endRenderPass();
        driver->beginRenderPass(black);
        driver->bindPipeline(lodPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, mipTarget, lodSampler);
        driver->bindUniformBuffer(2, params, kParamSliceOne * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        driver->beginFrame();
        messages = 0;
        driver->beginFrame();
        CHECK(messages == 0);
        driver->endFrame();
        driver->present();

        for (int round = 0; round < 2; ++round)
        {
            messages = 0;
            if (round == 1) driver->beginFrame();
            driver->releaseSurface();
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(flat);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexed(6, 0);
            driver->endRenderPass();
            CHECK(pixelIs(80, 120, 0, 255, 0));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
        }
        CHECK(!driver->deviceLost());

        {
            const std::uint32_t kRounds = 40;
            BufferDesc changingDesc;
            changingDesc.usage = BufferUsage::Uniform;
            changingDesc.size = sizeof(Params);
            changingDesc.update = BufferUpdate::Stream;
            const BufferHandle changing = driver->createBuffer(changingDesc);
            TextureDesc cellDesc;
            cellDesc.width = 1;
            cellDesc.height = 1;
            cellDesc.usage = kTextureRenderTarget | kTextureSampled;
            TextureHandle cells[kRounds];
            for (TextureHandle& cell: cells) cell = driver->createTexture(cellDesc);
            PipelineDesc cellPipelineDesc = flatPipelineDesc;
            cellPipelineDesc.blend = false;
            cellPipelineDesc.depthTest = false;
            cellPipelineDesc.targets = TargetFormats();
            cellPipelineDesc.targets.window = false;
            cellPipelineDesc.targets.colorCount = 1;
            cellPipelineDesc.targets.colors[0] = TextureFormat::RGBA8;
            const PipelineHandle cellPipeline = driver->createPipeline(cellPipelineDesc);
            CHECK(changing.valid() && cellPipeline.valid());

            messages = 0;
            pump(window);
            driver->beginFrame();
            for (std::uint32_t i = 0; i < kRounds; ++i)
            {
                const Params value = { { static_cast<float>(i) / 255.0f, 0.0f, 1.0f, 1.0f },
                    { 0.0f, 0.0f, 0.0f, 0.0f } };
                driver->updateBuffer(changing, 0, &value, sizeof value);
                RenderPassDesc cellPass;
                cellPass.colors[0].texture = cells[i];
                cellPass.colorCount = 1;
                driver->beginRenderPass(cellPass);
                driver->bindUniformBuffer(2, changing, 0, sizeof(Params));
                driver->bindPipeline(cellPipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
            }
            Rect cellRect;
            cellRect.width = 1;
            cellRect.height = 1;
            std::uint32_t wrong = 0;
            for (std::uint32_t i = 0; i < kRounds; ++i)
            {
                RenderTarget cellTarget;
                cellTarget.texture = cells[i];
                unsigned char texel[4] = {};
                CHECK(driver->readPixels(cellTarget, cellRect, texel));
                if (texel[0] != i || texel[2] != 255) ++wrong;
            }
            CHECK(wrong == 0);
            if (wrong) printf("updated uniforms: %u of %u cells wrong\n", wrong, kRounds);
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            const BufferUpdate modes[3] = { BufferUpdate::Static, BufferUpdate::Dynamic,
                BufferUpdate::Stream };
            for (BufferUpdate mode: modes)
            {
                BufferDesc mappedDesc = changingDesc;
                mappedDesc.update = mode;
                const BufferHandle mapped = driver->createBuffer(mappedDesc);
                CHECK(mapped.valid());
                messages = 0;
                pump(window);
                driver->beginFrame();
                const std::uint32_t rounds = mode == BufferUpdate::Static ? 1 : kRounds;
                for (std::uint32_t i = 0; i < rounds; ++i)
                {
                    Params* value =
                            static_cast<Params*>(driver->mapBuffer(mapped, 0, sizeof(Params)));
                    CHECK(value != nullptr);
                    if (!value) break;
                    const Params cell = { { static_cast<float>(i) / 255.0f, 0.0f, 1.0f, 1.0f },
                        { 0.0f, 0.0f, 0.0f, 0.0f } };
                    *value = cell;
                    driver->unmapBuffer(mapped);
                    RenderPassDesc cellPass;
                    cellPass.colors[0].texture = cells[i];
                    cellPass.colorCount = 1;
                    driver->beginRenderPass(cellPass);
                    driver->bindUniformBuffer(2, mapped, 0, sizeof(Params));
                    driver->bindPipeline(cellPipeline);
                    driver->bindVertexBuffer(0, buffer, 0);
                    driver->draw(3, 0);
                    driver->endRenderPass();
                }
                wrong = 0;
                for (std::uint32_t i = 0; i < rounds; ++i)
                {
                    RenderTarget cellTarget;
                    cellTarget.texture = cells[i];
                    unsigned char texel[4] = {};
                    CHECK(driver->readPixels(cellTarget, cellRect, texel));
                    if (texel[0] != i || texel[2] != 255) ++wrong;
                }
                CHECK(wrong == 0);
                if (wrong)
                    printf("mapped uniforms (mode %d): %u of %u cells wrong\n",
                            static_cast<int>(mode), wrong, rounds);
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);

                CHECK(driver->mapBuffer(mapped, 8, sizeof(Params)) == nullptr);
                CHECK(driver->mapBuffer(mapped, 0, 0) == nullptr);
                CHECK(driver->mapBuffer(mapped, 0, 16) != nullptr);
                CHECK(driver->mapBuffer(mapped, 0, 16) == nullptr);
                const Params ignored = {};
                driver->updateBuffer(mapped, 0, &ignored, 16);
                driver->unmapBuffer(mapped);
                driver->unmapBuffer(mapped);
                driver->beginRenderPass(black);
                CHECK(driver->mapBuffer(mapped, 0, 16) == nullptr);
                driver->endRenderPass();
                CHECK(messages == 6);
                messages = 0;
                driver->endFrame();
                driver->present();
                driver->destroy(mapped);
            }

            for (TextureHandle& cell: cells) driver->destroy(cell);
            driver->destroy(cellPipeline);
            driver->destroy(changing);
        }

        if (headlessMode)
        {
            TextureDesc hiddenDesc;
            hiddenDesc.width = 4;
            hiddenDesc.height = 4;
            hiddenDesc.usage = kTextureRenderTarget | kTextureSampled;
            const TextureHandle hidden = driver->createTexture(hiddenDesc);
            CHECK(hidden.valid());
            RenderPassDesc hiddenPass;
            hiddenPass.colors[0].texture = hidden;
            hiddenPass.colorCount = 1;
            hiddenPass.clearColor[0] = 1.0f;
            hiddenPass.clearColor[1] = 0.0f;
            hiddenPass.clearColor[2] = 0.0f;
            RenderTarget hiddenTarget;
            hiddenTarget.texture = hidden;
            Rect corner;
            corner.width = 1;
            corner.height = 1;
            unsigned char texel[4] = {};

            messages = 0;
            headlessMain.width = 0;
            headlessMain.height = 0;
            driver->beginFrame();
            driver->beginRenderPass(hiddenPass);
            driver->endRenderPass();
            if (driver->caps().compute)
            {
                driver->beginComputePass();
                driver->endComputePass();
            }
            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(flat);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexed(6, 0);
            driver->endRenderPass();
            CHECK(driver->readPixels(hiddenTarget, corner, texel));
            CHECK(texel[0] == 255 && texel[1] == 0 && texel[2] == 0);
            driver->endFrame();
            driver->present();
            headlessMain.width = 320;
            headlessMain.height = 240;
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(hidden);
        }

        {
            char blockName[16] = "Params";
            PipelineDesc deferredDesc = flatPipelineDesc;
            deferredDesc.blend = false;
            deferredDesc.depthTest = false;
            deferredDesc.targets = TargetFormats();
            deferredDesc.uniformBlocks[0].name = blockName;
            messages = 0;
            const PipelineHandle deferred = driver->createPipelineDeferred(deferredDesc);
            memset(blockName, 'x', sizeof(blockName) - 1);
            PipelineStatus status = PipelineStatus::Pending;
            const double deferredStart = nowSeconds();
            while (status == PipelineStatus::Pending && nowSeconds() - deferredStart < 10.0)
            {
                ct::Thread::yield();
                status = driver->pipelineStatus(deferred);
            }
            CHECK(status == PipelineStatus::Ready);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(deferred);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexed(6, 0);
            driver->endRenderPass();
            CHECK(pixelIs(80, 120, 0, 255, 0));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(deferred);

            // Equal shaders asked for at once share one program: the slot makes it a new one.
            deferredDesc.uniformBlocks[0].name = "Params";
            deferredDesc.uniformBlocks[0].slot = 3;
            PipelineHandle equal[4];
            for (int i = 0; i < 4; ++i)
            {
                deferredDesc.colorMask = static_cast<std::uint8_t>(i == 3 ? kColorAll : 1 << i);
                equal[i] = driver->createPipelineDeferred(deferredDesc);
                CHECK(equal[i].valid());
            }
            driver->destroy(equal[0]);
            for (int i = 3; i > 0; --i)
            {
                status = PipelineStatus::Pending;
                const double equalStart = nowSeconds();
                while (status == PipelineStatus::Pending && nowSeconds() - equalStart < 10.0)
                {
                    ct::Thread::yield();
                    status = driver->pipelineStatus(equal[i]);
                }
                CHECK(status == PipelineStatus::Ready);
            }
            driver->destroy(equal[2]);
            driver->destroy(equal[1]);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindUniformBuffer(3, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(equal[3]);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexed(6, 0);
            driver->endRenderPass();
            CHECK(pixelIs(80, 120, 0, 255, 0));
            driver->endFrame();
            driver->present();
            driver->destroy(equal[3]);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            const PipelineHandle unfinished = driver->createPipelineDeferred(flatPipelineDesc);
            driver->destroy(unfinished);
            CHECK(messages == 0);

            if (driver->type() == DriverType::OpenGL)
            {
                deferredDesc.uniformBlocks[0].name = nullptr;
                CHECK(!driver->createPipeline(deferredDesc).valid());
                CHECK(messages == 1);
                messages = 0;
            }
        }

        {
            unsigned char initial[64];
            for (int i = 0; i < 64; ++i) initial[i] = static_cast<unsigned char>(i);
            BufferDesc streamDesc;
            streamDesc.usage = BufferUsage::Vertex;
            streamDesc.size = 64;
            streamDesc.data = initial;
            streamDesc.update = BufferUpdate::Stream;
            const BufferHandle streamed = driver->createBuffer(streamDesc);
            CHECK(streamed.valid());
            messages = 0;
            unsigned char patch[16];
            for (int frame = 0; frame < 8; ++frame)
            {
                for (int i = 0; i < 16; ++i) patch[i] = static_cast<unsigned char>(200 + frame);
                driver->beginFrame();
                driver->updateBuffer(streamed, 16, patch, 16);
                if (frame == 5)
                {
                    unsigned char second[4] = { 9, 9, 9, 9 };
                    driver->updateBuffer(streamed, 0, second, 4);
                }
                driver->endFrame();
                driver->present();
            }
            unsigned char result[64];
            memset(result, 0, sizeof(result));
            const bool read = driver->readBuffer(streamed, 0, 64, result);
            bool preserved = read;
            for (int i = 0; i < 64 && read; ++i)
            {
                unsigned char expected = static_cast<unsigned char>(i);
                if (i < 4) expected = 9;
                if (i >= 16 && i < 32) expected = 207;
                if (i >= 4 && i < 16) expected = static_cast<unsigned char>(i);
                if (result[i] != expected) preserved = false;
            }
            CHECK(read);
            CHECK(preserved);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(streamed);
        }

        messages = 0;
        RenderPassDesc badLayerPass;
        badLayerPass.colors[0].texture = layers;
        badLayerPass.colors[0].layer = 5;
        badLayerPass.colorCount = 1;
        driver->beginRenderPass(badLayerPass);
        driver->endRenderPass();
        CHECK(messages == 1);
        messages = 0;

        PipelineDesc stateDesc = flatPipelineDesc;
        stateDesc.blend = false;
        stateDesc.depthTest = false;
        stateDesc.targets = TargetFormats();

        PipelineDesc stencilWriteDesc = stateDesc;
        stencilWriteDesc.stencilTest = true;
        stencilWriteDesc.stencilFront.compare = CompareOp::Always;
        stencilWriteDesc.stencilFront.passOp = StencilOp::Replace;
        stencilWriteDesc.stencilBack = stencilWriteDesc.stencilFront;
        stencilWriteDesc.colorMask = 0;
        PipelineDesc stencilEqualDesc = stateDesc;
        stencilEqualDesc.stencilTest = true;
        stencilEqualDesc.stencilFront.compare = CompareOp::Equal;
        stencilEqualDesc.stencilBack = stencilEqualDesc.stencilFront;
        PipelineDesc stencilNotEqualDesc = stencilEqualDesc;
        stencilNotEqualDesc.stencilFront.compare = CompareOp::NotEqual;
        stencilNotEqualDesc.stencilBack = stencilNotEqualDesc.stencilFront;
        const PipelineHandle stencilWrite = driver->createPipeline(stencilWriteDesc);
        const PipelineHandle stencilEqual = driver->createPipeline(stencilEqualDesc);
        const PipelineHandle stencilNotEqual = driver->createPipeline(stencilNotEqualDesc);
        CHECK(stencilWrite.valid());
        CHECK(stencilEqual.valid());
        CHECK(stencilNotEqual.valid());

        RenderPassDesc keepStencil = keep(black);
        keepStencil.stencilLoad = LoadOp::Load;

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
        driver->setStencilReference(1);
        driver->bindPipeline(stencilWrite);
        driver->bindVertexBuffer(0, quad, 0);
        driver->bindIndexBuffer(quadIndices);
        driver->drawIndexed(6, 0);
        driver->bindPipeline(stencilEqual);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(80, 120, 255, 0, 0));
        CHECK(pixelIs(240, 120, 0, 0, 0));

        driver->beginRenderPass(keepStencil);
        driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
        driver->setStencilReference(1);
        driver->bindPipeline(stencilNotEqual);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(80, 120, 255, 0, 0));
        CHECK(pixelIs(240, 120, 0, 255, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        PipelineDesc maskedDesc = stateDesc;
        maskedDesc.colorMask = kColorRed | kColorAlpha;
        const PipelineHandle masked = driver->createPipeline(maskedDesc);
        CHECK(masked.valid());

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindUniformBuffer(2, params, kParamWhite * stride, sizeof(Params));
        driver->bindPipeline(masked);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 0, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        PipelineDesc maxDesc = stateDesc;
        maxDesc.blend = true;
        maxDesc.srcColor = BlendFactor::One;
        maxDesc.dstColor = BlendFactor::One;
        maxDesc.srcAlpha = BlendFactor::One;
        maxDesc.dstAlpha = BlendFactor::One;
        maxDesc.colorBlendOp = BlendOp::Max;
        maxDesc.alphaBlendOp = BlendOp::Max;
        PipelineDesc reverseDesc = maxDesc;
        reverseDesc.colorBlendOp = BlendOp::ReverseSubtract;
        reverseDesc.alphaBlendOp = BlendOp::ReverseSubtract;
        const PipelineHandle blendMax = driver->createPipeline(maxDesc);
        const PipelineHandle blendReverse = driver->createPipeline(reverseDesc);
        CHECK(blendMax.valid());
        CHECK(blendReverse.valid());

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindUniformBuffer(2, params, kParamHalf * stride, sizeof(Params));
        driver->bindPipeline(flat);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->bindUniformBuffer(2, params, kParamMaxColor * stride, sizeof(Params));
        driver->bindPipeline(blendMax);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 128, 204, 128, 2));

        driver->beginRenderPass(keep(black));
        driver->bindUniformBuffer(2, params, kParamQuarterGrey * stride, sizeof(Params));
        driver->bindPipeline(blendReverse);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 64, 140, 64, 2));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        PipelineDesc biasDepthDesc = stateDesc;
        biasDepthDesc.depthTest = true;
        biasDepthDesc.depthCompare = CompareOp::Less;
        PipelineDesc biasedDesc = biasDepthDesc;
        biasedDesc.depthBiasConstant = -1000.0f;
        const PipelineHandle unbiased = driver->createPipeline(biasDepthDesc);
        const PipelineHandle biased = driver->createPipeline(biasedDesc);
        CHECK(unbiased.valid());
        CHECK(biased.valid());

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindPipeline(unbiased);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindUniformBuffer(2, params, kParamBlueMid * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->bindUniformBuffer(2, params, kParamRedMid * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 255));

        driver->beginRenderPass(keep(black));
        driver->bindPipeline(biased);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindUniformBuffer(2, params, kParamGreenMid * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 255, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        TextureDesc shadowDesc;
        shadowDesc.format = TextureFormat::Depth32F;
        shadowDesc.width = 16;
        shadowDesc.height = 16;
        shadowDesc.usage = kTextureSampled | kTextureRenderTarget;
        const TextureHandle shadowMap = driver->createTexture(shadowDesc);
        CHECK(shadowMap.valid());

        SamplerDesc comparisonDesc;
        comparisonDesc.minFilter = Filter::Linear;
        comparisonDesc.magFilter = Filter::Linear;
        comparisonDesc.mipFilter = MipFilter::None;
        comparisonDesc.addressU = AddressMode::ClampToEdge;
        comparisonDesc.addressV = AddressMode::ClampToEdge;
        comparisonDesc.compare = true;
        comparisonDesc.compareOp = CompareOp::LessEqual;
        const SamplerHandle comparison = driver->createSampler(comparisonDesc);
        CHECK(comparison.valid());

        const ShaderHandle shadowFragment = makeShader(driver, shadow_frag);
        texturedPipelineDesc.fragmentShader = shadowFragment;
        PipelineDesc shadowPipelineDesc = texturedPipelineDesc;
        const ShaderHandle shadowVertex = makeShader(driver, shadow_vert);
        shadowPipelineDesc.vertexShader = shadowVertex;
        const PipelineHandle shadowPipeline = driver->createPipeline(shadowPipelineDesc);
        CHECK(shadowPipeline.valid());

        RenderPassDesc shadowPass;
        shadowPass.depth.texture = shadowMap;
        shadowPass.clearDepth = 0.5f;

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(shadowPass);
        driver->endRenderPass();

        driver->beginRenderPass(black);
        driver->bindPipeline(shadowPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, shadowMap, comparison);
        driver->bindUniformBuffer(2, params, kParamSliceQuarter * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 255, 255, 255));

        driver->beginRenderPass(black);
        driver->bindPipeline(shadowPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, shadowMap, comparison);
        driver->bindUniformBuffer(2, params, kParamSliceThreeQuarters * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(160, 120, 0, 0, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        PipelineDesc wireDesc = stateDesc;
        wireDesc.wireframe = true;
        const PipelineHandle wire = driver->createPipeline(wireDesc);
        CHECK(wire.valid());

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
        driver->bindPipeline(wire);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        if (driver->caps().wireframe)
        {
            CHECK(pixelIs(160, 120, 0, 0, 0));
        }
        else
        {
            CHECK(pixelIs(160, 120, 255, 0, 0));
        }
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        TextureDesc stencilColorDesc;
        stencilColorDesc.width = 32;
        stencilColorDesc.height = 32;
        stencilColorDesc.usage = kTextureSampled | kTextureRenderTarget;
        const TextureHandle stencilColor = driver->createTexture(stencilColorDesc);
        TextureDesc stencilDepthDesc;
        stencilDepthDesc.format = TextureFormat::Depth24Stencil8;
        stencilDepthDesc.width = 32;
        stencilDepthDesc.height = 32;
        stencilDepthDesc.usage = kTextureRenderTarget;
        const TextureHandle stencilDepth = driver->createTexture(stencilDepthDesc);
        CHECK(stencilColor.valid());
        CHECK(stencilDepth.valid());

        stencilWriteDesc.targets.window = false;
        stencilWriteDesc.targets.colorCount = 1;
        stencilWriteDesc.targets.colors[0] = TextureFormat::RGBA8;
        stencilWriteDesc.targets.depth = TextureFormat::Depth24Stencil8;
        stencilEqualDesc.targets = stencilWriteDesc.targets;
        const PipelineHandle stencilWriteOffscreen = driver->createPipeline(stencilWriteDesc);
        const PipelineHandle stencilEqualOffscreen = driver->createPipeline(stencilEqualDesc);
        CHECK(stencilWriteOffscreen.valid());
        CHECK(stencilEqualOffscreen.valid());

        RenderPassDesc stencilOffscreen;
        stencilOffscreen.colors[0].texture = stencilColor;
        stencilOffscreen.colorCount = 1;
        stencilOffscreen.depth.texture = stencilDepth;

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(stencilOffscreen);
        driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
        driver->setStencilReference(1);
        driver->bindPipeline(stencilWriteOffscreen);
        driver->bindVertexBuffer(0, quad, 0);
        driver->bindIndexBuffer(quadIndices);
        driver->drawIndexed(6, 0);
        driver->bindPipeline(stencilEqualOffscreen);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();

        driver->beginRenderPass(black);
        driver->bindPipeline(textured);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, stencilColor, nearest);
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(80, 120, 255, 0, 0));
        CHECK(pixelIs(240, 120, 0, 0, 0));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        CHECK(driver->caps().maxSamples >= 4);
        const float kWedge[6] = { -1.0f, -1.0f, 1.0f, 0.0f, -1.0f, 1.0f };
        BufferDesc wedgeDesc;
        wedgeDesc.size = sizeof(kWedge);
        wedgeDesc.data = kWedge;
        const BufferHandle wedge = driver->createBuffer(wedgeDesc);

        TextureDesc msaaDesc;
        msaaDesc.width = 320;
        msaaDesc.height = 240;
        msaaDesc.samples = 4;
        msaaDesc.usage = kTextureRenderTarget;
        const TextureHandle msaaColor = driver->createTexture(msaaDesc);
        msaaDesc.format = TextureFormat::Depth32F;
        const TextureHandle msaaDepth = driver->createTexture(msaaDesc);
        TextureDesc resolvedDesc;
        resolvedDesc.width = 320;
        resolvedDesc.height = 240;
        resolvedDesc.usage = kTextureSampled | kTextureRenderTarget;
        const TextureHandle resolvedColor = driver->createTexture(resolvedDesc);
        resolvedDesc.format = TextureFormat::Depth32F;
        const TextureHandle resolvedDepth = driver->createTexture(resolvedDesc);
        CHECK(wedge.valid());
        CHECK(msaaColor.valid());
        CHECK(msaaDepth.valid());
        CHECK(resolvedColor.valid());
        CHECK(resolvedDepth.valid());

        messages = 0;
        msaaDesc.samples = 3;
        CHECK(!driver->createTexture(msaaDesc).valid());
        msaaDesc.samples = 4;
        msaaDesc.usage = kTextureSampled;
        CHECK(!driver->createTexture(msaaDesc).valid());
        CHECK(messages == 2);
        checkSampledMultisample(driver, flatPipelineDesc, wedge, params, kParamRedMid * stride,
                nearest, desc.webProfile);

        PipelineDesc msaaPipelineDesc = flatPipelineDesc;
        msaaPipelineDesc.blend = false;
        msaaPipelineDesc.depthTest = true;
        msaaPipelineDesc.targets.window = false;
        msaaPipelineDesc.targets.colorCount = 1;
        msaaPipelineDesc.targets.colors[0] = TextureFormat::RGBA8;
        msaaPipelineDesc.targets.depth = TextureFormat::Depth32F;
        msaaPipelineDesc.targets.samples = 4;
        const PipelineHandle msaaPipeline = driver->createPipeline(msaaPipelineDesc);
        msaaPipelineDesc.targets.samples = 1;
        const PipelineHandle singlePipeline = driver->createPipeline(msaaPipelineDesc);
        CHECK(msaaPipeline.valid());
        CHECK(singlePipeline.valid());

        RenderPassDesc msaaPass;
        msaaPass.colors[0].texture = msaaColor;
        msaaPass.colorCount = 1;
        msaaPass.depth.texture = msaaDepth;
        msaaPass.resolves[0].texture = resolvedColor;
        msaaPass.depthResolve.texture = resolvedDepth;
        msaaPass.colorStore = StoreOp::Discard;
        msaaPass.depthStore = StoreOp::Discard;
        RenderPassDesc badResolve = msaaPass;
        badResolve.resolves[0].texture = stencilColor;
        RenderPassDesc mixedSamples = msaaPass;
        mixedSamples.depth.texture = resolvedDepth;
        mixedSamples.depthResolve = RenderTarget();

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(badResolve);
        CHECK(messages == 1);
        driver->endRenderPass();
        driver->beginRenderPass(mixedSamples);
        CHECK(messages == 2);
        driver->endRenderPass();

        messages = 0;
        driver->beginRenderPass(msaaPass);
        driver->bindUniformBuffer(2, params, kParamRedMid * stride, sizeof(Params));
        driver->bindPipeline(singlePipeline);
        driver->bindVertexBuffer(0, wedge, 0);
        driver->draw(3, 0);
        CHECK(messages == 1);
        driver->bindTexture(3, msaaColor, nearest);
        CHECK(messages == 2);
        messages = 0;
        driver->bindPipeline(msaaPipeline);
        driver->bindVertexBuffer(0, wedge, 0);
        driver->draw(3, 0);
        driver->endRenderPass();

        {
            RenderTarget resolvedTarget;
            resolvedTarget.texture = resolvedColor;
            RenderTarget msaaTarget;
            msaaTarget.texture = msaaColor;
            Rect one;
            one.width = 1;
            one.height = 1;
            unsigned char inside[4] = { 0, 0, 0, 0 };
            unsigned char outside[4] = { 9, 9, 9, 9 };
            unsigned char lowEdge[4] = { 0, 0, 0, 0 };
            unsigned char highEdge[4] = { 0, 0, 0, 0 };
            one.x = 40;
            one.y = 120;
            CHECK(driver->readPixels(resolvedTarget, one, inside));
            one.x = 300;
            one.y = 20;
            CHECK(driver->readPixels(resolvedTarget, one, outside));
            one.x = 161;
            one.y = 179;
            CHECK(driver->readPixels(resolvedTarget, one, lowEdge));
            one.y = 60;
            CHECK(driver->readPixels(resolvedTarget, one, highEdge));
            CHECK(inside[0] == 255 && inside[1] == 0 && inside[2] == 0);
            CHECK(outside[0] == 0 && outside[1] == 0 && outside[2] == 0);
            CHECK(lowEdge[0] > 32 && lowEdge[0] < 224);
            CHECK(highEdge[0] > 32 && highEdge[0] < 224);
            if (failures)
                printf("msaa: inside %d, outside %d, edges %d %d\n", inside[0], outside[0],
                        lowEdge[0], highEdge[0]);
            CHECK(messages == 0);
            CHECK(!driver->readPixels(msaaTarget, one, inside));
            CHECK(messages == 1);
        }

        messages = 0;
        driver->beginRenderPass(black);
        driver->bindPipeline(shadowPipeline);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindTexture(3, resolvedDepth, comparison);
        driver->bindUniformBuffer(2, params, kParamSliceThreeQuarters * stride, sizeof(Params));
        driver->draw(3, 0);
        driver->endRenderPass();
        CHECK(pixelIs(40, 120, 0, 0, 0));
        CHECK(pixelIs(300, 20, 255, 255, 255));
        CHECK(pixelIs(300, 220, 255, 255, 255));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        {
            TextureDesc transientDesc = msaaDesc;
            transientDesc.format = TextureFormat::RGBA8;
            transientDesc.usage = kTextureRenderTarget | kTextureTransient;
            const TextureHandle transientColor = driver->createTexture(transientDesc);
            transientDesc.format = TextureFormat::Depth32F;
            const TextureHandle transientDepth = driver->createTexture(transientDesc);
            CHECK(transientColor.valid() && transientDepth.valid());
            messages = 0;
            transientDesc.usage = kTextureSampled | kTextureRenderTarget | kTextureTransient;
            CHECK(!driver->createTexture(transientDesc).valid());
            transientDesc.usage = kTextureRenderTarget | kTextureTransient;
            transientDesc.mipLevels = 0;
            CHECK(!driver->createTexture(transientDesc).valid());
            CHECK(messages == 2);
            messages = 0;

            RenderPassDesc transientPass;
            transientPass.colors[0].texture = transientColor;
            transientPass.colorCount = 1;
            transientPass.depth.texture = transientDepth;
            transientPass.resolves[0].texture = resolvedColor;
            transientPass.colorStore = StoreOp::Discard;
            transientPass.depthStore = StoreOp::Discard;
            RenderTarget resolvedTarget;
            resolvedTarget.texture = resolvedColor;
            Rect one;
            one.width = 1;
            one.height = 1;
            for (int round = 0; round < 2; ++round)
            {
                pump(window);
                driver->beginFrame();
                transientPass.clearColor[1] = round == 0 ? 0.0f : 1.0f;
                driver->beginRenderPass(transientPass);
                driver->bindUniformBuffer(2, params, kParamRedMid * stride, sizeof(Params));
                driver->bindPipeline(msaaPipeline);
                driver->bindVertexBuffer(0, wedge, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                unsigned char inside[4] = { 0, 0, 0, 0 };
                unsigned char outside[4] = { 9, 9, 9, 9 };
                one.x = 40;
                one.y = 120;
                CHECK(driver->readPixels(resolvedTarget, one, inside));
                one.x = 300;
                one.y = 20;
                CHECK(driver->readPixels(resolvedTarget, one, outside));
                CHECK(inside[0] == 255 && inside[1] == 0 && inside[2] == 0);
                CHECK(outside[0] == 0 && outside[1] == (round == 0 ? 0 : 255) && outside[2] == 0);
                driver->endFrame();
                driver->present();
            }
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            pump(window);
            driver->beginFrame();
            RenderPassDesc loaded = transientPass;
            loaded.colorLoad = LoadOp::Load;
            driver->beginRenderPass(loaded);
            driver->endRenderPass();
            RenderTarget transientTarget;
            transientTarget.texture = transientColor;
            unsigned char texel[4];
            CHECK(!driver->readPixels(transientTarget, one, texel));
            driver->bindTexture(3, transientColor, nearest);
            driver->generateMipmaps(transientColor);
            driver->clearDepth(transientDepth, 1.0f);
            TextureCopy copy;
            copy.source = transientColor;
            copy.destination = resolvedColor;
            copy.width = 1;
            copy.height = 1;
            driver->copyTexture(copy);
            CHECK(messages == 6);
            if (messages != 6) printf("transient refusals: %d\n", messages);
            messages = 0;
            driver->endFrame();
            driver->present();
            driver->destroy(transientColor);
            driver->destroy(transientDepth);
        }

        driver->destroy(singlePipeline);
        driver->destroy(msaaPipeline);
        driver->destroy(resolvedDepth);
        driver->destroy(resolvedColor);
        driver->destroy(msaaDepth);
        driver->destroy(msaaColor);
        driver->destroy(wedge);

        {
            unsigned char regionTexels[4 * 4 * 4];
            for (int i = 0; i < 16; ++i)
            {
                regionTexels[i * 4 + 0] = 255;
                regionTexels[i * 4 + 1] = 0;
                regionTexels[i * 4 + 2] = 0;
                regionTexels[i * 4 + 3] = 255;
            }
            unsigned char bluePatch[2 * 3 * 4];
            for (int i = 0; i < 6; ++i)
            {
                bluePatch[i * 4 + 0] = 0;
                bluePatch[i * 4 + 1] = 0;
                bluePatch[i * 4 + 2] = 255;
                bluePatch[i * 4 + 3] = 255;
            }
            TextureDesc regionDesc;
            regionDesc.width = 4;
            regionDesc.height = 4;
            regionDesc.data = regionTexels;
            const TextureHandle regionTexture = driver->createTexture(regionDesc);
            CHECK(regionTexture.valid());

            TextureRegion region;
            region.x = 2;
            region.y = 1;
            region.width = 2;
            region.height = 3;
            messages = 0;
            driver->updateTextureRegion(regionTexture, region, bluePatch);
            CHECK(messages == 0);
            TextureRegion outside = region;
            outside.width = 3;
            driver->updateTextureRegion(regionTexture, outside, bluePatch);
            CHECK(messages == 1);

            const unsigned char kRedBlock[8] = { 0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0 };
            const unsigned char kGreenBlock[8] = { 0xE0, 0x07, 0xE0, 0x07, 0, 0, 0, 0 };
            const unsigned char kBlueBlock[8] = { 0x1F, 0x00, 0x1F, 0x00, 0, 0, 0, 0 };
            unsigned char bcData[16];
            memcpy(bcData, kRedBlock, 8);
            memcpy(bcData + 8, kGreenBlock, 8);
            const unsigned char kEtcData[16] = { 0xFF, 0x00, 0x00, 0x00, 0, 0, 0, 0, 0x00, 0xFF,
                0x00, 0x00, 0, 0, 0, 0 };
            const unsigned char kAstcData[16] = { 0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF };

            TextureDesc bcDesc;
            bcDesc.format = TextureFormat::BC1;
            bcDesc.width = 8;
            bcDesc.height = 4;
            bcDesc.mipLevels = 2;
            bcDesc.data = bcData;
            TextureDesc etcDesc = bcDesc;
            etcDesc.format = TextureFormat::ETC2RGB8;
            etcDesc.mipLevels = 1;
            etcDesc.data = kEtcData;
            TextureDesc astcDesc;
            astcDesc.format = TextureFormat::ASTC4x4;
            astcDesc.width = 4;
            astcDesc.height = 4;
            astcDesc.data = kAstcData;

            messages = 0;
            const TextureHandle bcTexture = driver->createTexture(bcDesc);
            const TextureHandle etcTexture = driver->createTexture(etcDesc);
            const TextureHandle astcTexture = driver->createTexture(astcDesc);
            const Caps& formats = driver->caps();
            CHECK(formats.textureBC || formats.textureETC2);
            CHECK(bcTexture.valid() == formats.textureBC);
            CHECK(etcTexture.valid() == formats.textureETC2);
            CHECK(astcTexture.valid() == formats.textureASTC);
            CHECK(messages == (formats.textureBC ? 0 : 1) + (formats.textureETC2 ? 0 : 1) +
                                      (formats.textureASTC ? 0 : 1));
            printf("compressed textures: BC %d, ETC2 %d, ASTC %d\n", formats.textureBC,
                    formats.textureETC2, formats.textureASTC);

            messages = 0;
            TextureDesc targetDesc = formats.textureBC ? bcDesc : etcDesc;
            targetDesc.data = nullptr;
            targetDesc.usage = kTextureSampled | kTextureRenderTarget;
            CHECK(!driver->createTexture(targetDesc).valid());
            CHECK(messages == 1);

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindPipeline(textured);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, regionTexture, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(280, 210, 0, 0, 255));
            CHECK(pixelIs(200, 90, 0, 0, 255));
            CHECK(pixelIs(280, 30, 255, 0, 0));
            CHECK(pixelIs(120, 150, 255, 0, 0));

            if (bcTexture.valid())
            {
                driver->updateTexture(bcTexture, 1, 0, kBlueBlock);
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, bcTexture, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(80, 120, 255, 0, 0));
                CHECK(pixelIs(240, 120, 0, 255, 0));
                CHECK(messages == 0);

                TextureRegion block;
                block.x = 4;
                block.width = 4;
                block.height = 4;
                driver->updateTextureRegion(bcTexture, block, kBlueBlock);
                CHECK(messages == 0);
                block.x = 2;
                driver->updateTextureRegion(bcTexture, block, kBlueBlock);
                CHECK(messages == 1);
                driver->generateMipmaps(bcTexture);
                CHECK(messages == 2);
                messages = 0;

                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, bcTexture, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(80, 120, 255, 0, 0));
                CHECK(pixelIs(240, 120, 0, 0, 255));

                unsigned char tallData[64] = {};
                for (int i = 0; i < 4; ++i) memcpy(tallData + i * 16, kRedBlock, 8);
                TextureDesc tallDesc = bcDesc;
                tallDesc.height = 8;
                tallDesc.mipLevels = 1;
                tallDesc.data = tallData;
                const TextureHandle tall = driver->createTexture(tallDesc);
                unsigned char pitched[32];
                memset(pitched, 0xAB, sizeof(pitched));
                memcpy(pitched, kBlueBlock, 8);
                memcpy(pitched + 16, kGreenBlock, 8);
                TextureRegion column;
                column.x = 4;
                column.width = 4;
                column.height = 8;
                column.rowLength = 8;
                driver->updateTextureRegion(tall, column, pitched);
                CHECK(messages == 0);
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, tall, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(80, 60, 255, 0, 0) && pixelIs(80, 180, 255, 0, 0));
                CHECK((pixelIs(240, 60, 0, 0, 255) && pixelIs(240, 180, 0, 255, 0)) ||
                        (pixelIs(240, 60, 0, 255, 0) && pixelIs(240, 180, 0, 0, 255)));
                driver->destroy(tall);
            }
            if (etcTexture.valid())
            {
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, etcTexture, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(80, 120, 255, 2, 2, 3));
                CHECK(pixelIs(240, 120, 2, 255, 2, 3));
            }
            if (astcTexture.valid())
            {
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, astcTexture, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 255, 0, 0));
            }
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            driver->destroy(astcTexture);
            driver->destroy(etcTexture);
            driver->destroy(bcTexture);
            driver->destroy(regionTexture);
        }

        {
            const float kWedge[6] = { -1.0f, -1.0f, 1.0f, 0.0f, -1.0f, 1.0f };
            const float kFarCorner[2] = { 3.0f, -1.0f };
            BufferDesc sourceDesc;
            sourceDesc.size = sizeof(kWedge);
            sourceDesc.data = kWedge;
            const BufferHandle copySource = driver->createBuffer(sourceDesc);
            BufferDesc emptyDesc;
            emptyDesc.size = sizeof(kWedge);
            emptyDesc.update = BufferUpdate::Dynamic;
            const BufferHandle copied = driver->createBuffer(emptyDesc);
            CHECK(copySource.valid());
            CHECK(copied.valid());

            messages = 0;
            driver->copyBuffer(copySource, 0, copied, 0, sizeof(kWedge));
            driver->updateBuffer(copied, sizeof(float) * 2, kFarCorner, sizeof(kFarCorner));
            CHECK(messages == 0);
            driver->copyBuffer(copySource, 0, copied, 8, sizeof(kWedge));
            CHECK(messages == 1);
            driver->copyBuffer(quadIndices, 0, copied, 0, 4);
            CHECK(messages == 2);
            driver->copyBuffer(copied, 0, copied, 8, 8);
            CHECK(messages == 3);

            unsigned char redTexels4[64];
            unsigned char greenTexels4[64];
            for (int i = 0; i < 16; ++i)
            {
                const unsigned char red[4] = { 255, 0, 0, 255 };
                const unsigned char green[4] = { 0, 255, 0, 255 };
                memcpy(redTexels4 + i * 4, red, 4);
                memcpy(greenTexels4 + i * 4, green, 4);
            }
            TextureDesc copyDesc;
            copyDesc.width = 4;
            copyDesc.height = 4;
            copyDesc.data = redTexels4;
            const TextureHandle copyRed = driver->createTexture(copyDesc);
            copyDesc.data = greenTexels4;
            const TextureHandle copyGreen = driver->createTexture(copyDesc);
            copyDesc.data = nullptr;
            copyDesc.format = TextureFormat::RG8;
            const TextureHandle copyOther = driver->createTexture(copyDesc);
            CHECK(copyRed.valid());
            CHECK(copyGreen.valid());
            CHECK(copyOther.valid());

            TextureCopy patch;
            patch.source = copyRed;
            patch.destination = copyGreen;
            patch.destinationX = 2;
            patch.destinationY = 2;
            patch.width = 2;
            patch.height = 2;
            messages = 0;
            driver->copyTexture(patch);
            CHECK(messages == 0);
            TextureCopy wrong = patch;
            wrong.destination = copyOther;
            driver->copyTexture(wrong);
            CHECK(messages == 1);
            wrong = patch;
            wrong.destination = copyRed;
            driver->copyTexture(wrong);
            CHECK(messages == 2);
            wrong = patch;
            wrong.width = 3;
            driver->copyTexture(wrong);
            CHECK(messages == 3);

            TextureDesc depthCopyDesc;
            depthCopyDesc.format = TextureFormat::Depth32F;
            depthCopyDesc.width = 32;
            depthCopyDesc.height = 32;
            depthCopyDesc.usage = kTextureRenderTarget;
            const TextureHandle depthSource = driver->createTexture(depthCopyDesc);
            depthCopyDesc.usage = kTextureSampled;
            const TextureHandle depthCopied = driver->createTexture(depthCopyDesc);
            CHECK(depthSource.valid());
            CHECK(depthCopied.valid());
            RenderPassDesc depthFill;
            depthFill.depth.texture = depthSource;
            depthFill.clearDepth = 0.5f;
            TextureCopy depthCopy;
            depthCopy.source = depthSource;
            depthCopy.destination = depthCopied;
            depthCopy.width = 32;
            depthCopy.height = 32;

            const unsigned char kRedBlock[8] = { 0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0 };
            const unsigned char kGreenBlock[8] = { 0xE0, 0x07, 0xE0, 0x07, 0, 0, 0, 0 };
            const unsigned char kBlueBlock[8] = { 0x1F, 0x00, 0x1F, 0x00, 0, 0, 0, 0 };
            unsigned char blockSource[16];
            unsigned char blockTarget[16];
            memcpy(blockSource, kRedBlock, 8);
            memcpy(blockSource + 8, kGreenBlock, 8);
            memcpy(blockTarget, kBlueBlock, 8);
            memcpy(blockTarget + 8, kBlueBlock, 8);
            TextureHandle bcSource;
            TextureHandle bcCopied;
            if (driver->caps().textureBC && driver->caps().compressedTextureCopy)
            {
                TextureDesc blockDesc;
                blockDesc.format = TextureFormat::BC1;
                blockDesc.width = 8;
                blockDesc.height = 4;
                blockDesc.data = blockSource;
                bcSource = driver->createTexture(blockDesc);
                blockDesc.data = blockTarget;
                bcCopied = driver->createTexture(blockDesc);
                CHECK(bcSource.valid());
                CHECK(bcCopied.valid());
                TextureCopy blockCopy;
                blockCopy.source = bcSource;
                blockCopy.sourceX = 4;
                blockCopy.destination = bcCopied;
                blockCopy.width = 4;
                blockCopy.height = 4;
                driver->copyTexture(blockCopy);
            }

            static const unsigned char arrayFaceColors[6][3] = { { 255, 0, 0 }, { 0, 255, 0 },
                { 0, 0, 255 }, { 255, 255, 0 }, { 0, 255, 255 }, { 255, 0, 255 } };
            unsigned char cubeArrayTexels[2 * 6 * 4 * 4];
            for (int i = 0; i < 48; ++i)
            {
                const int face = (i / 4) % 6;
                const unsigned char* color = arrayFaceColors[i < 24 ? face : 5 - face];
                const unsigned char texel[4] = { color[0], color[1], color[2], 255 };
                memcpy(cubeArrayTexels + i * 4, texel, 4);
            }
            TextureDesc cubeArrayDesc;
            cubeArrayDesc.type = TextureType::TextureCubeArray;
            cubeArrayDesc.width = 2;
            cubeArrayDesc.height = 2;
            cubeArrayDesc.depth = 2;
            cubeArrayDesc.data = cubeArrayTexels;
            messages = 0;
            const TextureHandle cubeArray = driver->createTexture(cubeArrayDesc);
            CHECK(cubeArray.valid() == driver->caps().cubeArrays);
            CHECK(messages == (driver->caps().cubeArrays ? 0 : 1));
            ShaderHandle cubeArrayVertex;
            ShaderHandle cubeArrayFragment;
            PipelineHandle cubeArrayPipeline;
            if (cubeArray.valid())
            {
                cubeArrayFragment = makeShader(driver, cube_array_frag);
                cubeArrayVertex = makeShader(driver, textured_vert);
                PipelineDesc cubeArrayPipelineDesc = texturedPipelineDesc;
                cubeArrayPipelineDesc.vertexShader = cubeArrayVertex;
                cubeArrayPipelineDesc.fragmentShader = cubeArrayFragment;
                cubeArrayPipeline = driver->createPipeline(cubeArrayPipelineDesc);
                CHECK(cubeArrayPipeline.valid());
            }

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(depthFill);
            driver->copyTexture(depthCopy);
            CHECK(messages == 1);
            messages = 0;
            driver->endRenderPass();
            driver->copyTexture(depthCopy);

            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
            driver->bindPipeline(flat);
            driver->bindVertexBuffer(0, copied, 0);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(300, 10, 255, 0, 0));
            CHECK(pixelIs(20, 200, 255, 0, 0));
            CHECK(pixelIs(300, 200, 0, 0, 0));

            const float kNothing[6] = {};
            BufferDesc partsDesc;
            partsDesc.size = sizeof(kNothing) * 2;
            partsDesc.update = BufferUpdate::Stream;
            const BufferHandle parts = driver->createBuffer(partsDesc);
            for (int frame = 0; frame < 14; ++frame)
            {
                // Only the first part, then in the last frames a second one behind it.
                const bool covering = frame % 2 == 0;
                driver->updateBuffer(parts, 0, covering ? kCoveringTriangle : kNothing,
                        sizeof(kNothing));
                driver->beginRenderPass(black);
                driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
                driver->bindPipeline(flat);
                driver->bindVertexBuffer(0, parts, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, covering ? 255 : 0, 0, 0));
                // Another buffer takes the vertex binding.
                driver->beginRenderPass(black);
                driver->bindPipeline(flat);
                driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                if (frame >= 8)
                {
                    driver->updateBuffer(parts, sizeof(kNothing),
                            covering ? kNothing : kCoveringTriangle, sizeof(kNothing));
                    driver->beginRenderPass(black);
                    driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
                    driver->bindPipeline(flat);
                    driver->bindVertexBuffer(0, parts, sizeof(kNothing));
                    driver->draw(3, 0);
                    driver->endRenderPass();
                    CHECK(pixelIs(160, 120, covering ? 0 : 255, 0, 0));
                }
                driver->endFrame();
                driver->present();
                driver->beginFrame();
            }
            driver->destroy(parts);

            driver->beginRenderPass(black);
            driver->bindPipeline(textured);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, copyGreen, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(280, 210, 255, 0, 0));
            CHECK(pixelIs(200, 150, 255, 0, 0));
            CHECK(pixelIs(40, 30, 0, 255, 0));
            CHECK(pixelIs(280, 30, 0, 255, 0));

            driver->beginRenderPass(black);
            driver->bindPipeline(shadowPipeline);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, depthCopied, comparison);
            driver->bindUniformBuffer(2, params, kParamSliceQuarter * stride, sizeof(Params));
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 255, 255));
            driver->beginRenderPass(black);
            driver->bindPipeline(shadowPipeline);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, depthCopied, comparison);
            driver->bindUniformBuffer(2, params, kParamSliceThreeQuarters * stride, sizeof(Params));
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 0, 0, 0));

            if (bcCopied.valid())
            {
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, bcCopied, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(80, 120, 0, 255, 0));
                CHECK(pixelIs(240, 120, 0, 0, 255));
            }

            if (cubeArray.valid())
            {
                driver->beginRenderPass(black);
                driver->bindPipeline(cubeArrayPipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, cubeArray, nearest);
                driver->bindUniformBuffer(2, params, kParamCubePositiveX * stride, sizeof(Params));
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 255, 0, 0));
                driver->beginRenderPass(black);
                driver->bindPipeline(cubeArrayPipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, cubeArray, nearest);
                driver->bindUniformBuffer(2, params, kParamCubeOneNegativeY * stride,
                        sizeof(Params));
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 0, 0, 255));

                TextureCopy faceCopy;
                faceCopy.source = cubeArray;
                faceCopy.destination = cubeArray;
                faceCopy.destinationLayer = 6 + 3;
                faceCopy.width = 2;
                faceCopy.height = 2;
                driver->copyTexture(faceCopy);
                driver->beginRenderPass(black);
                driver->bindPipeline(cubeArrayPipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, cubeArray, nearest);
                driver->bindUniformBuffer(2, params, kParamCubeOneNegativeY * stride,
                        sizeof(Params));
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 255, 0, 0));
            }
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            driver->destroy(cubeArrayPipeline);
            driver->destroy(cubeArrayFragment);
            driver->destroy(cubeArrayVertex);
            driver->destroy(cubeArray);
            driver->destroy(bcCopied);
            driver->destroy(bcSource);
            driver->destroy(depthCopied);
            driver->destroy(depthSource);
            driver->destroy(copyOther);
            driver->destroy(copyGreen);
            driver->destroy(copyRed);
            driver->destroy(copied);
            driver->destroy(copySource);
        }

        if (driver->caps().compute)
        {
            const ShaderHandle fillShader = makeShader(driver, fill_comp);
            const ShaderHandle verticesShader = makeShader(driver, vertices_comp);
            CHECK(fillShader.valid());
            CHECK(verticesShader.valid());

            ComputePipelineDesc fillDesc;
            fillDesc.shader = fillShader;
            fillDesc.uniformBlockCount = 1;
            fillDesc.uniformBlocks[0].name = "Params";
            fillDesc.uniformBlocks[0].slot = 2;
            fillDesc.storageTextureCount = 1;
            fillDesc.storageTextures[0].name = "uImage";
            fillDesc.storageTextures[0].slot = 0;
            const PipelineHandle fillPipeline = driver->createComputePipeline(fillDesc);
            ComputePipelineDesc verticesDesc;
            verticesDesc.shader = verticesShader;
            verticesDesc.storageBufferCount = 2;
            verticesDesc.storageBuffers[0].name = "Vertices";
            verticesDesc.storageBuffers[0].slot = 0;
            verticesDesc.storageBuffers[1].name = "Arguments";
            verticesDesc.storageBuffers[1].slot = 1;
            const PipelineHandle verticesPipeline = driver->createComputePipeline(verticesDesc);
            CHECK(fillPipeline.valid());
            CHECK(verticesPipeline.valid());
            messages = 0;
            fillDesc.shader = flatFragment;
            CHECK(!driver->createComputePipeline(fillDesc).valid());
            CHECK(messages == 1);

            TextureDesc filledDesc;
            filledDesc.width = 8;
            filledDesc.height = 8;
            filledDesc.usage = kTextureSampled | kTextureStorage;
            const TextureHandle filled = driver->createTexture(filledDesc);
            CHECK(filled.valid());
            messages = 0;
            filledDesc.format = TextureFormat::RGBA8Srgb;
            CHECK(!driver->createTexture(filledDesc).valid());
            CHECK(messages == 1);

            if (driver->caps().textureViews)
            {
                const TextureFormat unorm = TextureFormat::RGBA8;
                filledDesc.viewFormats = &unorm;
                filledDesc.viewFormatCount = 1;
                const TextureHandle srgb = driver->createTexture(filledDesc);
                CHECK(srgb.valid());
                const TextureHandle linear = driver->createTextureView(srgb, TextureFormat::RGBA8);
                CHECK(linear.valid());
                messages = 0;
                driver->bindStorageTexture(0, srgb, 0, StorageAccess::Write);
                CHECK(!driver->createTextureView(srgb, TextureFormat::R32F).valid());
                const TextureFormat wrong = TextureFormat::RG16F;
                TextureDesc wrongDesc = filledDesc;
                wrongDesc.format = TextureFormat::RGBA16F;
                wrongDesc.viewFormats = &wrong;
                CHECK(!driver->createTexture(wrongDesc).valid());
                CHECK(messages == 3);
                messages = 0;
                pump(window);
                driver->beginFrame();
                driver->beginComputePass();
                driver->bindPipeline(fillPipeline);
                driver->bindUniformBuffer(2, params, kParamBlueMid * stride, sizeof(Params));
                driver->bindStorageTexture(0, linear, 0, StorageAccess::Write);
                driver->dispatch(1, 1, 1);
                driver->endComputePass();
                unsigned char texel[4] = {};
                RenderTarget srgbTarget;
                srgbTarget.texture = srgb;
                Rect one;
                one.width = 1;
                one.height = 1;
                CHECK(driver->readPixels(srgbTarget, one, texel));
                CHECK(texel[0] == 0 && texel[1] == 0 && texel[2] == 255 && texel[3] == 255);

                const std::uint32_t grey = 0xFF808080u;
                const TextureFormat srgbFormat = TextureFormat::RGBA8Srgb;
                TextureDesc greyDesc;
                greyDesc.width = 1;
                greyDesc.height = 1;
                greyDesc.data = &grey;
                greyDesc.viewFormats = &srgbFormat;
                greyDesc.viewFormatCount = 1;
                const TextureHandle greyTexture = driver->createTexture(greyDesc);
                const TextureHandle greySrgb =
                        driver->createTextureView(greyTexture, TextureFormat::RGBA8Srgb);
                CHECK(greySrgb.valid());
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, greyTexture, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 128, 128, 128));
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, greySrgb, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 55, 55, 55, 2));
                driver->destroy(greyTexture);
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, greySrgb, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 55, 55, 55, 2));
                driver->endFrame();
                driver->present();
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);
                messages = 0;
                driver->destroy(greySrgb);
                driver->destroy(srgb);
                driver->destroy(linear);
                filledDesc.viewFormats = nullptr;
                filledDesc.viewFormatCount = 0;
            }
            else
            {
                CHECK(!driver->createTextureView(filled, TextureFormat::RGBA8).valid());
                CHECK(messages == 2);
            }
            messages = 0;

            BufferDesc gpuVerticesDesc;
            gpuVerticesDesc.usage = BufferUsage::Storage;
            gpuVerticesDesc.size = sizeof(float) * 12;
            const BufferHandle gpuVertices = driver->createBuffer(gpuVerticesDesc);
            BufferDesc gpuArgumentsDesc;
            gpuArgumentsDesc.usage = BufferUsage::Storage;
            gpuArgumentsDesc.size = sizeof(DrawIndirectCommand);
            const BufferHandle gpuArguments = driver->createBuffer(gpuArgumentsDesc);
            CHECK(gpuVertices.valid());
            CHECK(gpuArguments.valid());

            DrawIndexedIndirectCommand halves[2];
            halves[0].indexCount = 3;
            halves[1].indexCount = 3;
            halves[1].firstIndex = 3;
            BufferDesc halvesDesc;
            halvesDesc.usage = BufferUsage::Indirect;
            halvesDesc.size = sizeof(halves);
            halvesDesc.data = halves;
            const BufferHandle halvesBuffer = driver->createBuffer(halvesDesc);
            const DispatchIndirectCommand once;
            BufferDesc onceDesc;
            onceDesc.usage = BufferUsage::Indirect;
            onceDesc.size = sizeof(once);
            onceDesc.data = &once;
            const BufferHandle onceBuffer = driver->createBuffer(onceDesc);
            CHECK(halvesBuffer.valid());
            CHECK(onceBuffer.valid());

            PipelineDesc wideDesc = flatPipelineDesc;
            wideDesc.targets = TargetFormats();
            wideDesc.blend = false;
            wideDesc.depthTest = false;
            wideDesc.vertexBuffers[0].stride = sizeof(float) * 4;
            const PipelineHandle wide = driver->createPipeline(wideDesc);
            CHECK(wide.valid());

            const float kTwoColors[8] = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f };
            BufferDesc colorsDesc;
            colorsDesc.usage = BufferUsage::Storage;
            colorsDesc.size = sizeof(kTwoColors);
            colorsDesc.data = kTwoColors;
            const BufferHandle colors = driver->createBuffer(colorsDesc);
            CHECK(colors.valid());
            ShaderHandle storageVertex;
            ShaderHandle storageFragment;
            PipelineHandle storagePipeline;
            if (driver->caps().storageBuffersInGraphics)
            {
                storageVertex = makeShader(driver, flat_vert);
                storageFragment = makeShader(driver, storage_frag);
                PipelineDesc storageDesc = wideDesc;
                storageDesc.vertexBuffers[0].stride = sizeof(float) * 2;
                storageDesc.vertexShader = storageVertex;
                storageDesc.fragmentShader = storageFragment;
                storageDesc.storageBufferCount = 1;
                storageDesc.storageBuffers[0].name = "Colors";
                storageDesc.storageBuffers[0].slot = 1;
                storagePipeline = driver->createPipeline(storageDesc);
                CHECK(storagePipeline.valid());
            }

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->dispatch(1, 1, 1);
            CHECK(messages == 1);
            driver->bindStorageTexture(0, texture, 0, StorageAccess::Write);
            CHECK(messages == 2);
            messages = 0;

            driver->beginComputePass();
            driver->bindPipeline(fillPipeline);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindStorageTexture(0, filled, 0, StorageAccess::Write);
            driver->dispatch(1, 1, 1);
            driver->bindPipeline(verticesPipeline);
            driver->bindStorageBuffer(0, gpuVertices, 0, sizeof(float) * 12);
            driver->bindStorageBuffer(1, gpuArguments, 0, sizeof(DrawIndirectCommand));
            driver->dispatch(1, 1, 1);
            driver->bindPipeline(flat);
            driver->dispatch(1, 1, 1);
            CHECK(messages == 1);
            messages = 0;
            driver->endComputePass();

            driver->beginRenderPass(black);
            driver->bindPipeline(textured);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, filled, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 0, 255, 0));
            CHECK(pixelIs(10, 10, 0, 255, 0));

            float generated[12] = {};
            CHECK(driver->readBuffer(gpuVertices, 0, sizeof(generated), generated));
            CHECK(generated[0] == -1.0f && generated[1] == -1.0f && generated[3] == 1.0f);

            {
                const float blue[8] = { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
                const float red[8] = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
                BufferDesc rotatingDesc;
                rotatingDesc.usage = BufferUsage::Uniform;
                rotatingDesc.size = sizeof(blue);
                rotatingDesc.data = blue;
                rotatingDesc.update = BufferUpdate::Stream;
                const BufferHandle rotating = driver->createBuffer(rotatingDesc);
                TextureDesc rotatedDesc;
                rotatedDesc.width = 8;
                rotatedDesc.height = 8;
                rotatedDesc.usage = kTextureSampled | kTextureStorage;
                const TextureHandle rotated = driver->createTexture(rotatedDesc);
                CHECK(rotating.valid() && rotated.valid());
                messages = 0;
                driver->beginComputePass();
                driver->bindPipeline(fillPipeline);
                driver->bindUniformBuffer(2, rotating, 0, sizeof(blue));
                driver->bindStorageTexture(0, rotated, 0, StorageAccess::Write);
                driver->dispatch(1, 1, 1);
                driver->updateBuffer(rotating, 0, red, sizeof(red));
                driver->dispatch(1, 1, 1);
                const unsigned char greenTexel[4] = { 0, 255, 0, 255 };
                TextureRegion patch;
                patch.x = 1;
                patch.width = 1;
                patch.height = 1;
                driver->updateTextureRegion(rotated, patch, greenTexel);
                driver->endComputePass();
                unsigned char texel[8] = {};
                RenderTarget rotatedTarget;
                rotatedTarget.texture = rotated;
                Rect texelRect;
                texelRect.width = 2;
                texelRect.height = 1;
                CHECK(driver->readPixels(rotatedTarget, texelRect, texel));
                CHECK(texel[0] == 255 && texel[2] == 0);
                CHECK(texel[4] == 0 && texel[5] == 255);
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);
                driver->destroy(rotated);
                driver->destroy(rotating);
            }
            CHECK(generated[4] == 3.0f && generated[5] == -1.0f);
            CHECK(generated[8] == -1.0f && generated[9] == 3.0f);
            DrawIndirectCommand generatedArguments;
            memset(&generatedArguments, 0xFF, sizeof(generatedArguments));
            CHECK(driver->readBuffer(gpuArguments, 0, sizeof(generatedArguments),
                    &generatedArguments));
            CHECK(generatedArguments.vertexCount == 3 && generatedArguments.instanceCount == 1);
            float secondColor[4] = { 0, 0, 0, 0 };
            CHECK(driver->readBuffer(colors, 16, sizeof(secondColor), secondColor));
            CHECK(secondColor[0] == 0.0f && secondColor[2] == 1.0f && secondColor[3] == 1.0f);
            messages = 0;
            CHECK(!driver->readBuffer(colors, 16, 32, secondColor));
            CHECK(!driver->readBuffer(BufferHandle(), 0, 4, secondColor));
            CHECK(messages == 2);
            messages = 0;
            const ReadbackHandle asyncVertices = driver->requestBufferReadback(gpuVertices, 16, 16);
            CHECK(asyncVertices.valid());
            CHECK(!driver->requestBufferReadback(gpuVertices, 40, 16).valid());
            CHECK(messages == 1);
            messages = 0;

            {
                const ShaderHandle peekShader = makeShader(driver, peek_comp);
                ComputePipelineDesc peekDesc = verticesDesc;
                peekDesc.shader = peekShader;
                const PipelineHandle peekPipeline = driver->createComputePipeline(peekDesc);
                CHECK(peekPipeline.valid());
                BufferDesc positionsDesc;
                positionsDesc.usage = BufferUsage::Storage;
                positionsDesc.update = BufferUpdate::Dynamic;
                positionsDesc.size = sizeof(float) * 12;
                const BufferHandle positions = driver->createBuffer(positionsDesc);
                BufferDesc countsDesc;
                countsDesc.usage = BufferUsage::Storage;
                countsDesc.size = sizeof(std::uint32_t) * 4;
                const BufferHandle counts = driver->createBuffer(countsDesc);
                driver->beginComputePass();
                driver->bindStorageBuffer(0, positions, 0, positionsDesc.size);
                driver->bindStorageBuffer(1, counts, 0, countsDesc.size);
                driver->bindPipeline(peekPipeline);
                driver->dispatch(1, 1, 1);
                driver->bindPipeline(verticesPipeline);
                driver->dispatch(1, 1, 1);
                driver->endComputePass();
                const float kLast[4] = { 5.0f, 6.0f, 7.0f, 8.0f };
                driver->updateBuffer(positions, 32, kLast, sizeof(kLast));
                float written[12] = {};
                CHECK(driver->readBuffer(positions, 0, sizeof(written), written));
                CHECK(written[0] == -1.0f && written[4] == 3.0f && written[8] == 5.0f);
                const float kNext[4] = { 9.0f, 10.0f, 11.0f, 12.0f };
                driver->updateBuffer(positions, 0, kNext, sizeof(kNext));
                const BufferHandle seen = driver->createBuffer(positionsDesc);
                driver->copyBuffer(positions, 0, seen, 0, positionsDesc.size);
                CHECK(driver->readBuffer(seen, 0, sizeof(written), written));
                CHECK(written[0] == 9.0f && written[4] == 3.0f && written[8] == 5.0f);
                driver->destroy(seen);
                driver->destroy(counts);
                driver->destroy(positions);
                driver->destroy(peekPipeline);
                driver->destroy(peekShader);
            }

            driver->beginComputePass();
            driver->bindPipeline(fillPipeline);
            driver->bindUniformBuffer(2, params, kParamBlueMid * stride, sizeof(Params));
            driver->bindStorageTexture(0, filled, 0, StorageAccess::Write);
            driver->dispatchIndirect(onceBuffer, 0);
            driver->endComputePass();

            driver->beginRenderPass(black);
            driver->bindPipeline(textured);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, filled, nearest);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 0, 0, 255));

            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
            driver->bindPipeline(wide);
            driver->bindVertexBuffer(0, gpuVertices, 0);
            driver->drawIndirect(gpuArguments, 0, 1);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 0, 0));
            CHECK(pixelIs(300, 10, 255, 0, 0));

            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(flat);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexedIndirect(halvesBuffer, 0, 2, sizeof(DrawIndexedIndirectCommand));
            driver->endRenderPass();
            CHECK(pixelIs(140, 40, 0, 255, 0));
            CHECK(pixelIs(20, 200, 0, 255, 0));
            CHECK(pixelIs(240, 120, 0, 0, 0));

            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(flat);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexedIndirect(halvesBuffer, sizeof(DrawIndexedIndirectCommand), 1);
            CHECK(messages == 0);
            driver->drawIndexedIndirect(halvesBuffer, sizeof(DrawIndexedIndirectCommand), 2);
            CHECK(messages == 1);
            messages = 0;
            driver->endRenderPass();
            CHECK(pixelIs(140, 40, 0, 0, 0));
            CHECK(pixelIs(20, 200, 0, 255, 0));

            if (driver->caps().indirectCount)
            {
                const std::uint32_t countValues[3] = { 1, 0, 5 };
                BufferDesc countDesc;
                countDesc.usage = BufferUsage::Indirect;
                countDesc.size = sizeof(countValues);
                countDesc.data = countValues;
                const BufferHandle counts = driver->createBuffer(countDesc);
                driver->beginRenderPass(black);
                driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                driver->bindPipeline(flat);
                driver->bindVertexBuffer(0, quad, 0);
                driver->bindIndexBuffer(quadIndices);
                driver->drawIndexedIndirectCount(halvesBuffer, 0, counts, 0, 2);
                driver->endRenderPass();
                CHECK(pixelIs(140, 40, 0, 255, 0));
                CHECK(pixelIs(20, 200, 0, 0, 0));

                driver->beginRenderPass(black);
                driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                driver->bindPipeline(flat);
                driver->bindVertexBuffer(0, quad, 0);
                driver->bindIndexBuffer(quadIndices);
                driver->drawIndexedIndirectCount(halvesBuffer, 0, counts, 4, 2);
                driver->endRenderPass();
                CHECK(pixelIs(140, 40, 0, 0, 0));
                CHECK(pixelIs(20, 200, 0, 0, 0));

                driver->beginRenderPass(black);
                driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                driver->bindPipeline(flat);
                driver->bindVertexBuffer(0, quad, 0);
                driver->bindIndexBuffer(quadIndices);
                driver->drawIndexedIndirectCount(halvesBuffer, 0, counts, 8, 2,
                        sizeof(DrawIndexedIndirectCommand));
                CHECK(messages == 0);
                driver->drawIndexedIndirectCount(halvesBuffer, 0, counts, 2, 2);
                driver->drawIndexedIndirectCount(halvesBuffer, 0, counts, 12, 2);
                driver->drawIndexedIndirectCount(halvesBuffer, 0, counts, 0, 3);
                CHECK(messages == 3);
                messages = 0;
                driver->endRenderPass();
                CHECK(pixelIs(140, 40, 0, 255, 0));
                CHECK(pixelIs(20, 200, 0, 255, 0));
                driver->destroy(counts);
            }
            else
            {
                driver->drawIndexedIndirectCount(halvesBuffer, 0, halvesBuffer, 0, 1);
                CHECK(messages == 1);
                messages = 0;
            }

            if (storagePipeline.valid())
            {
                // Every pass reads what was in the buffer when it was recorded.
                BufferDesc changingDesc = colorsDesc;
                changingDesc.data = nullptr;
                changingDesc.update = BufferUpdate::Dynamic;
                const BufferHandle changing = driver->createBuffer(changingDesc);
                for (int i = 0; i < 6; ++i)
                {
                    const float color[4] = { i % 3 == 0 ? 1.0f : 0.0f, i % 3 == 1 ? 1.0f : 0.0f,
                        i % 3 == 2 ? 1.0f : 0.0f, 1.0f };
                    driver->updateBuffer(changing, 16, color, sizeof(color));
                    RenderPassDesc half = black;
                    half.colorLoad = i ? LoadOp::Load : LoadOp::Clear;
                    driver->beginRenderPass(half);
                    Rect column;
                    column.x = i * 40;
                    column.width = 40;
                    column.height = 240;
                    driver->setScissor(column);
                    driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                    driver->bindStorageBuffer(1, changing, 0, sizeof(kTwoColors));
                    driver->bindPipeline(storagePipeline);
                    driver->bindVertexBuffer(0, buffer, 0);
                    driver->draw(3, 0);
                    driver->endRenderPass();
                }
                for (int i = 0; i < 6; ++i)
                    CHECK(pixelIs(i * 40 + 20, 120, i % 3 == 0 ? 255 : 0, i % 3 == 1 ? 255 : 0,
                            i % 3 == 2 ? 255 : 0));
                float kept[8] = {};
                CHECK(driver->readBuffer(changing, 0, sizeof(kept), kept));
                CHECK(kept[4] == 0.0f && kept[5] == 0.0f && kept[6] == 1.0f && kept[7] == 1.0f);
                driver->destroy(changing);

                // A buffer a pass read is updated after another one took its slot.
                BufferDesc replacedDesc = colorsDesc;
                replacedDesc.update = BufferUpdate::Dynamic;
                const BufferHandle replaced = driver->createBuffer(replacedDesc);
                const BufferHandle other = driver->createBuffer(replacedDesc);
                const float kGreenColor[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
                const BufferHandle order[3] = { replaced, other, replaced };
                for (int i = 0; i < 3; ++i)
                {
                    if (i == 2)
                        driver->updateBuffer(replaced, 16, kGreenColor, sizeof(kGreenColor));
                    driver->beginRenderPass(black);
                    driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                    driver->bindStorageBuffer(1, order[i], 0, sizeof(kTwoColors));
                    driver->bindPipeline(storagePipeline);
                    driver->bindVertexBuffer(0, buffer, 0);
                    driver->draw(3, 0);
                    driver->endRenderPass();
                }
                CHECK(pixelIs(160, 120, 0, 255, 0));
                driver->destroy(other);
                driver->destroy(replaced);

                // Two pipelines of one layout: the second writes what the first only reads.
                if (driver->caps().storageWritesInGraphics)
                {
                    const ShaderHandle storeFragment = makeShader(driver, store_frag);
                    PipelineDesc storeDesc = wideDesc;
                    storeDesc.vertexBuffers[0].stride = sizeof(float) * 2;
                    storeDesc.vertexShader = storageVertex;
                    storeDesc.fragmentShader = storeFragment;
                    storeDesc.storageBufferCount = 1;
                    storeDesc.storageBuffers[0].name = "Colors";
                    storeDesc.storageBuffers[0].slot = 1;
                    const PipelineHandle storePipeline = driver->createPipeline(storeDesc);
                    CHECK(storePipeline.valid());
                    BufferDesc drawnDesc = colorsDesc;
                    drawnDesc.update = BufferUpdate::Dynamic;
                    const BufferHandle drawn = driver->createBuffer(drawnDesc);
                    driver->beginRenderPass(black);
                    driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                    driver->bindStorageBuffer(1, drawn, 0, sizeof(kTwoColors));
                    driver->bindPipeline(storagePipeline);
                    driver->bindVertexBuffer(0, buffer, 0);
                    driver->draw(3, 0);
                    driver->bindPipeline(storePipeline);
                    driver->draw(3, 0);
                    driver->endRenderPass();
                    const float kWhite[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
                    driver->updateBuffer(drawn, 16, kWhite, sizeof(kWhite));
                    float drawnColors[8] = {};
                    CHECK(driver->readBuffer(drawn, 0, sizeof(drawnColors), drawnColors));
                    CHECK(drawnColors[0] == 0.0f && drawnColors[1] == 1.0f &&
                            drawnColors[4] == 1.0f);
                    driver->destroy(drawn);
                    driver->destroy(storePipeline);
                    driver->destroy(storeFragment);
                }

                driver->beginRenderPass(black);
                driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                driver->bindStorageBuffer(1, colors, 0, sizeof(kTwoColors));
                driver->bindPipeline(storagePipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 0, 0, 255));

                driver->beginRenderPass(black);
                driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                driver->bindPipeline(storagePipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                for (std::uint32_t i = 0; i < 17000; ++i)
                {
                    driver->bindStorageBuffer(1, colors, 0, sizeof(kTwoColors));
                    driver->draw(3, 0);
                }
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 0, 0, 255));
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);
            }

            if (driver->caps().storageBuffersInGraphics)
            {
                const ShaderHandle limitsVertex = makeShader(driver, flat_vert);
                const ShaderHandle limitsFragment = makeShader(driver, limits_frag);
                PipelineDesc limitsDesc = wideDesc;
                limitsDesc.vertexBuffers[0].stride = sizeof(float) * 2;
                limitsDesc.vertexShader = limitsVertex;
                limitsDesc.fragmentShader = limitsFragment;
                static char textureNames[PipelineDesc::kMaxTextures][16];
                static char bufferNames[PipelineDesc::kMaxStorageBuffers][16];
                limitsDesc.textureCount = PipelineDesc::kMaxTextures;
                for (std::uint32_t i = 0; i < PipelineDesc::kMaxTextures; ++i)
                {
                    snprintf(textureNames[i], sizeof(textureNames[i]), "uTexture%u", i);
                    limitsDesc.textures[i].name = textureNames[i];
                    limitsDesc.textures[i].slot = i;
                }
                limitsDesc.storageBufferCount = PipelineDesc::kMaxStorageBuffers;
                for (std::uint32_t i = 0; i < PipelineDesc::kMaxStorageBuffers; ++i)
                {
                    snprintf(bufferNames[i], sizeof(bufferNames[i]), "Buffer%u", i);
                    limitsDesc.storageBuffers[i].name = bufferNames[i];
                    limitsDesc.storageBuffers[i].slot = i;
                }
                CHECK(PipelineDesc::kMaxTextures == 32 && PipelineDesc::kMaxStorageBuffers == 11);
                const PipelineHandle limitsPipeline = driver->createPipeline(limitsDesc);
                CHECK(limitsPipeline.valid());

                TextureHandle limitTextures[PipelineDesc::kMaxTextures];
                for (std::uint32_t i = 0; i < PipelineDesc::kMaxTextures; ++i)
                {
                    const std::uint8_t texel[4] = { static_cast<std::uint8_t>(i + 1), 0, 0, 255 };
                    TextureDesc limitTextureDesc;
                    limitTextureDesc.format = TextureFormat::RGBA8;
                    limitTextureDesc.width = 1;
                    limitTextureDesc.height = 1;
                    limitTextureDesc.data = texel;
                    limitTextures[i] = driver->createTexture(limitTextureDesc);
                    CHECK(limitTextures[i].valid());
                }
                BufferHandle limitBuffers[PipelineDesc::kMaxStorageBuffers];
                for (std::uint32_t i = 0; i < PipelineDesc::kMaxStorageBuffers; ++i)
                {
                    const std::uint32_t value = i + 1;
                    BufferDesc limitBufferDesc;
                    limitBufferDesc.usage = BufferUsage::Storage;
                    limitBufferDesc.size = sizeof(value);
                    limitBufferDesc.data = &value;
                    limitBuffers[i] = driver->createBuffer(limitBufferDesc);
                    CHECK(limitBuffers[i].valid());
                }

                driver->beginRenderPass(black);
                driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                driver->bindPipeline(limitsPipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                for (std::uint32_t i = 0; i < PipelineDesc::kMaxTextures; ++i)
                    driver->bindTexture(i, limitTextures[i], nearest);
                for (std::uint32_t i = 0; i < PipelineDesc::kMaxStorageBuffers; ++i)
                    driver->bindStorageBuffer(i, limitBuffers[i], 0, sizeof(std::uint32_t));
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 255, 255, 0));

                for (std::uint32_t i = 0; i < PipelineDesc::kMaxTextures; ++i)
                    driver->destroy(limitTextures[i]);
                for (std::uint32_t i = 0; i < PipelineDesc::kMaxStorageBuffers; ++i)
                    driver->destroy(limitBuffers[i]);
                driver->destroy(limitsPipeline);
                driver->destroy(limitsFragment);
                driver->destroy(limitsVertex);
            }
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            float asyncResult[4] = { 9, 9, 9, 9 };
            bool asyncReady = false;
            const double asyncStart = nowSeconds();
            for (int i = 0; nowSeconds() - asyncStart < 3.0 && !asyncReady; ++i)
            {
                breathe();
                pump(window);
                driver->beginFrame();
                driver->beginRenderPass(black);
                driver->endRenderPass();
                driver->endFrame();
                driver->present();
                asyncReady = driver->readbackResult(asyncVertices, asyncResult);
            }
            CHECK(asyncReady);
            CHECK(asyncResult[0] == 3.0f && asyncResult[1] == -1.0f && asyncResult[3] == 1.0f);
            driver->destroy(asyncVertices);
            driver->destroy(storagePipeline);
            driver->destroy(storageFragment);
            driver->destroy(storageVertex);
            driver->destroy(colors);
            driver->destroy(wide);
            driver->destroy(onceBuffer);
            driver->destroy(halvesBuffer);
            driver->destroy(gpuArguments);
            driver->destroy(gpuVertices);
            driver->destroy(filled);
            driver->destroy(verticesPipeline);
            driver->destroy(fillPipeline);
            driver->destroy(verticesShader);
            driver->destroy(fillShader);
        }
        printf("compute %d, indirect %d, storage buffers in graphics %d\n", driver->caps().compute,
                driver->caps().indirectDraw, driver->caps().storageBuffersInGraphics);

        {
            PipelineDesc reflectedDesc = texturedPipelineDesc;
            reflectedDesc.fragmentShader = cubeFragment;
            reflectedDesc.uniformBlockCount = 0;
            reflectedDesc.textureCount = 0;
            const PipelineHandle reflected = driver->createPipeline(reflectedDesc);
            CHECK(reflected.valid());

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindPipeline(reflected);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindTexture(3, cubeTexture, nearest);
            driver->bindUniformBuffer(2, params, kParamCubePositiveX * stride, sizeof(Params));
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 0, 0));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(reflected);
        }

        {
            unsigned char cornerTexels[64];
            for (int i = 0; i < 16; ++i)
            {
                const unsigned char texel[4] = { static_cast<unsigned char>(i == 0 ? 255 : 0), 0,
                    static_cast<unsigned char>(i == 0 ? 0 : 255), 255 };
                memcpy(cornerTexels + i * 4, texel, 4);
            }
            TextureDesc cornerDesc;
            cornerDesc.width = 4;
            cornerDesc.height = 4;
            cornerDesc.data = cornerTexels;
            const TextureHandle corner = driver->createTexture(cornerDesc);
            CHECK(corner.valid());
            RenderTarget cornerTarget;
            cornerTarget.texture = corner;
            Rect whole;
            whole.width = 4;
            whole.height = 4;
            Rect leftPixel;
            leftPixel.x = 80;
            leftPixel.y = 120;
            leftPixel.width = 2;
            leftPixel.height = 1;
            Rect rightPixel = leftPixel;
            rightPixel.x = 240;

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(flat);
            driver->bindVertexBuffer(0, quad, 0);
            driver->bindIndexBuffer(quadIndices);
            driver->drawIndexed(6, 0);
            CHECK(!driver->requestReadback(RenderTarget(), leftPixel).valid());
            CHECK(messages == 1);
            messages = 0;
            driver->endRenderPass();
            const ReadbackHandle leftRead = driver->requestReadback(RenderTarget(), leftPixel);
            const ReadbackHandle rightRead = driver->requestReadback(RenderTarget(), rightPixel);
            const ReadbackHandle cornerRead = driver->requestReadback(cornerTarget, whole);
            CHECK(leftRead.valid());
            CHECK(rightRead.valid());
            CHECK(cornerRead.valid());
            unsigned char blocking[64];
            memset(blocking, 7, sizeof(blocking));
            CHECK(driver->readPixels(cornerTarget, whole, blocking));
            driver->endFrame();
            driver->present();

            unsigned char leftResult[8] = { 9, 9, 9, 9, 9, 9, 9, 9 };
            unsigned char rightResult[8] = { 9, 9, 9, 9, 9, 9, 9, 9 };
            unsigned char cornerResult[64];
            memset(cornerResult, 9, sizeof(cornerResult));
            int readbackFrames = 0;
            bool allRead = false;
            const double readbackStart = nowSeconds();
            for (; nowSeconds() - readbackStart < 3.0 && !allRead; ++readbackFrames)
            {
                breathe();
                pump(window);
                driver->beginFrame();
                driver->beginRenderPass(black);
                driver->endRenderPass();
                driver->endFrame();
                driver->present();
                allRead = driver->readbackResult(leftRead, leftResult) &&
                          driver->readbackResult(rightRead, rightResult) &&
                          driver->readbackResult(cornerRead, cornerResult);
            }
            CHECK(allRead);
            CHECK(leftResult[0] == 0 && leftResult[1] == 255 && leftResult[2] == 0);
            CHECK(leftResult[4] == 0 && leftResult[5] == 255 && leftResult[6] == 0);
            CHECK(rightResult[0] == 0 && rightResult[1] == 0 && rightResult[2] == 0);
            CHECK(memcmp(cornerResult, blocking, sizeof(blocking)) == 0);
            int redTexels = 0;
            for (int i = 0; i < 16; ++i)
                if (cornerResult[i * 4] == 255 && cornerResult[i * 4 + 2] == 0) ++redTexels;
            CHECK(redTexels == 1);
            CHECK(driver->readbackResult(cornerRead, cornerResult));
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            printf("readback: ready after %d frames\n", readbackFrames);

            driver->destroy(cornerRead);
            driver->destroy(rightRead);
            driver->destroy(leftRead);
            CHECK(!driver->readbackResult(leftRead, leftResult));
            driver->destroy(corner);
        }

        {
            static TextureHandle manyTextures[256];
            static BufferHandle manyBuffers[256];
            unsigned char greenTexels[16 * 16 * 4];
            for (int i = 0; i < 16 * 16; ++i)
            {
                greenTexels[i * 4 + 0] = 0;
                greenTexels[i * 4 + 1] = 255;
                greenTexels[i * 4 + 2] = 0;
                greenTexels[i * 4 + 3] = 255;
            }
            messages = 0;
            for (int round = 0; round < 3; ++round)
            {
                for (int i = 0; i < 256; ++i)
                {
                    if (manyTextures[i].valid()) continue;
                    TextureDesc manyDesc;
                    manyDesc.width = 16;
                    manyDesc.height = 16 + (i % 5) * 16;
                    manyDesc.mipLevels = (i % 3) == 0 ? 0 : 1;
                    manyDesc.data = i == 255 ? greenTexels : nullptr;
                    manyTextures[i] = driver->createTexture(manyDesc);
                    BufferDesc manyBufferDesc;
                    manyBufferDesc.size = 64 + static_cast<std::uint32_t>(i) * 37;
                    manyBufferDesc.update = (i % 2) ? BufferUpdate::Static : BufferUpdate::Dynamic;
                    manyBuffers[i] = driver->createBuffer(manyBufferDesc);
                    if (!manyTextures[i].valid() || !manyBuffers[i].valid()) ++failures;
                }
                pump(window);
                driver->beginFrame();
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, manyTextures[255], nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 200, 0, 255, 0));
                driver->endFrame();
                driver->present();
                for (int i = round; i < 255; i += 2)
                {
                    driver->destroy(manyTextures[i]);
                    driver->destroy(manyBuffers[i]);
                    manyTextures[i] = TextureHandle();
                    manyBuffers[i] = BufferHandle();
                }
            }
            for (int i = 0; i < 256; ++i)
            {
                driver->destroy(manyTextures[i]);
                driver->destroy(manyBuffers[i]);
            }
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
        }

        const bool offscreen = hasArgument(argc, argv, "offscreen");
        if (offscreen) CHECK(!driver->caps().multipleWindows);
        if (!skipIf(useD3D12 || offscreen, "multiple windows", "an offscreen driver has no windows"))
        {
            CHECK(driver->caps().multipleWindows);
            PlatformWindow* secondWindow = nullptr;
            headless::Surface headlessSecond;
            bool haveSecond = false;
            if (headlessMode)
            {
                headlessSecond.width = 160;
                headlessSecond.height = 120;
                haveSecond = useVulkan ||
                             headless::openSurface(&headlessContext, 160, 120, &headlessSecond);
            }
            else
            {
                WindowConfig secondConfig = config;
                secondConfig.title = "prisma test, second window";
                secondConfig.width = 160;
                secondConfig.height = 120;
                secondWindow = window_create(&secondConfig);
                haveSecond = secondWindow != nullptr;
            }
            CHECK(haveSecond);
            if (haveSecond)
            {
                for (int i = 0; i < 5; ++i) pump(secondWindow);
                contextWindow = window;
                SwapchainDesc secondDesc;
                if (headlessMode)
                {
                    secondDesc.gl = headless::glPlatform(&headlessSecond);
#ifdef PRISMA_TEST_VULKAN
                    secondDesc.vulkan = headless::vulkanPlatform(&headlessSecond);
#endif
                }
                else
                {
                    secondDesc.gl.user = secondWindow;
                    secondDesc.gl.makeCurrent = makeCurrentOn;
                    secondDesc.gl.swapBuffers = swapBuffers;
                    secondDesc.gl.framebufferSize = framebufferSize;
                    secondDesc.vulkan.user = secondWindow;
                    secondDesc.vulkan.instanceExtensions = instanceExtensions;
                    secondDesc.vulkan.createSurface = createSurface;
                    secondDesc.vulkan.framebufferSize = framebufferSize;
                }
                messages = 0;
                const SwapchainHandle second = driver->createSwapchain(secondDesc);
                CHECK(second.valid());
                CHECK(!driver->createSwapchain(SwapchainDesc()).valid());
                CHECK(messages == 1);

                RenderPassDesc secondPass;
                secondPass.swapchain = second;
                RenderTarget secondTarget;
                secondTarget.swapchain = second;
                std::uint32_t secondWidth = 0;
                std::uint32_t secondHeight = 0;
                if (headlessMode)
                {
                    secondWidth = headlessSecond.width;
                    secondHeight = headlessSecond.height;
                }
                else
                    framebufferSize(secondWindow, &secondWidth, &secondHeight);
                Rect leftSide;
                leftSide.x = static_cast<std::int32_t>(secondWidth / 4);
                leftSide.y = static_cast<std::int32_t>(secondHeight / 2);
                leftSide.width = 1;
                leftSide.height = 1;
                Rect rightSide = leftSide;
                rightSide.x = static_cast<std::int32_t>(secondWidth * 3 / 4);

                messages = 0;
                for (int frame = 0; frame < 4; ++frame)
                {
                    pump(window);
                    pump(secondWindow);
                    driver->beginFrame();
                    driver->beginRenderPass(black);
                    driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
                    driver->bindPipeline(flat);
                    driver->bindVertexBuffer(0, buffer, 0);
                    driver->draw(3, 0);
                    driver->endRenderPass();
                    CHECK(pixelIs(240, 120, 0, 255, 0));
                    CHECK(pixelIs(80, 120, 0, 255, 0));
                    if (frame != 2)
                    {
                        driver->beginRenderPass(secondPass);
                        driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
                        driver->bindPipeline(flat);
                        driver->bindVertexBuffer(0, quad, 0);
                        driver->bindIndexBuffer(quadIndices);
                        driver->drawIndexed(6, 0);
                        driver->endRenderPass();

                        unsigned char leftPixel[4] = { 9, 9, 9, 9 };
                        unsigned char rightPixel[4] = { 9, 9, 9, 9 };
                        CHECK(driver->readPixels(secondTarget, leftSide, leftPixel));
                        CHECK(driver->readPixels(secondTarget, rightSide, rightPixel));
                        CHECK(leftPixel[0] == 255 && leftPixel[1] == 0 && leftPixel[2] == 0);
                        CHECK(rightPixel[0] == 0 && rightPixel[1] == 0 && rightPixel[2] == 0);
                    }
                    driver->endFrame();
                    driver->present();
                }
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);

                driver->destroy(second);
                messages = 0;
                pump(window);
                driver->beginFrame();
                driver->beginRenderPass(secondPass);
                CHECK(messages == 1);
                driver->endRenderPass();
                driver->beginRenderPass(black);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 0, 0, 0));
                driver->endFrame();
                driver->present();
                CHECK(messages == 1);
                if (secondWindow) window_destroy(secondWindow);
                else
                    headless::closeSurface(&headlessSecond);
            }
        }

        CHECK(driver->caps().geometryShaders || desc.webProfile);
        if (driver->caps().geometryShaders)
        {
            const ShaderHandle pointsGeometry = makeShader(driver, points_geom);
            const ShaderHandle adjacencyGeometry = makeShader(driver, adjacency_geom);
            CHECK(pointsGeometry.valid());
            CHECK(adjacencyGeometry.valid());

            const float kPoint[2] = { 0.0f, 0.0f };
            BufferDesc pointDesc;
            pointDesc.size = sizeof(kPoint);
            pointDesc.data = kPoint;
            const BufferHandle pointBuffer = driver->createBuffer(pointDesc);
            const float kAdjacent[12] = { -1.0f, -1.0f, -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, -1.0f,
                -1.0f, 3.0f, -1.0f, -1.0f };
            BufferDesc adjacentDesc;
            adjacentDesc.size = sizeof(kAdjacent);
            adjacentDesc.data = kAdjacent;
            const BufferHandle adjacentBuffer = driver->createBuffer(adjacentDesc);
            CHECK(pointBuffer.valid());
            CHECK(adjacentBuffer.valid());

            PipelineDesc geometryDesc = flatPipelineDesc;
            geometryDesc.targets = TargetFormats();
            geometryDesc.blend = false;
            geometryDesc.depthTest = false;
            geometryDesc.topology = Topology::Points;
            geometryDesc.geometryShader = pointsGeometry;
            const PipelineHandle pointsPipeline = driver->createPipeline(geometryDesc);
            geometryDesc.depthTest = true;
            const PipelineHandle pointsDepthPipeline = driver->createPipeline(geometryDesc);
            geometryDesc.depthTest = false;
            geometryDesc.topology = Topology::TrianglesAdjacency;
            geometryDesc.geometryShader = adjacencyGeometry;
            const PipelineHandle adjacencyPipeline = driver->createPipeline(geometryDesc);
            CHECK(pointsPipeline.valid());
            CHECK(pointsDepthPipeline.valid());
            CHECK(adjacencyPipeline.valid());

            messages = 0;
            geometryDesc.geometryShader = ShaderHandle();
            CHECK(!driver->createPipeline(geometryDesc).valid());
            CHECK(messages == 1);
            geometryDesc.topology = Topology::Points;
            geometryDesc.geometryShader = flatFragment;
            CHECK(!driver->createPipeline(geometryDesc).valid());
            CHECK(messages == 2);

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamQuad * stride, sizeof(Params));
            driver->bindPipeline(pointsPipeline);
            driver->bindVertexBuffer(0, pointBuffer, 0);
            driver->draw(1, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 0, 255));
            CHECK(pixelIs(210, 120, 255, 0, 255));
            CHECK(pixelIs(270, 120, 0, 0, 0));
            CHECK(pixelIs(20, 20, 0, 0, 0));

            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamQuad * stride, sizeof(Params));
            driver->bindPipeline(pointsDepthPipeline);
            driver->bindVertexBuffer(0, pointBuffer, 0);
            driver->draw(1, 0);
            driver->bindUniformBuffer(2, params, kParamGreenMid * stride, sizeof(Params));
            driver->bindPipeline(flatDepth);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 0, 255));
            CHECK(pixelIs(270, 120, 0, 255, 0));

            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindPipeline(adjacencyPipeline);
            driver->bindVertexBuffer(0, adjacentBuffer, 0);
            driver->draw(6, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 0, 255, 0));
            CHECK(pixelIs(20, 20, 0, 255, 0));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            driver->destroy(adjacencyPipeline);
            driver->destroy(pointsDepthPipeline);
            driver->destroy(pointsPipeline);
            driver->destroy(adjacentBuffer);
            driver->destroy(pointBuffer);
            driver->destroy(adjacencyGeometry);
            driver->destroy(pointsGeometry);
        }

        CHECK(driver->caps().tessellation || desc.webProfile);
        if (driver->caps().tessellation)
        {
            CHECK(driver->caps().maxPatchControlPoints >= 3);
            const ShaderHandle notchControl = makeShader(driver, notch_tesc);
            const ShaderHandle notchEvaluation = makeShader(driver, notch_tese);
            CHECK(notchControl.valid());
            CHECK(notchEvaluation.valid());

            const float kTriangle[6] = { -1.0f, -1.0f, 1.0f, -1.0f, 0.0f, 1.0f };
            BufferDesc triangleDesc;
            triangleDesc.size = sizeof(kTriangle);
            triangleDesc.data = kTriangle;
            const BufferHandle triangleBuffer = driver->createBuffer(triangleDesc);
            CHECK(triangleBuffer.valid());

            PipelineDesc patchDesc = flatPipelineDesc;
            patchDesc.targets = TargetFormats();
            patchDesc.blend = false;
            patchDesc.depthTest = false;
            patchDesc.topology = Topology::Patches;
            patchDesc.patchControlPoints = 3;
            patchDesc.tessControlShader = notchControl;
            patchDesc.tessEvalShader = notchEvaluation;
            const PipelineHandle patchPipeline = driver->createPipeline(patchDesc);
            patchDesc.depthTest = true;
            const PipelineHandle patchDepthPipeline = driver->createPipeline(patchDesc);
            CHECK(patchPipeline.valid());
            CHECK(patchDepthPipeline.valid());

            messages = 0;
            PipelineDesc badPatch = patchDesc;
            badPatch.patchControlPoints = 0;
            CHECK(!driver->createPipeline(badPatch).valid());
            CHECK(messages == 1);
            badPatch = patchDesc;
            badPatch.topology = Topology::Triangles;
            CHECK(!driver->createPipeline(badPatch).valid());
            CHECK(messages == 2);
            badPatch = patchDesc;
            badPatch.tessEvalShader = ShaderHandle();
            CHECK(!driver->createPipeline(badPatch).valid());
            CHECK(messages == 3);
            badPatch = patchDesc;
            badPatch.tessControlShader = notchEvaluation;
            CHECK(!driver->createPipeline(badPatch).valid());
            CHECK(messages == 4);
            badPatch = patchDesc;
            badPatch.patchControlPoints = driver->caps().maxPatchControlPoints + 1;
            CHECK(!driver->createPipeline(badPatch).valid());
            CHECK(messages == 5);

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamLevelOne * stride, sizeof(Params));
            driver->bindPipeline(patchPipeline);
            driver->bindVertexBuffer(0, triangleBuffer, 0);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 255, 0));
            CHECK(pixelIs(160, 20, 255, 255, 0));
            CHECK(pixelIs(300, 200, 0, 0, 0));

            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamLevelTwo * stride, sizeof(Params));
            driver->bindPipeline(patchPipeline);
            driver->bindVertexBuffer(0, triangleBuffer, 0);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 255, 0));
            CHECK(pixelIs(160, 90, 255, 255, 0));
            CHECK(pixelIs(160, 20, 0, 0, 0));

            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamLevelOne * stride, sizeof(Params));
            driver->bindPipeline(patchDepthPipeline);
            driver->bindVertexBuffer(0, triangleBuffer, 0);
            driver->draw(3, 0);
            driver->bindUniformBuffer(2, params, kParamGreenMid * stride, sizeof(Params));
            driver->bindPipeline(flatDepth);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(pixelIs(160, 120, 255, 255, 0));
            CHECK(pixelIs(300, 200, 0, 255, 0));
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            driver->destroy(patchDepthPipeline);
            driver->destroy(patchPipeline);
            driver->destroy(triangleBuffer);
            driver->destroy(notchEvaluation);
            driver->destroy(notchControl);
        }

        if (driver->caps().tessellation)
        {
            // Patches against the same triangles drawn without tessellation, back faces culled, to
            // the window and to a texture: the tessellated shapes must cover the same pixels
            // (vertex order and the flip of texture targets) with the same interpolated colours.
            // Outputs the next stage does not read: the vertex shader's, the quad control shader's
            // and the triangle evaluation shader's.
            const ShaderHandle varyVertex = makeShader(driver, vary_vert);
            const ShaderHandle varyFragment = makeShader(driver, instanced_frag);
            const ShaderHandle triControl = makeShader(driver, vary_tri_tesc);
            const ShaderHandle triEvaluation = makeShader(driver, vary_tri_tese);
            const ShaderHandle quadControl = makeShader(driver, vary_quad_tesc);
            const ShaderHandle quadEvaluation = makeShader(driver, vary_quad_tese);
            CHECK(varyVertex.valid() && varyFragment.valid());
            CHECK(triControl.valid() && triEvaluation.valid());
            CHECK(quadControl.valid() && quadEvaluation.valid());

            // Left counter-clockwise (front), right clockwise (back); triangles above, quads below.
            const float kTriangles[12] = { -0.9f, 0.1f, -0.1f, 0.1f, -0.5f, 0.9f, 0.1f, 0.1f, 0.5f,
                0.9f, 0.9f, 0.1f };
            const float kQuadPatches[16] = { -0.9f, -0.9f, -0.1f, -0.9f, -0.1f, -0.1f, -0.9f, -0.1f,
                0.1f, -0.9f, 0.1f, -0.1f, 0.9f, -0.1f, 0.9f, -0.9f };
            float quadTriangles[24];
            for (int q = 0; q < 2; ++q)
            {
                const int corners[6] = { 0, 1, 2, 0, 2, 3 };
                for (int c = 0; c < 6; ++c)
                {
                    quadTriangles[(q * 6 + c) * 2] = kQuadPatches[(q * 4 + corners[c]) * 2];
                    quadTriangles[(q * 6 + c) * 2 + 1] = kQuadPatches[(q * 4 + corners[c]) * 2 + 1];
                }
            }
            BufferDesc shapeDesc;
            shapeDesc.size = sizeof(kTriangles);
            shapeDesc.data = kTriangles;
            const BufferHandle triangles = driver->createBuffer(shapeDesc);
            shapeDesc.size = sizeof(kQuadPatches);
            shapeDesc.data = kQuadPatches;
            const BufferHandle quadPatches = driver->createBuffer(shapeDesc);
            shapeDesc.size = sizeof(quadTriangles);
            shapeDesc.data = quadTriangles;
            const BufferHandle quadPlain = driver->createBuffer(shapeDesc);
            CHECK(triangles.valid() && quadPatches.valid() && quadPlain.valid());

            TextureDesc shapeTargetDesc;
            shapeTargetDesc.width = 64;
            shapeTargetDesc.height = 64;
            shapeTargetDesc.usage = kTextureSampled | kTextureRenderTarget;
            const TextureHandle shapeTexture = driver->createTexture(shapeTargetDesc);
            CHECK(shapeTexture.valid());
            RenderPassDesc texturePass;
            texturePass.colors[0].texture = shapeTexture;
            texturePass.colorCount = 1;

            for (int onTexture = 0; onTexture < 2; ++onTexture)
            {
                PipelineDesc plainDesc;
                plainDesc.vertexShader = varyVertex;
                plainDesc.fragmentShader = varyFragment;
                plainDesc.vertexBuffers[0].stride = sizeof(float) * 2;
                plainDesc.vertexBufferCount = 1;
                plainDesc.attributeCount = 1;
                plainDesc.attributes[0].format = VertexFormat::Float2;
                plainDesc.cullMode = CullMode::Back;
                if (onTexture)
                {
                    plainDesc.targets.window = false;
                    plainDesc.targets.colorCount = 1;
                    plainDesc.targets.colors[0] = TextureFormat::RGBA8;
                }
                PipelineDesc triDesc = plainDesc;
                triDesc.uniformBlockCount = 1;
                triDesc.uniformBlocks[0].name = "Params";
                triDesc.uniformBlocks[0].slot = 2;
                triDesc.topology = Topology::Patches;
                triDesc.patchControlPoints = 3;
                triDesc.tessControlShader = triControl;
                triDesc.tessEvalShader = triEvaluation;
                PipelineDesc quadDesc = triDesc;
                quadDesc.patchControlPoints = 4;
                quadDesc.tessControlShader = quadControl;
                quadDesc.tessEvalShader = quadEvaluation;
                const PipelineHandle plainPipeline = driver->createPipeline(plainDesc);
                const PipelineHandle triPipeline = driver->createPipeline(triDesc);
                const PipelineHandle quadPipeline = driver->createPipeline(quadDesc);
                CHECK(plainPipeline.valid() && triPipeline.valid() && quadPipeline.valid());

                const int width = onTexture ? 64 : 320;
                const int height = onTexture ? 64 : 240;
                RenderTarget target;
                if (onTexture) target.texture = shapeTexture;
                Rect rect;
                rect.width = width;
                rect.height = height;
                ct::Vector<unsigned char> images[3];
                messages = 0;
                pump(window);
                driver->beginFrame();
                for (int image = 0; image < 3; ++image)
                {
                    driver->beginRenderPass(onTexture ? texturePass : black);
                    if (image == 0)
                    {
                        driver->bindPipeline(plainPipeline);
                        driver->bindVertexBuffer(0, triangles, 0);
                        driver->draw(6, 0);
                        driver->bindVertexBuffer(0, quadPlain, 0);
                        driver->draw(12, 0);
                    }
                    else
                    {
                        const int level = image == 1 ? kParamLevelOne : kParamLevelTwo;
                        driver->bindUniformBuffer(2, params, level * stride, sizeof(Params));
                        driver->bindPipeline(triPipeline);
                        driver->bindVertexBuffer(0, triangles, 0);
                        driver->draw(6, 0);
                        driver->bindPipeline(quadPipeline);
                        driver->bindVertexBuffer(0, quadPatches, 0);
                        driver->draw(8, 0);
                    }
                    driver->endRenderPass();
                    images[image].resize(static_cast<std::size_t>(width) * height * 4);
                    CHECK(driver->readPixels(target, rect, images[image].data()));
                }
                driver->endFrame();
                driver->present();
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);

                const unsigned char* plain = images[0].data();
                auto covered = [&](int x, int y)
                {
                    const unsigned char* texel = plain + (y * width + x) * 4;
                    return texel[0] + texel[1] + texel[2] > 0;
                };
                int left = 0;
                int right = 0;
                for (int y = 0; y < height; ++y)
                    for (int x = 0; x < width; ++x)
                        if (covered(x, y)) ++(x < width / 2 ? left : right);
                CHECK(left > width * height / 8);
                CHECK(right == 0);
                for (int image = 1; image < 3; ++image)
                {
                    int wrong = 0;
                    for (int y = 0; y < height; ++y)
                    {
                        for (int x = 0; x < width; ++x)
                        {
                            const unsigned char* a = plain + (y * width + x) * 4;
                            const unsigned char* b = images[image].data() + (y * width + x) * 4;
                            bool same = true;
                            for (int c = 0; c < 3; ++c)
                                same = same && a[c] - b[c] >= -2 && a[c] - b[c] <= 2;
                            if (same) continue;
                            // With level 2 the vertices on the outer edges are interpolated
                            // positions, so pixels on the shape's edge may fall either way.
                            const bool edge =
                                    image == 2 &&
                                    (x == 0 || y == 0 || x == width - 1 || y == height - 1 ||
                                            covered(x - 1, y) != covered(x, y) ||
                                            covered(x + 1, y) != covered(x, y) ||
                                            covered(x, y - 1) != covered(x, y) ||
                                            covered(x, y + 1) != covered(x, y));
                            if (edge) continue;
                            if (wrong++ < 4)
                                printf("tessellation %s level %d: pixel (%d,%d) is %d,%d,%d, "
                                       "without tessellation %d,%d,%d\n",
                                        onTexture ? "texture" : "window", image, x, y, b[0], b[1],
                                        b[2], a[0], a[1], a[2]);
                        }
                    }
                    CHECK(wrong == 0);
                }

                driver->destroy(quadPipeline);
                driver->destroy(triPipeline);
                driver->destroy(plainPipeline);
            }

            driver->destroy(shapeTexture);
            driver->destroy(quadPlain);
            driver->destroy(quadPatches);
            driver->destroy(triangles);
            driver->destroy(quadEvaluation);
            driver->destroy(quadControl);
            driver->destroy(triEvaluation);
            driver->destroy(triControl);
            driver->destroy(varyFragment);
            driver->destroy(varyVertex);
        }

        {
            struct FloatCase
            {
                TextureFormat format;
                const void* data;
                int red;
                int green;
                int blue;
            };
            static const std::uint16_t kHalfRed[1] = { 0x3800 };
            static const std::uint16_t kHalfRedGreen[2] = { 0x3400, 0x3A00 };
            static const float kSingleRed[1] = { 0.5f };
            static const float kSingleRedGreen[2] = { 0.25f, 0.75f };
            static const float kSingleAll[4] = { 2.0f, 0.5f, 0.25f, 1.0f };
            const FloatCase cases[5] = {
                { TextureFormat::R16F, kHalfRed, 128, 0, 0 },
                { TextureFormat::RG16F, kHalfRedGreen, 64, 191, 0 },
                { TextureFormat::R32F, kSingleRed, 128, 0, 0 },
                { TextureFormat::RG32F, kSingleRedGreen, 64, 191, 0 },
                { TextureFormat::RGBA32F, kSingleAll, 255, 128, 64 },
            };

            messages = 0;
            pump(window);
            driver->beginFrame();
            for (int i = 0; i < 5; ++i)
            {
                TextureDesc floatDesc;
                floatDesc.format = cases[i].format;
                floatDesc.width = 1;
                floatDesc.height = 1;
                floatDesc.data = cases[i].data;
                const TextureHandle floatTexture = driver->createTexture(floatDesc);
                CHECK(floatTexture.valid());
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, floatTexture, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, cases[i].red, cases[i].green, cases[i].blue, 2));
                driver->destroy(floatTexture);
            }

            const TextureFormat targetFormats[5] = { TextureFormat::R16F, TextureFormat::RG16F,
                TextureFormat::R32F, TextureFormat::RG32F, TextureFormat::RGBA32F };
            const int expectedGreen[5] = { 0, 128, 0, 128, 128 };
            const int expectedBlue[5] = { 0, 0, 0, 0, 128 };
            for (int i = 0; i < 5; ++i)
            {
                TextureDesc targetDesc;
                targetDesc.format = targetFormats[i];
                targetDesc.width = 4;
                targetDesc.height = 4;
                targetDesc.usage = kTextureSampled | kTextureRenderTarget;
                messages = 0;
                const TextureHandle floatTarget = driver->createTexture(targetDesc);
                if (!driver->caps().floatColorTargets)
                {
                    CHECK(!floatTarget.valid());
                    CHECK(messages == 1);
                    continue;
                }
                CHECK(floatTarget.valid());
                PipelineDesc floatPipelineDesc = flatPipelineDesc;
                floatPipelineDesc.blend = false;
                floatPipelineDesc.depthTest = false;
                floatPipelineDesc.targets = TargetFormats();
                floatPipelineDesc.targets.window = false;
                floatPipelineDesc.targets.colorCount = 1;
                floatPipelineDesc.targets.colors[0] = targetFormats[i];
                const PipelineHandle floatPipeline = driver->createPipeline(floatPipelineDesc);
                CHECK(floatPipeline.valid());
                RenderPassDesc floatPass;
                floatPass.colors[0].texture = floatTarget;
                floatPass.colorCount = 1;
                driver->beginRenderPass(floatPass);
                driver->bindUniformBuffer(2, params, kParamHalf * stride, sizeof(Params));
                driver->bindPipeline(floatPipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                driver->beginRenderPass(black);
                driver->bindPipeline(textured);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, floatTarget, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 128, expectedGreen[i], expectedBlue[i], 2));
                driver->destroy(floatPipeline);
                driver->destroy(floatTarget);
            }
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            TextureDesc storageDesc;
            storageDesc.format = TextureFormat::R32UInt;
            storageDesc.width = 4;
            storageDesc.height = 4;
            storageDesc.usage = kTextureSampled | kTextureStorage;
            const TextureHandle unsignedStorage = driver->createTexture(storageDesc);
            CHECK(unsignedStorage.valid() == driver->caps().compute);
            driver->destroy(unsignedStorage);
            storageDesc.format = TextureFormat::RGBA32UInt;
            const TextureHandle wideStorage = driver->createTexture(storageDesc);
            CHECK(wideStorage.valid() == driver->caps().compute);
            driver->destroy(wideStorage);
            CHECK(!driver->caps().compute ||
                    (driver->caps().maxComputeInvocations >= 128 &&
                            driver->caps().maxComputeOutputResources >= 8));
            printf("float formats: colour targets %d, linear 32-bit filtering %d\n",
                    driver->caps().floatColorTargets, driver->caps().floatLinearFiltering);
        }

        {
            TextureDesc coverageMsaaDesc;
            coverageMsaaDesc.width = 16;
            coverageMsaaDesc.height = 16;
            coverageMsaaDesc.samples = 4;
            coverageMsaaDesc.usage = kTextureRenderTarget;
            const TextureHandle coverageMsaa = driver->createTexture(coverageMsaaDesc);
            TextureDesc coverageResolvedDesc;
            coverageResolvedDesc.width = 16;
            coverageResolvedDesc.height = 16;
            coverageResolvedDesc.usage = kTextureSampled | kTextureRenderTarget;
            const TextureHandle coverageResolved = driver->createTexture(coverageResolvedDesc);
            CHECK(coverageMsaa.valid());
            CHECK(coverageResolved.valid());

            PipelineDesc coverageDesc = flatPipelineDesc;
            coverageDesc.blend = false;
            coverageDesc.depthTest = false;
            coverageDesc.targets = TargetFormats();
            coverageDesc.targets.window = false;
            coverageDesc.targets.colorCount = 1;
            coverageDesc.targets.colors[0] = TextureFormat::RGBA8;
            coverageDesc.targets.samples = 4;
            const PipelineHandle plainCoverage = driver->createPipeline(coverageDesc);
            coverageDesc.alphaToCoverage = true;
            const PipelineHandle alphaCoverage = driver->createPipeline(coverageDesc);
            CHECK(plainCoverage.valid());
            CHECK(alphaCoverage.valid());

            RenderPassDesc coveragePass;
            coveragePass.colors[0].texture = coverageMsaa;
            coveragePass.colorCount = 1;
            coveragePass.resolves[0].texture = coverageResolved;
            coveragePass.colorStore = StoreOp::Discard;
            RenderTarget coverageTarget;
            coverageTarget.texture = coverageResolved;
            Rect coveragePixel;
            coveragePixel.x = 8;
            coveragePixel.y = 8;
            coveragePixel.width = 1;
            coveragePixel.height = 1;

            messages = 0;
            pump(window);
            driver->beginFrame();
            unsigned char plainResult[4] = { 0, 0, 0, 0 };
            unsigned char alphaResult[4] = { 0, 0, 0, 0 };
            driver->beginRenderPass(coveragePass);
            driver->bindUniformBuffer(2, params, kParamCoverage * stride, sizeof(Params));
            driver->bindPipeline(plainCoverage);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(driver->readPixels(coverageTarget, coveragePixel, plainResult));
            driver->beginRenderPass(coveragePass);
            driver->bindUniformBuffer(2, params, kParamCoverage * stride, sizeof(Params));
            driver->bindPipeline(alphaCoverage);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->draw(3, 0);
            driver->endRenderPass();
            CHECK(driver->readPixels(coverageTarget, coveragePixel, alphaResult));
            driver->endFrame();
            driver->present();
            CHECK(plainResult[0] == 255);
            CHECK(alphaResult[0] > 60 && alphaResult[0] < 200);
            CHECK(alphaResult[1] == 0 && alphaResult[2] == 0);
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            printf("alpha to coverage: plain %d, enabled %d\n", plainResult[0], alphaResult[0]);

            driver->destroy(alphaCoverage);
            driver->destroy(plainCoverage);
            driver->destroy(coverageResolved);
            driver->destroy(coverageMsaa);
        }

        CHECK(driver->caps().independentBlend || desc.webProfile);
        if (driver->caps().independentBlend)
        {
            TextureDesc blendTargetDesc;
            blendTargetDesc.width = 4;
            blendTargetDesc.height = 4;
            blendTargetDesc.usage = kTextureSampled | kTextureRenderTarget;
            const TextureHandle blendFirst = driver->createTexture(blendTargetDesc);
            const TextureHandle blendSecond = driver->createTexture(blendTargetDesc);
            CHECK(blendFirst.valid());
            CHECK(blendSecond.valid());

            PipelineDesc sharedDesc = twoTargetsPipelineDesc;
            sharedDesc.blend = true;
            sharedDesc.srcColor = BlendFactor::One;
            sharedDesc.dstColor = BlendFactor::One;
            sharedDesc.srcAlpha = BlendFactor::One;
            sharedDesc.dstAlpha = BlendFactor::Zero;
            const PipelineHandle sharedBlend = driver->createPipeline(sharedDesc);
            PipelineDesc separateDesc = sharedDesc;
            separateDesc.independentBlend = true;
            separateDesc.targetBlend[0].blend = true;
            separateDesc.targetBlend[0].srcColor = BlendFactor::One;
            separateDesc.targetBlend[0].dstColor = BlendFactor::One;
            separateDesc.targetBlend[0].srcAlpha = BlendFactor::One;
            separateDesc.targetBlend[1].blend = true;
            separateDesc.targetBlend[1].srcColor = BlendFactor::Zero;
            separateDesc.targetBlend[1].dstColor = BlendFactor::One;
            separateDesc.targetBlend[1].srcAlpha = BlendFactor::Zero;
            separateDesc.targetBlend[1].dstAlpha = BlendFactor::One;
            const PipelineHandle separateBlend = driver->createPipeline(separateDesc);
            CHECK(sharedBlend.valid());
            CHECK(separateBlend.valid());

            RenderPassDesc blendPass;
            blendPass.colors[0].texture = blendFirst;
            blendPass.colors[1].texture = blendSecond;
            blendPass.colorCount = 2;
            blendPass.clearColor[0] = 0.25f;
            blendPass.clearColor[1] = 0.25f;
            blendPass.clearColor[2] = 0.25f;
            RenderTarget firstTarget;
            firstTarget.texture = blendFirst;
            RenderTarget secondTarget;
            secondTarget.texture = blendSecond;
            Rect blendPixel;
            blendPixel.x = 2;
            blendPixel.y = 2;
            blendPixel.width = 1;
            blendPixel.height = 1;

            const PipelineHandle order[3] = { sharedBlend, separateBlend, sharedBlend };
            const int expectedSecond[3][3] = { { 64, 255, 64 }, { 64, 64, 64 }, { 64, 255, 64 } };
            messages = 0;
            pump(window);
            driver->beginFrame();
            for (int i = 0; i < 3; ++i)
            {
                driver->beginRenderPass(blendPass);
                driver->bindPipeline(order[i]);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                unsigned char one[4] = { 0, 0, 0, 0 };
                unsigned char two[4] = { 0, 0, 0, 0 };
                CHECK(driver->readPixels(firstTarget, blendPixel, one));
                CHECK(driver->readPixels(secondTarget, blendPixel, two));
                CHECK(one[0] == 255 && one[1] == 64 && one[2] == 64);
                CHECK(two[0] == expectedSecond[i][0] && two[1] == expectedSecond[i][1] &&
                        two[2] == expectedSecond[i][2]);
            }
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);

            PipelineDesc maskedDesc = twoTargetsPipelineDesc;
            maskedDesc.independentBlend = true;
            maskedDesc.targetBlend[1].colorMask = kColorBlue;
            const PipelineHandle maskedTarget = driver->createPipeline(maskedDesc);
            CHECK(maskedTarget.valid());
            messages = 0;
            pump(window);
            driver->beginFrame();
            for (int i = 0; i < 3; ++i)
            {
                driver->beginRenderPass(blendPass);
                driver->bindPipeline(maskedTarget);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                unsigned char one[4] = { 0, 0, 0, 0 };
                unsigned char two[4] = { 0, 0, 0, 0 };
                CHECK(driver->readPixels(firstTarget, blendPixel, one));
                CHECK(driver->readPixels(secondTarget, blendPixel, two));
                CHECK(one[0] == 255 && one[1] == 0 && one[2] == 0);
                CHECK(two[0] == 64 && two[1] == 64 && two[2] == 0);
            }
            driver->endFrame();
            driver->present();
            CHECK(messages == 0);
            if (messages) printf("unexpected: %s\n", lastMessage);
            driver->destroy(maskedTarget);

            driver->destroy(separateBlend);
            driver->destroy(sharedBlend);
            driver->destroy(blendSecond);
            driver->destroy(blendFirst);
        }

        if (driver->caps().storageWritesInGraphics)
        {
            const ShaderHandle countFragment = makeShader(driver, count_frag);
            CHECK(countFragment.valid());
            const std::uint32_t zero = 0;
            BufferDesc counterDesc;
            counterDesc.usage = BufferUsage::Storage;
            counterDesc.size = sizeof(std::uint32_t);
            counterDesc.data = &zero;
            const BufferHandle counter = driver->createBuffer(counterDesc);
            CHECK(counter.valid());

            PipelineDesc countDesc = flatPipelineDesc;
            countDesc.targets = TargetFormats();
            countDesc.blend = false;
            countDesc.depthTest = false;
            countDesc.fragmentShader = countFragment;
            countDesc.storageBufferCount = 1;
            countDesc.storageBuffers[0].name = "Counter";
            countDesc.storageBuffers[0].slot = 0;
            const PipelineHandle countPipeline = driver->createPipeline(countDesc);
            CHECK(countPipeline.valid());

            messages = 0;
            pump(window);
            driver->beginFrame();
            driver->beginRenderPass(black);
            driver->bindUniformBuffer(2, params, kParamGreen * stride, sizeof(Params));
            driver->bindStorageBuffer(0, counter, 0, sizeof(std::uint32_t));
            driver->bindPipeline(countPipeline);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->draw(3, 0);
            driver->endRenderPass();
            std::uint32_t covered = 0;
            CHECK(driver->readBuffer(counter, 0, sizeof(covered), &covered));
            driver->endFrame();
            driver->present();
            CHECK(covered == 320u * 240u);
            CHECK(messages == 0);
            printf("fragment shader counted %u pixels\n", covered);

            driver->destroy(countPipeline);
            driver->destroy(counter);
            driver->destroy(countFragment);
        }

        CHECK(driver->caps().occlusionQueries);
        const QueryHandle visibleQuery = driver->createQuery(QueryType::Occlusion);
        const QueryHandle hiddenQuery = driver->createQuery(QueryType::Occlusion);
        const QueryHandle timeQuery = driver->createQuery(QueryType::Time);
        CHECK(visibleQuery.valid());
        CHECK(hiddenQuery.valid());
        CHECK(timeQuery.valid() == driver->caps().timerQueries);

        std::uint64_t visibleResult = 7;
        std::uint64_t hiddenResult = 7;
        std::uint64_t timeResult = 0;
        CHECK(!driver->queryResult(visibleQuery, &visibleResult));
        CHECK(!driver->queryResult(QueryHandle(), &visibleResult));

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginQuery(visibleQuery);
        CHECK(messages == 1);
        driver->endQuery(visibleQuery);
        CHECK(messages == 2);
        driver->beginRenderPass(black);
        driver->beginQuery(visibleQuery);
        driver->beginQuery(hiddenQuery);
        CHECK(messages == 3);
        driver->beginQuery(visibleQuery);
        CHECK(messages == 4);
        driver->endQuery(visibleQuery);
        driver->endRenderPass();
        driver->endFrame();
        driver->present();
        CHECK(messages == 4);

        messages = 0;
        bool visibleReady = false;
        bool hiddenReady = false;
        bool timeReady = !timeQuery.valid();
        int queryFrames = 0;
        const double queryStart = nowSeconds();
        for (; nowSeconds() - queryStart < 3.0 &&
                !(visibleReady && hiddenReady && timeReady && queryFrames >= 6);
                ++queryFrames)
        {
            breathe();
            pump(window);
            driver->beginFrame();
            if (timeQuery.valid()) driver->beginQuery(timeQuery);
            driver->beginRenderPass(black);
            driver->bindPipeline(flatDepth);
            driver->bindVertexBuffer(0, buffer, 0);
            driver->bindUniformBuffer(2, params, kParamNearBlue * stride, sizeof(Params));
            driver->beginQuery(visibleQuery);
            driver->draw(3, 0);
            driver->endQuery(visibleQuery);
            driver->bindUniformBuffer(2, params, kParamFarRed * stride, sizeof(Params));
            driver->beginQuery(hiddenQuery);
            driver->draw(3, 0);
            driver->endQuery(hiddenQuery);
            driver->endRenderPass();
            if (timeQuery.valid()) driver->endQuery(timeQuery);
            driver->endFrame();
            driver->present();

            visibleReady = driver->queryResult(visibleQuery, &visibleResult);
            hiddenReady = driver->queryResult(hiddenQuery, &hiddenResult);
            if (timeQuery.valid()) timeReady = driver->queryResult(timeQuery, &timeResult);
        }
        CHECK(visibleReady);
        CHECK(hiddenReady);
        CHECK(timeReady);
        CHECK(visibleResult == 1);
        CHECK(hiddenResult == 0);
        if (timeQuery.valid())
        {
            CHECK(timeResult > 0);
            CHECK(timeResult < 1000000000ull);
        }
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);
        printf("queries: ready after %d frames, gpu time %llu ns\n", queryFrames,
                static_cast<unsigned long long>(timeResult));

        messages = 0;
        pump(window);
        driver->beginFrame();
        if (timeQuery.valid()) driver->beginQuery(timeQuery);
        driver->beginRenderPass(black);
        driver->bindPipeline(flat);
        driver->bindVertexBuffer(0, buffer, 0);
        driver->bindUniformBuffer(2, params, kParamNearBlue * stride, sizeof(Params));
        for (int twice = 0; twice < 2; ++twice)
        {
            driver->beginQuery(visibleQuery);
            driver->draw(3, 0);
            driver->endQuery(visibleQuery);
        }
        driver->endRenderPass();
        if (timeQuery.valid()) driver->endQuery(timeQuery);
        visibleResult = 7;
        CHECK(driver->queryResult(visibleQuery, &visibleResult, true));
        CHECK(visibleResult == 1);
        if (timeQuery.valid()) CHECK(driver->queryResult(timeQuery, &timeResult, true));
        driver->endFrame();
        driver->present();
        CHECK(messages == 0);
        if (messages) printf("unexpected: %s\n", lastMessage);

        {
            TextureDesc integerDesc;
            integerDesc.format = TextureFormat::R32UInt;
            integerDesc.width = 4;
            integerDesc.height = 4;
            integerDesc.mipLevels = 3;
            const TextureHandle integerTexture = driver->createTexture(integerDesc);
            CHECK(integerTexture.valid());
            messages = 0;
            driver->generateMipmaps(integerTexture);
            CHECK(messages == 1);
            messages = 0;
            driver->destroy(integerTexture);

            const TextureFormat uintFormats[2] = { TextureFormat::R32UInt,
                TextureFormat::RGBA32UInt };
            for (int f = 0; f < 2; ++f)
            {
                TextureDesc uintTargetDesc;
                uintTargetDesc.format = uintFormats[f];
                uintTargetDesc.width = 4;
                uintTargetDesc.height = 4;
                uintTargetDesc.usage = kTextureSampled | kTextureRenderTarget;
                const TextureHandle uintTarget = driver->createTexture(uintTargetDesc);
                const ShaderHandle uintFragment = makeShader(driver, uint_check_frag);
                PipelineDesc uintDesc = texturedPipelineDesc;
                uintDesc.fragmentShader = uintFragment;
                uintDesc.uniformBlockCount = 0;
                uintDesc.textures[0].name = "uValues";
                const PipelineHandle uintPipeline = driver->createPipeline(uintDesc);
                CHECK(uintTarget.valid() && uintPipeline.valid());
                RenderPassDesc uintPass;
                uintPass.colors[0].texture = uintTarget;
                uintPass.colorCount = 1;
                uintPass.clearColor[0] = 7.0f;
                driver->beginFrame();
                driver->beginRenderPass(uintPass);
                driver->endRenderPass();
                driver->beginRenderPass(black);
                driver->bindPipeline(uintPipeline);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->bindTexture(3, uintTarget, nearest);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 0, 255, 0));
                driver->endFrame();
                driver->present();
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);
                driver->destroy(uintPipeline);
                driver->destroy(uintFragment);
                driver->destroy(uintTarget);
            }

            TextureDesc smallColorDesc;
            smallColorDesc.width = 8;
            smallColorDesc.height = 8;
            smallColorDesc.usage = kTextureRenderTarget;
            TextureDesc largeDepthDesc = smallColorDesc;
            largeDepthDesc.format = TextureFormat::Depth32F;
            largeDepthDesc.width = 16;
            largeDepthDesc.height = 16;
            const TextureHandle smallColor = driver->createTexture(smallColorDesc);
            const TextureHandle largeDepth = driver->createTexture(largeDepthDesc);
            CHECK(smallColor.valid() && largeDepth.valid());
            RenderPassDesc mismatchedPass;
            mismatchedPass.colors[0].texture = smallColor;
            mismatchedPass.colorCount = 1;
            mismatchedPass.depth.texture = largeDepth;
            messages = 0;
            driver->beginFrame();
            driver->beginRenderPass(mismatchedPass);
            driver->endRenderPass();
            driver->endFrame();
            driver->present();
            CHECK(messages == 1);
            messages = 0;
            driver->destroy(largeDepth);
            driver->destroy(smallColor);

            {
                TextureDesc doomedDesc;
                doomedDesc.width = 320;
                doomedDesc.height = 240;
                doomedDesc.usage = kTextureRenderTarget | kTextureSampled;
                const TextureHandle doomed = driver->createTexture(doomedDesc);
                PipelineDesc offscreenDesc = flatPipelineDesc;
                offscreenDesc.blend = false;
                offscreenDesc.depthTest = false;
                offscreenDesc.targets = TargetFormats();
                offscreenDesc.targets.window = false;
                offscreenDesc.targets.colorCount = 1;
                offscreenDesc.targets.colors[0] = TextureFormat::RGBA8;
                const PipelineHandle offscreen = driver->createPipeline(offscreenDesc);
                CHECK(doomed.valid() && offscreen.valid());
                RenderPassDesc doomedPass;
                doomedPass.colors[0].texture = doomed;
                doomedPass.colorCount = 1;
                messages = 0;
                driver->beginFrame();
                driver->beginRenderPass(black);
                driver->endRenderPass();
                driver->beginRenderPass(doomedPass);
                driver->destroy(doomed);
                driver->bindUniformBuffer(2, params, kParamRed * stride, sizeof(Params));
                driver->bindPipeline(offscreen);
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
                driver->endRenderPass();
                CHECK(pixelIs(160, 120, 0, 0, 0));
                driver->endFrame();
                driver->present();
                CHECK(messages == 0);
                if (messages) printf("unexpected: %s\n", lastMessage);
                driver->destroy(offscreen);
            }

            PipelineDesc zeroStride = flatPipelineDesc;
            zeroStride.vertexBuffers[0].stride = 0;
            CHECK(!driver->createPipeline(zeroStride).valid());
            PipelineDesc shortStride = flatPipelineDesc;
            shortStride.vertexBuffers[0].stride = 4;
            CHECK(!driver->createPipeline(shortStride).valid());
            CHECK(messages == 2);
            messages = 0;
        }

        messages = 0;
        pump(window);
        driver->beginFrame();
        driver->beginRenderPass(black);
        driver->beginQuery(visibleQuery);
        driver->endRenderPass();
        CHECK(messages == 1);
        driver->beginRenderPass(keep(black));
        driver->beginQuery(hiddenQuery);
        driver->destroy(hiddenQuery);
        driver->beginQuery(visibleQuery);
        driver->endQuery(visibleQuery);
        driver->endRenderPass();
        driver->endFrame();
        driver->present();
        CHECK(messages == 1);
        if (messages != 1) printf("unexpected: %s\n", lastMessage);

        driver->destroy(timeQuery);
        driver->destroy(hiddenQuery);
        driver->destroy(visibleQuery);
        CHECK(!driver->queryResult(visibleQuery, &visibleResult));

        driver->destroy(stencilEqualOffscreen);
        driver->destroy(stencilWriteOffscreen);
        driver->destroy(stencilDepth);
        driver->destroy(stencilColor);
        driver->destroy(wire);
        driver->destroy(shadowPipeline);
        driver->destroy(shadowFragment);
        driver->destroy(shadowVertex);
        driver->destroy(comparison);
        driver->destroy(shadowMap);
        driver->destroy(biased);
        driver->destroy(unbiased);
        driver->destroy(blendReverse);
        driver->destroy(blendMax);
        driver->destroy(masked);
        driver->destroy(stencilNotEqual);
        driver->destroy(stencilEqual);
        driver->destroy(stencilWrite);

        driver->destroy(flatLayer);
        driver->destroy(mipTarget);
        driver->destroy(layers);
        driver->destroy(explicitMips);
        driver->destroy(volumeTexture);
        driver->destroy(cubeTexture);
        driver->destroy(arrayTexture);
        driver->destroy(lodSampler);
        driver->destroy(volumeSampler);
        driver->destroy(lodPipeline);
        driver->destroy(volumePipeline);
        driver->destroy(cubePipeline);
        driver->destroy(arrayPipeline);
        driver->destroy(lodFragment);
        driver->destroy(volumeFragment);
        driver->destroy(cubeFragment);
        driver->destroy(arrayFragment);
        driver->destroy(anisotropic);

        driver->destroy(twoTargets);
        driver->destroy(twoTargetsFragment);
        driver->destroy(second);
        driver->destroy(first);

        driver->destroy(textured);
        driver->destroy(texturedVertex);
        driver->destroy(texturedFragment);
        driver->destroy(nearest);
        driver->destroy(mipped);
        driver->destroy(texture);

        driver->destroy(flatBlend);
        driver->destroy(flatDepth);
        driver->destroy(flat);
        driver->destroy(flatVertex);
        driver->destroy(flatFragment);
        driver->destroy(params);
        driver->destroy(quadIndices);
        driver->destroy(quad);

        driver->destroy(pipeline);
        driver->destroy(vertexShader);
        driver->destroy(fragmentShader);
        driver->destroy(buffer);
        destroyDriver(driver);
    }

    checkBlobCache(desc, window);
    if (headlessMode) checkWindowColorSpace(desc, window);

    if (headlessMode)
    {
        headless::closeSurface(&headlessMain);
        headless::closeContext(&headlessContext);
    }
    else
    {
        window_destroy(window);
        platform_shutdown();
    }

    if (performanceMessages) printf("%d performance messages\n", performanceMessages);
    printf("%d checks, %d failed, %d skipped\n", checks, failures, skipped);
    if (failures)
    {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("ok\n");
    return 0;
}
