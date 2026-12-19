// The triangle in a real window, turning, on Vulkan, OpenGL, the WebGL 2 profile or, on
// Windows, Direct3D 12:
//   example_window [vulkan|gl|web|d3d12] [frames N] [save]
// Escape or closing the window ends it; "frames N" stops after N frames and "save" writes the
// last one to window-<backend>.ppm.
#include "platform.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/ShaderBlob.h"
#include "spin.vert.h"
#include "triangle.frag.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace prisma;

// What prisma asks of the window library.
static bool makeCurrent(void* user)
{
    window_make_current(static_cast<PlatformWindow*>(user));
    return true;
}

static void swapBuffers(void* user) { window_swap(static_cast<PlatformWindow*>(user)); }

static void framebufferSize(void* user, std::uint32_t* width, std::uint32_t* height)
{
    int w = 0;
    int h = 0;
    window_get_framebuffer_size(static_cast<PlatformWindow*>(user), &w, &h);
    *width = static_cast<std::uint32_t>(w);
    *height = static_cast<std::uint32_t>(h);
}

static const char* const* instanceExtensions(void*, std::uint32_t* count)
{
    return vulkan_instance_extensions(count);
}

static bool createSurface(void* user, void* instance, std::uint64_t* surface)
{
    return vulkan_create_surface(static_cast<PlatformWindow*>(user), instance, nullptr, surface);
}

static bool savePpm(const char* path, const unsigned char* rgba, int width, int height)
{
    FILE* file = fopen(path, "wb");
    if (!file) return false;
    fprintf(file, "P6\n%d %d\n255\n", width, height);
    for (int i = 0; i < width * height; ++i) fwrite(rgba + i * 4, 1, 3, file);
    fclose(file);
    return true;
}

int main(int argc, char** argv)
{
    const char* backend = "gl";
    int frames = 0;
    bool save = false;
    for (int i = 1; i < argc; ++i)
    {
        if (strcmp(argv[i], "frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "save") == 0)
            save = true;
        else
            backend = argv[i];
    }
    const bool vulkan = strcmp(backend, "vulkan") == 0;
    const bool d3d12 = strcmp(backend, "d3d12") == 0;
#ifndef _WIN32
    if (d3d12)
    {
        printf("d3d12 window mode needs a DXGI swapchain, which exists on Windows only\n");
        return 2;
    }
#endif

    if (!platform_init())
    {
        printf("platform: %s\n", platform_get_error());
        return 1;
    }
    WindowConfig config = {};
    config.title = "prisma triangle";
    config.width = 640;
    config.height = 480;
    config.x = WINDOW_POS_CENTERED;
    config.y = WINDOW_POS_CENTERED;
    config.monitor = MONITOR_CURRENT;
    config.render = vulkan || d3d12 ? RENDER_VULKAN : RENDER_GL;
#ifdef PRISMA_GLES
    config.gl.profile = GL_PROFILE_ES;
    config.gl.major = 3;
    config.gl.minor = 0;
#else
    config.gl.profile = GL_PROFILE_CORE;
    config.gl.major = 4;
    config.gl.minor = 6;
#endif
    PlatformWindow* window = window_create(&config);
    if (!window)
    {
        printf("window: %s\n", platform_get_error());
        platform_shutdown();
        return 1;
    }

    GLPlatform gl;
    gl.user = window;
    gl.makeCurrent = makeCurrent;
    gl.swapBuffers = swapBuffers;
    gl.framebufferSize = framebufferSize;
    gl.getProcAddress = gl_proc_address;
    VulkanPlatform vk;
    vk.user = window;
    vk.instanceExtensions = instanceExtensions;
    vk.createSurface = createSurface;
    vk.framebufferSize = framebufferSize;

    D3D12Platform d3d;
    d3d.user = window;
    d3d.window = window_native_handle(window, NATIVE_WINDOW);
    d3d.framebufferSize = framebufferSize;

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
        window_destroy(window);
        platform_shutdown();
        return 1;
    }

    const float vertices[] = {
        0.0f,
        0.8f,
        1.0f,
        0.0f,
        0.0f,
        -0.7f,
        -0.4f,
        0.0f,
        1.0f,
        0.0f,
        0.7f,
        -0.4f,
        0.0f,
        0.0f,
        1.0f,
    };
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(vertices);
    bufferDesc.data = vertices;
    const BufferHandle buffer = driver->createBuffer(bufferDesc);
    const ShaderHandle vertex = driver->createShader(shaderDesc(spin_vert, driver->caps()));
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

    bool saved = !save;
    for (int frame = 0; !window_should_close(window) && (frames == 0 || frame < frames); ++frame)
    {
        window_begin_frame(window);
        if (key_pressed(window, KEY_ESCAPE)) break;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        framebufferSize(window, &width, &height);
        if (width == 0 || height == 0) continue;
        const float spin[2] = { frame * 0.02f,
            static_cast<float>(width) / static_cast<float>(height) };

        driver->beginFrame();
        RenderPassDesc pass;
        pass.clearColor[0] = 0.1f;
        pass.clearColor[1] = 0.1f;
        pass.clearColor[2] = 0.15f;
        driver->beginRenderPass(pass);
        driver->bindPipeline(pipeline);
        driver->setPushConstants(0, spin, sizeof(spin));
        driver->bindVertexBuffer(0, buffer, 0);
        driver->draw(3, 0);
        driver->endRenderPass();
        if (save && frame + 1 == frames)
        {
            unsigned char* pixels = static_cast<unsigned char*>(malloc(width * height * 4));
            Rect rect;
            rect.width = width;
            rect.height = height;
            char path[64];
            snprintf(path, sizeof(path), "window-%s.ppm", backend);
            saved = pixels && driver->readPixels(RenderTarget(), rect, pixels) &&
                    savePpm(path, pixels, static_cast<int>(width), static_cast<int>(height));
            printf("%s: %s\n", backend, saved ? path : "could not read the window");
            free(pixels);
        }
        driver->endFrame();
        driver->present();
    }

    driver->destroy(pipeline);
    driver->destroy(fragment);
    driver->destroy(vertex);
    driver->destroy(buffer);
    destroyDriver(driver);
    window_destroy(window);
    platform_shutdown();
    return saved ? 0 : 1;
}
