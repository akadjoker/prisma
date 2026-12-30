#pragma once

#include "prisma/rhi/vulkan/FreeRanges.h"

#include <ct/thread.hpp>
#include <ct/vector.hpp>
#include <vulkan/vulkan.h>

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
    void init(VkPhysicalDevice physicalDevice, VkDevice device, bool deviceAddress = false);
    void shutdown();

    // Takes a type with every flag of wanted and of preferred; when there is none, one with every
    // flag of wanted (device local is given up last).
    bool allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags wanted,
            VulkanMemoryKind kind, VulkanAllocation* allocation,
            VkMemoryPropertyFlags preferred = 0);
    // Memory the CPU reads back: cached, coherent when such a type exists. As VMA's
    // HOST_ACCESS_RANDOM, which Wicked Engine uses for Usage::READBACK: without cached memory every
    // CPU read of a write-combined type goes to the device. Falls back to coherent memory.
    bool allocateReadback(const VkMemoryRequirements& requirements, VulkanMemoryKind kind,
            VulkanAllocation* allocation);
    // Before the CPU reads memory the device wrote; nothing to do for a coherent type.
    void invalidate(const VulkanAllocation& allocation) const;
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

    std::uint32_t findType(std::uint32_t typeBits, VkMemoryPropertyFlags wanted) const;
    bool allocateOfType(std::uint32_t type, const VkMemoryRequirements& requirements,
            VulkanMemoryKind kind, VulkanAllocation* allocation);
    bool createBlock(VkDeviceSize size, std::uint32_t type, VulkanMemoryKind kind, bool dedicated,
            Block* block) const;
    void releaseBlock(const Block& block) const;
    bool takeFromBlocks(std::uint32_t type, VulkanMemoryKind kind,
            const VkMemoryRequirements& requirements, VulkanAllocation* allocation);
    void fill(const Block& block, std::uint64_t offset, VkDeviceSize size,
            VulkanAllocation* allocation) const;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties properties_ = {};
    mutable ct::Mutex mutex_;
    ct::Vector<Block> blocks_;
    FreeRanges ranges_;
    std::uint32_t nextId_ = 1;
    bool deviceAddress_ = false;
    mutable ct::Atomic<std::uint64_t> heapBytes_[VK_MAX_MEMORY_HEAPS];
    VkDeviceSize atom_ = 1;
};

} // namespace prisma
