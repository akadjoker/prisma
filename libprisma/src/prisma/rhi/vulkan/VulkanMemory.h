#pragma once

#include "prisma/rhi/vulkan/FreeRanges.h"
#include "prisma/rhi/vulkan/VulkanFunctions.h"

#include <ct/thread.hpp>
#include <ct/vector.hpp>

#include <cstdint>

namespace prisma
{

struct VulkanAllocation
{
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
    std::uint32_t block = 0;
    std::uint32_t type = 0;
    // Allocated for one image: no other may be bound to it.
    bool own = false;

    bool valid() const { return memory != VK_NULL_HANDLE; }
};

enum class VulkanMemoryKind : std::uint8_t
{
    Buffer,
    Image
};

class VulkanMemory
{
public:
    void init(const VulkanFunctions& functions, VkPhysicalDevice physicalDevice, VkDevice device,
            bool deviceAddress = false);
    void shutdown();

    bool allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags wanted,
            VulkanMemoryKind kind, VulkanAllocation* allocation);
    // Memory for one image, its own when the driver asks for that and shared is false.
    bool allocateImage(VkImage image, VkMemoryPropertyFlags wanted, bool shared,
            VulkanAllocation* allocation);
    void free(const VulkanAllocation& allocation);

    // Bytes of device memory this allocator holds in a heap.
    std::uint64_t heapBytes(std::uint32_t heap) const
    {
        return heap < VK_MAX_MEMORY_HEAPS ? heapBytes_[heap].load() : 0;
    }

    const VkPhysicalDeviceMemoryProperties& properties() const { return properties_; }

    std::uint32_t blockCount() const
    {
        ct::LockGuard guard(mutex_);
        return static_cast<std::uint32_t>(blocks_.size());
    }

private:
    struct Block
    {
        VkDeviceMemory memory;
        VkDeviceSize size;
        void* mapped;
        std::uint32_t id;
        std::uint32_t type;
        VulkanMemoryKind kind;
        bool dedicated;
    };

    bool allocateOwn(VkImage image, const VkMemoryRequirements& requirements,
            VkMemoryPropertyFlags wanted, VulkanAllocation* allocation);

    std::uint32_t findType(std::uint32_t typeBits, VkMemoryPropertyFlags wanted) const;
    bool allocateOfType(std::uint32_t type, const VkMemoryRequirements& requirements,
            VulkanMemoryKind kind, VulkanAllocation* allocation);
    bool createBlock(VkDeviceSize size, std::uint32_t type, VulkanMemoryKind kind, bool dedicated,
            Block* block, VkImage image = VK_NULL_HANDLE) const;
    void releaseBlock(const Block& block) const;
    bool takeFromBlocks(std::uint32_t type, VulkanMemoryKind kind,
            const VkMemoryRequirements& requirements, VulkanAllocation* allocation);
    void fill(const Block& block, std::uint64_t offset, VkDeviceSize size,
            VulkanAllocation* allocation) const;

    const VulkanFunctions* functions_ = nullptr;
    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties properties_ = {};
    mutable ct::Mutex mutex_;
    ct::Vector<Block> blocks_;
    FreeRanges ranges_;
    std::uint32_t nextId_ = 1;
    bool deviceAddress_ = false;
    mutable ct::Atomic<std::uint64_t> heapBytes_[VK_MAX_MEMORY_HEAPS];
};

} // namespace prisma
