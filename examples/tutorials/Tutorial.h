// What every tutorial needs and none of them is about: the window, the driver and saving a
// picture. Each tutorial accepts
//   [vulkan|gl|web|d3d12] [headless] [frames N] [save]
// Tutorial 6 takes no other.
// The backend is gl when not given; tutorial 6 is d3d12. Escape or closing the window ends the program, "frames N"
// stops after N frames and "save" writes the last one to <name>-<backend>.ppm. "headless"
// opens no window: it draws N frames (1 by default) off screen and saves the last one.
#pragma once

#include "platform.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/ShaderBlob.h"

#ifdef TUTORIAL_HEADLESS
#include "Headless.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif

namespace tutorial
{

#ifdef _WIN32
// A crash says so instead of ending without a word.
inline LONG WINAPI reportCrash(EXCEPTION_POINTERS* exception)
{
    printf("crash: exception 0x%08lx at %p\n",
            static_cast<unsigned long>(exception->ExceptionRecord->ExceptionCode),
            exception->ExceptionRecord->ExceptionAddress);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

struct App
{
    prisma::Driver* driver = nullptr;
    // The size of the window in pixels and the number of the frame, both set by running().
    std::uint32_t width = 640;
    std::uint32_t height = 480;
    int frame = -1;

    bool open(int argc, char** argv, const char* programName, const char* defaultBackend = "gl")
    {
        // Nothing is left in a buffer if the program ends badly.
        setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef _WIN32
        SetUnhandledExceptionFilter(reportCrash);
#endif
        name = programName;
        backend = defaultBackend;
        for (int i = 1; i < argc; ++i)
        {
            if (strcmp(argv[i], "frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
            else if (strcmp(argv[i], "save") == 0)
                save = true;
            else if (strcmp(argv[i], "headless") == 0)
                headlessMode = true;
            else
                backend = argv[i];
        }

        prisma::DriverDesc desc;
        desc.webProfile = strcmp(backend, "web") == 0;
        desc.log = [](const char* message) { printf("prisma: %s\n", message); };
        if (strcmp(backend, "vulkan") == 0) desc.type = prisma::DriverType::Vulkan;
        else if (strcmp(backend, "d3d12") == 0)
            desc.type = prisma::DriverType::D3D12;
        else if (strcmp(backend, "gl") == 0 || desc.webProfile)
            desc.type = prisma::DriverType::OpenGL;
        else
        {
            printf("unknown argument: %s\n", backend);
            return false;
        }

        if (headlessMode ? !openHeadless(desc) : !openWindow(desc)) return false;
        desc.gl = &gl;
        desc.vulkan = &vulkan;
        desc.d3d12 = &d3d12;
        prisma::DriverError error = prisma::DriverError::None;
        driver = prisma::createDriver(desc, &error);
        if (!driver) printf("%s: %s\n", backend, prisma::driverErrorText(error));
        else
            printf("%s: driver created\n", backend);
        return driver != nullptr;
    }

    // Call once per frame: true while there is one more to draw.
    bool running()
    {
        for (;;)
        {
            if (frames > 0 && frame + 1 >= frames) return false;
            if (window)
            {
                if (window_should_close(window)) return stopped("the window was closed");
                window_begin_frame(window);
                if (key_pressed(window, KEY_ESCAPE)) return stopped("Escape was pressed");
                framebufferSize(window, &width, &height);
                // A minimised window has no pixels to draw.
                if (width == 0 || height == 0) continue;
            }
            ++frame;
            return true;
        }
    }

    // Call after the last render pass and before Driver::endFrame.
    void capture()
    {
        if (!save || frame + 1 != frames) return;
        unsigned char* pixels = static_cast<unsigned char*>(malloc(width * height * 4));
        prisma::Rect rect;
        rect.width = width;
        rect.height = height;
        char path[128];
        snprintf(path, sizeof(path), "%s-%s.ppm", name, backend);
        saved = pixels && driver->readPixels(prisma::RenderTarget(), rect, pixels) &&
                savePpm(path, pixels);
        printf("%s: %s\n", backend, saved ? path : "could not save the picture");
        free(pixels);
    }

    // Destroys the driver and the window; the result is the program's exit code.
    int close()
    {
        if (driver) prisma::destroyDriver(driver);
        driver = nullptr;
        if (window)
        {
            window_destroy(window);
            platform_shutdown();
            window = nullptr;
        }
#ifdef TUTORIAL_HEADLESS
        headless::closeSurface(&surface);
        headless::closeContext(&context);
#endif
        return save && !saved ? 1 : 0;
    }

private:
    const char* name = "";
    const char* backend = "gl";
    int frames = 0;
    bool save = false;
    bool saved = false;
    bool headlessMode = false;
    PlatformWindow* window = nullptr;
    prisma::GLPlatform gl;
    prisma::VulkanPlatform vulkan;
    prisma::D3D12Platform d3d12;
#ifdef TUTORIAL_HEADLESS
    headless::Context context;
    headless::Surface surface;
#endif

    bool stopped(const char* why) const
    {
        printf("%s: stopped after %d frames: %s\n", backend, frame + 1, why);
        return false;
    }

    bool openWindow(const prisma::DriverDesc& desc)
    {
#ifndef _WIN32
        if (desc.type == prisma::DriverType::D3D12)
        {
            printf("a d3d12 window needs Windows\n");
            return false;
        }
#endif
        if (!platform_init())
        {
            printf("platform: %s\n", platform_get_error());
            return false;
        }
        WindowConfig config = {};
        config.title = name;
        config.width = static_cast<int>(width);
        config.height = static_cast<int>(height);
        config.x = WINDOW_POS_CENTERED;
        config.y = WINDOW_POS_CENTERED;
        config.monitor = MONITOR_CURRENT;
        config.render = desc.type == prisma::DriverType::OpenGL ? RENDER_GL : RENDER_VULKAN;
#ifdef PRISMA_GLES
        config.gl.profile = GL_PROFILE_ES;
        config.gl.major = 3;
        config.gl.minor = 0;
#else
        config.gl.profile = GL_PROFILE_CORE;
        config.gl.major = 4;
        config.gl.minor = 6;
#endif
        window = window_create(&config);
        if (!window)
        {
            printf("window: %s\n", platform_get_error());
            platform_shutdown();
            return false;
        }

        // The functions prisma asks of the window library.
        gl.user = window;
        gl.makeCurrent = makeCurrent;
        gl.swapBuffers = swapBuffers;
        gl.framebufferSize = framebufferSize;
        gl.getProcAddress = gl_proc_address;
        vulkan.user = window;
        vulkan.instanceExtensions = instanceExtensions;
        vulkan.createSurface = createSurface;
        vulkan.framebufferSize = framebufferSize;
        d3d12.user = window;
        d3d12.window = window_native_handle(window, NATIVE_WINDOW);
        d3d12.framebufferSize = framebufferSize;
        return true;
    }

    bool openHeadless(const prisma::DriverDesc& desc)
    {
#ifdef TUTORIAL_HEADLESS
        save = true;
        if (frames <= 0) frames = 1;
        surface.width = width;
        surface.height = height;
        if (desc.type == prisma::DriverType::OpenGL)
        {
#ifdef PRISMA_GLES
            const bool es = true;
#else
            const bool es = false;
#endif
            if (!headless::openContext(&context, es, false) ||
                    !headless::openSurface(&context, width, height, &surface))
            {
                printf("no OpenGL context\n");
                return false;
            }
        }
        gl = headless::glPlatform(&surface);
#ifdef PRISMA_TEST_VULKAN
        vulkan = headless::vulkanPlatform(&surface);
#endif
        d3d12 = headless::d3d12Platform(&surface);
        return true;
#else
        (void) desc;
        printf("this build has no headless mode\n");
        return false;
#endif
    }

    bool savePpm(const char* path, const unsigned char* rgba) const
    {
        FILE* file = fopen(path, "wb");
        if (!file) return false;
        fprintf(file, "P6\n%u %u\n255\n", width, height);
        for (std::uint32_t i = 0; i < width * height; ++i) fwrite(rgba + i * 4, 1, 3, file);
        fclose(file);
        return true;
    }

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
        return vulkan_create_surface(static_cast<PlatformWindow*>(user), instance, nullptr,
                surface);
    }
};

} // namespace tutorial
