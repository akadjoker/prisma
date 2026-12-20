// One coloured triangle with prisma, on Vulkan, D3D12, OpenGL or the WebGL 2 profile:
//   example_triangle [vulkan|d3d12|gl|web]
// It runs without a screen and writes triangle-<backend>.ppm. In an application the window
// library fills GLPlatform / VulkanPlatform instead of the headless helpers.
#include "Headless.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/ShaderBlob.h"
#include "triangle.frag.h"
#include "triangle.vert.h"

#include <cstdio>
#include <cstring>

using namespace prisma;

static bool savePpm(const char* path, const unsigned char* rgba, int width, int height)
{
    FILE* file = fopen(path, "wb");
    if (!file) return false;
    fprintf(file, "P6\n%d %d\n255\n", width, height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) fwrite(rgba + (y * width + x) * 4, 1, 3, file);
    fclose(file);
    return true;
}

int main(int argc, char** argv)
{
    const char* backend = argc > 1 ? argv[1] : "gl";
    const bool vulkan = strcmp(backend, "vulkan") == 0;
    const bool d3d12 = strcmp(backend, "d3d12") == 0;
    const int width = 320;
    const int height = 240;

    // The window: here an offscreen EGL surface (OpenGL) or nothing at all (Vulkan, D3D12).
    headless::Context context;
    headless::Surface surface;
    surface.width = width;
    surface.height = height;
#ifdef PRISMA_GLES
    const bool es = true;
#else
    const bool es = false;
#endif
    if (!vulkan && !d3d12 &&
            (!headless::openContext(&context, es, false) ||
                    !headless::openSurface(&context, width, height, &surface)))
    {
        printf("no OpenGL context\n");
        return 1;
    }
    GLPlatform gl = headless::glPlatform(&surface);
#ifdef PRISMA_TEST_VULKAN
    VulkanPlatform vk = headless::vulkanPlatform(&surface);
#else
    VulkanPlatform vk;
#endif
    D3D12Platform d3d;
    d3d.user = &surface;
    d3d.framebufferSize = headless::framebufferSize;

    // 1. The driver: the backend is one field.
    DriverDesc desc;
    desc.type = vulkan ? DriverType::Vulkan : d3d12 ? DriverType::D3D12 : DriverType::OpenGL;
    desc.gl = &gl;
    desc.vulkan = &vk;
    desc.d3d12 = &d3d;
    desc.webProfile = strcmp(backend, "web") == 0;
    desc.log = [](const char* message) { printf("prisma: %s\n", message); };
    Driver* driver = createDriver(desc);
    if (!driver)
    {
        printf("%s: could not create the driver\n", backend);
        return 1;
    }

    // 2. The triangle: positions and colours, two shaders, one pipeline.
    const float vertices[] = {
        0.0f,
        0.8f,
        1.0f,
        0.0f,
        0.0f,
        -0.8f,
        -0.8f,
        0.0f,
        1.0f,
        0.0f,
        0.8f,
        -0.8f,
        0.0f,
        0.0f,
        1.0f,
    };
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(vertices);
    bufferDesc.data = vertices;
    const BufferHandle buffer = driver->createBuffer(bufferDesc);
    const ShaderHandle vertex = driver->createShader(shaderDesc(triangle_vert, driver->caps()));
    const ShaderHandle fragment = driver->createShader(shaderDesc(triangle_frag, driver->caps()));

    PipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertex;
    pipelineDesc.fragmentShader = fragment;
    pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 5;
    pipelineDesc.vertexBufferCount = 1;
    pipelineDesc.attributes[0].location = 0;
    pipelineDesc.attributes[0].format = VertexFormat::Float2;
    pipelineDesc.attributes[1].location = 1;
    pipelineDesc.attributes[1].format = VertexFormat::Float3;
    pipelineDesc.attributes[1].offset = sizeof(float) * 2;
    pipelineDesc.attributeCount = 2;
    const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);

    // 3. A frame: clear, draw three vertices, show.
    driver->beginFrame();
    RenderPassDesc pass;
    pass.clearColor[0] = 0.1f;
    pass.clearColor[1] = 0.1f;
    pass.clearColor[2] = 0.15f;
    driver->beginRenderPass(pass);
    driver->bindPipeline(pipeline);
    driver->bindVertexBuffer(0, buffer, 0);
    driver->draw(3, 0);
    driver->endRenderPass();

    static unsigned char pixels[320 * 240 * 4];
    Rect rect;
    rect.width = width;
    rect.height = height;
    char path[64];
    snprintf(path, sizeof(path), "triangle-%s.ppm", backend);
    const bool saved = driver->readPixels(RenderTarget(), rect, pixels) &&
                       savePpm(path, pixels, width, height);
    driver->endFrame();
    driver->present();
    printf("%s: %s\n", backend, saved ? path : "could not read the window");

    driver->destroy(pipeline);
    driver->destroy(fragment);
    driver->destroy(vertex);
    driver->destroy(buffer);
    destroyDriver(driver);
    if (!vulkan && !d3d12)
    {
        headless::closeSurface(&surface);
        headless::closeContext(&context);
    }
    return saved ? 0 : 1;
}
