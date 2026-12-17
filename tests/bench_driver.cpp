#include "Headless.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/ShaderBlob.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "fill.comp.h"
#include "flat.frag.h"
#include "flat.vert.h"
#include "textured.frag.h"
#include "textured.vert.h"

using namespace prisma;

namespace
{

const float kTinyTriangle[6] = { -0.01f, -0.01f, 0.01f, -0.01f, 0.0f, 0.01f };

double now()
{
    timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return time.tv_sec * 1e3 + time.tv_nsec * 1e-6;
}

bool hasArgument(int argc, char** argv, const char* name)
{
    for (int i = 1; i < argc; ++i)
        if (strcmp(argv[i], name) == 0) return true;
    return false;
}

int errors = 0;

void countLog(const char* message)
{
    if (errors++ < 4) fprintf(stderr, "log: %s\n", message);
}

ShaderHandle makeShader(Driver* driver, const ShaderBlob& blob)
{
    return driver->createShader(shaderDesc(blob, driver->caps()));
}

struct Scene
{
    Driver* driver = nullptr;
    PipelineHandle flat;
    PipelineHandle flatBlend;
    PipelineHandle textured;
    PipelineHandle fill;
    BufferHandle vertices;
    BufferHandle params;
    TextureHandle textures[64];
    TextureHandle images[2];
    SamplerHandle sampler;
    std::uint32_t stride = 0;
};

const std::uint32_t kParamSlots = 256;
const std::uint32_t kDraws = 20000;
const std::uint32_t kDispatches = 5000;

void drawUniforms(Scene& scene)
{
    Driver* driver = scene.driver;
    driver->bindPipeline(scene.flat);
    driver->bindVertexBuffer(0, scene.vertices, 0);
    for (std::uint32_t i = 0; i < kDraws; ++i)
    {
        driver->bindUniformBuffer(2, scene.params, (i % kParamSlots) * scene.stride, 32);
        driver->draw(3, 0);
    }
}

void drawTextures(Scene& scene)
{
    Driver* driver = scene.driver;
    driver->bindPipeline(scene.textured);
    driver->bindVertexBuffer(0, scene.vertices, 0);
    for (std::uint32_t i = 0; i < kDraws; ++i)
    {
        driver->bindTexture(3, scene.textures[(i * 7) % 64], scene.sampler);
        driver->draw(3, 0);
    }
}

void drawPipelines(Scene& scene)
{
    Driver* driver = scene.driver;
    for (std::uint32_t i = 0; i < kDraws; ++i)
    {
        driver->bindPipeline(i & 1 ? scene.flatBlend : scene.flat);
        driver->bindVertexBuffer(0, scene.vertices, 0);
        driver->bindUniformBuffer(2, scene.params, (i % kParamSlots) * scene.stride, 32);
        driver->draw(3, 0);
    }
}

void dispatches(Scene& scene)
{
    Driver* driver = scene.driver;
    driver->bindPipeline(scene.fill);
    for (std::uint32_t i = 0; i < kDispatches; ++i)
    {
        driver->bindUniformBuffer(2, scene.params, (i % kParamSlots) * scene.stride, 32);
        driver->bindStorageTexture(0, scene.images[i & 1], 0, StorageAccess::Write);
        driver->dispatch(1, 1, 1);
    }
}

void measure(Scene& scene, const char* name, void (*work)(Scene&), bool compute,
        std::uint32_t calls)
{
    RenderPassDesc pass;
    const int warmup = 5;
    const int frames = 40;
    double recorded = 0.0;
    double total = 0.0;
    for (int frame = 0; frame < warmup + frames; ++frame)
    {
        const double start = now();
        scene.driver->beginFrame();
        const double begun = now();
        if (compute)
            scene.driver->beginComputePass();
        else
            scene.driver->beginRenderPass(pass);
        work(scene);
        if (compute)
            scene.driver->endComputePass();
        else
            scene.driver->endRenderPass();
        const double ended = now();
        scene.driver->endFrame();
        scene.driver->present();
        const double done = now();
        if (frame < warmup) continue;
        recorded += ended - begun;
        total += done - start;
    }
    printf("%-10s %8.1f ns/call recorded, %7.2f ms/frame recorded, %7.2f ms/frame total\n",
            name, recorded * 1e6 / (frames * static_cast<double>(calls)), recorded / frames,
            total / frames);
}

} // namespace

int main(int argc, char** argv)
{
    const bool useVulkan = hasArgument(argc, argv, "vulkan");
    headless::Context context;
    headless::Surface surface;
    surface.width = 320;
    surface.height = 240;
    if (!useVulkan)
    {
#ifdef PRISMA_GLES
        const bool es = true;
#else
        const bool es = false;
#endif
        if (!headless::openContext(&context, es, false) ||
                !headless::openSurface(&context, 320, 240, &surface))
        {
            printf("headless OpenGL context could not be created\n");
            return 1;
        }
    }
    GLPlatform gl = headless::glPlatform(&surface);
#ifdef PRISMA_TEST_VULKAN
    VulkanPlatform vulkan = headless::vulkanPlatform(&surface);
#else
    VulkanPlatform vulkan;
#endif

    DriverDesc desc;
    desc.type = useVulkan ? DriverType::Vulkan : DriverType::OpenGL;
    desc.gl = &gl;
    desc.vulkan = &vulkan;
    desc.log = countLog;
    desc.debug = false;
    DriverError error = DriverError::None;
    Driver* driver = createDriver(desc, &error);
    if (!driver)
    {
        printf("the driver could not be created\n");
        return 1;
    }

    Scene scene;
    scene.driver = driver;
    BufferDesc vertexDesc;
    vertexDesc.size = sizeof(kTinyTriangle);
    vertexDesc.data = kTinyTriangle;
    scene.vertices = driver->createBuffer(vertexDesc);

    const std::uint32_t alignment = driver->caps().uniformBufferOffsetAlignment;
    scene.stride = (32 + alignment - 1) / alignment * alignment;
    static unsigned char paramBytes[kParamSlots * 256];
    for (std::uint32_t i = 0; i < kParamSlots; ++i)
    {
        float* values = reinterpret_cast<float*>(paramBytes + i * scene.stride);
        values[0] = (i % 3) / 2.0f;
        values[1] = 1.0f;
        values[3] = 1.0f;
        values[6] = 0.5f;
    }
    BufferDesc paramDesc;
    paramDesc.usage = BufferUsage::Uniform;
    paramDesc.size = kParamSlots * scene.stride;
    paramDesc.data = paramBytes;
    scene.params = driver->createBuffer(paramDesc);

    const ShaderHandle flatVertex = makeShader(driver, flat_vert);
    const ShaderHandle flatFragment = makeShader(driver, flat_frag);
    PipelineDesc flatDesc;
    flatDesc.vertexShader = flatVertex;
    flatDesc.fragmentShader = flatFragment;
    flatDesc.vertexBuffers[0].stride = sizeof(float) * 2;
    flatDesc.vertexBufferCount = 1;
    flatDesc.attributeCount = 1;
    flatDesc.attributes[0].format = VertexFormat::Float2;
    flatDesc.uniformBlockCount = 1;
    flatDesc.uniformBlocks[0].name = "Params";
    flatDesc.uniformBlocks[0].slot = 2;
    scene.flat = driver->createPipeline(flatDesc);
    flatDesc.blend = true;
    flatDesc.srcColor = BlendFactor::SrcAlpha;
    flatDesc.dstColor = BlendFactor::OneMinusSrcAlpha;
    scene.flatBlend = driver->createPipeline(flatDesc);

    PipelineDesc texturedDesc;
    texturedDesc.vertexShader = makeShader(driver, textured_vert);
    texturedDesc.fragmentShader = makeShader(driver, textured_frag);
    texturedDesc.vertexBuffers[0].stride = sizeof(float) * 2;
    texturedDesc.vertexBufferCount = 1;
    texturedDesc.attributeCount = 1;
    texturedDesc.attributes[0].format = VertexFormat::Float2;
    texturedDesc.textureCount = 1;
    texturedDesc.textures[0].name = "uTexture";
    texturedDesc.textures[0].slot = 3;
    scene.textured = driver->createPipeline(texturedDesc);

    static unsigned char texels[16 * 16 * 4];
    for (std::uint32_t i = 0; i < sizeof(texels); ++i) texels[i] = static_cast<unsigned char>(i);
    TextureDesc textureDesc;
    textureDesc.width = 16;
    textureDesc.height = 16;
    textureDesc.data = texels;
    for (TextureHandle& texture: scene.textures) texture = driver->createTexture(textureDesc);
    SamplerDesc samplerDesc;
    scene.sampler = driver->createSampler(samplerDesc);

    const bool compute = driver->caps().compute;
    if (compute)
    {
        ComputePipelineDesc fillDesc;
        fillDesc.shader = makeShader(driver, fill_comp);
        fillDesc.uniformBlockCount = 1;
        fillDesc.uniformBlocks[0].name = "Params";
        fillDesc.uniformBlocks[0].slot = 2;
        fillDesc.storageTextureCount = 1;
        fillDesc.storageTextures[0].name = "uImage";
        fillDesc.storageTextures[0].slot = 0;
        scene.fill = driver->createComputePipeline(fillDesc);
        TextureDesc imageDesc;
        imageDesc.width = 8;
        imageDesc.height = 8;
        imageDesc.usage = kTextureSampled | kTextureStorage;
        for (TextureHandle& image: scene.images) image = driver->createTexture(imageDesc);
    }

    printf("%s, %u draws or %u dispatches a frame\n", useVulkan ? "Vulkan" : "OpenGL", kDraws,
            kDispatches);
    const bool all = !hasArgument(argc, argv, "uniforms") && !hasArgument(argc, argv, "textures") &&
                     !hasArgument(argc, argv, "pipelines") &&
                     !hasArgument(argc, argv, "dispatches");
    if (all || hasArgument(argc, argv, "uniforms"))
        measure(scene, "uniforms", drawUniforms, false, kDraws);
    if (all || hasArgument(argc, argv, "textures"))
        measure(scene, "textures", drawTextures, false, kDraws);
    if (all || hasArgument(argc, argv, "pipelines"))
        measure(scene, "pipelines", drawPipelines, false, kDraws);
    if (compute && (all || hasArgument(argc, argv, "dispatches")))
        measure(scene, "dispatches", dispatches, true, kDispatches);
    if (errors) printf("%d driver messages\n", errors);

    destroyDriver(driver);
    if (!useVulkan)
    {
        headless::closeSurface(&surface);
        headless::closeContext(&context);
    }
    return errors ? 1 : 0;
}
