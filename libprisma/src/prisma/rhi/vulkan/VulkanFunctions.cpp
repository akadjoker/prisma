#include "prisma/rhi/vulkan/VulkanFunctions.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace prisma
{

namespace
{

void* openLoader()
{
#ifdef _WIN32
    const HMODULE library = LoadLibraryW(L"vulkan-1.dll");
    return library ? reinterpret_cast<void*>(GetProcAddress(library, "vkGetInstanceProcAddr"))
                   : nullptr;
#else
#ifdef __APPLE__
    const char* const names[] = { "libvulkan.1.dylib", "libvulkan.dylib", "libMoltenVK.dylib" };
#else
    const char* const names[] = { "libvulkan.so.1", "libvulkan.so" };
#endif
    for (const char* name: names)
        if (void* library = dlopen(name, RTLD_NOW | RTLD_LOCAL))
            return dlsym(library, "vkGetInstanceProcAddr");
    return nullptr;
#endif
}

} // namespace

#define PRISMA_VULKAN_LOAD(name)                                                                   \
    vk##name = reinterpret_cast<PFN_vk##name>(load("vk" #name));                                   \
    found = found && vk##name;

bool VulkanFunctions::loadLoader()
{
    static void* const loader = openLoader();
    if (!loader) return false;
    vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(loader);
    const auto load = [this](const char* name) { return vkGetInstanceProcAddr(nullptr, name); };
    bool found = true;
    PRISMA_VULKAN_LOADER_FUNCTIONS(PRISMA_VULKAN_LOAD)
    return found;
}

bool VulkanFunctions::loadInstance(VkInstance instance, bool surface)
{
    const auto load = [this, instance](const char* name)
    { return vkGetInstanceProcAddr(instance, name); };
    bool found = true;
    PRISMA_VULKAN_INSTANCE_FUNCTIONS(PRISMA_VULKAN_LOAD)
    if (surface)
    {
        PRISMA_VULKAN_SURFACE_FUNCTIONS(PRISMA_VULKAN_LOAD)
    }
    return found;
}

bool VulkanFunctions::loadDevice(VkDevice device, bool swapchain)
{
    const auto load = [this, device](const char* name)
    { return vkGetDeviceProcAddr(device, name); };
    bool found = true;
    PRISMA_VULKAN_DEVICE_FUNCTIONS(PRISMA_VULKAN_LOAD)
    if (swapchain)
    {
        PRISMA_VULKAN_SWAPCHAIN_FUNCTIONS(PRISMA_VULKAN_LOAD)
    }
    return found;
}

#undef PRISMA_VULKAN_LOAD

} // namespace prisma
