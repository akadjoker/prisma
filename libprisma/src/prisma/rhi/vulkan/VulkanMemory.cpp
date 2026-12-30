#include "prisma/rhi/vulkan/VulkanMemory.h"

namespace prisma
{

namespace
{

const VkDeviceSize kBlockSize = 64u * 1024u * 1024u;
const VkDeviceSize kSmallestBlock = 4u * 1024u * 1024u;

} // namespace

void VulkanMemory::init(VkPhysicalDevice physicalDevice, VkDevice device, bool deviceAddress)
{
    device_ = device;
    deviceAddress_ = deviceAddress;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties_);
    VkPhysicalDeviceProperties device_properties;
    vkGetPhysicalDeviceProperties(physicalDevice, &device_properties);
    atom_ = device_properties.limits.nonCoherentAtomSize;
}

void VulkanMemory::shutdown()
{
    while (!blocks_.empty())
    {
        const Block block = blocks_[blocks_.size() - 1];
        blocks_.pop_back();
        ranges_.remove(block.id);
        releaseBlock(block);
    }
    device_ = VK_NULL_HANDLE;
}

std::uint32_t VulkanMemory::findType(std::uint32_t typeBits, VkMemoryPropertyFlags wanted) const
{
    for (std::uint32_t i = 0; i < properties_.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (properties_.memoryTypes[i].propertyFlags & wanted) == wanted)
            return i;
    return UINT32_MAX;
}

bool VulkanMemory::createBlock(VkDeviceSize size, std::uint32_t type, VulkanMemoryKind kind,
        bool dedicated, Block* block) const
{
    block->memory = VK_NULL_HANDLE;
    block->size = size;
    block->mapped = nullptr;
    block->id = 0;
    block->type = type;
    block->kind = kind;
    block->dedicated = dedicated;

    VkMemoryAllocateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    info.allocationSize = size;
    info.memoryTypeIndex = type;
    VkMemoryAllocateFlagsInfo flags = {};
    flags.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
    flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    if (deviceAddress_ && kind == VulkanMemoryKind::Buffer) info.pNext = &flags;
    if (vkAllocateMemory(device_, &info, nullptr, &block->memory) != VK_SUCCESS) return false;
    heapBytes_[properties_.memoryTypes[type].heapIndex].fetch_add(size);

    const bool visible = (properties_.memoryTypes[type].propertyFlags &
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
    if (visible &&
            vkMapMemory(device_, block->memory, 0, VK_WHOLE_SIZE, 0, &block->mapped) != VK_SUCCESS)
    {
        vkFreeMemory(device_, block->memory, nullptr);
        heapBytes_[properties_.memoryTypes[type].heapIndex].fetch_sub(size);
        return false;
    }
    return true;
}

void VulkanMemory::releaseBlock(const Block& block) const
{
    if (block.mapped) vkUnmapMemory(device_, block.memory);
    vkFreeMemory(device_, block.memory, nullptr);
    heapBytes_[properties_.memoryTypes[block.type].heapIndex].fetch_sub(block.size);
}

void VulkanMemory::fill(const Block& block, std::uint64_t offset, VkDeviceSize size,
        VulkanAllocation* allocation) const
{
    allocation->memory = block.memory;
    allocation->offset = offset;
    allocation->size = size;
    allocation->mapped = block.mapped ? static_cast<char*>(block.mapped) + offset : nullptr;
    allocation->block = block.id;
    allocation->type = block.type;
}

bool VulkanMemory::takeFromBlocks(std::uint32_t type, VulkanMemoryKind kind,
        const VkMemoryRequirements& requirements, VulkanAllocation* allocation)
{
    std::uint64_t offset = 0;
    for (std::size_t i = 0; i < blocks_.size(); ++i)
    {
        const Block& block = blocks_[i];
        if (block.dedicated || block.type != type || block.kind != kind) continue;
        if (!ranges_.take(block.id, requirements.size, requirements.alignment, &offset)) continue;
        fill(block, offset, requirements.size, allocation);
        return true;
    }
    return false;
}

bool VulkanMemory::allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags wanted,
        VulkanMemoryKind kind, VulkanAllocation* allocation, VkMemoryPropertyFlags preferred)
{
    std::uint32_t typeBits = requirements.memoryTypeBits;
    VkMemoryPropertyFlags flags = wanted | preferred;
    for (;;)
    {
        const std::uint32_t type = findType(typeBits, flags);
        if (type != UINT32_MAX)
        {
            if (allocateOfType(type, requirements, kind, allocation)) return true;
            typeBits &= ~(1u << type);
            continue;
        }
        if (preferred)
        {
            preferred = 0;
            flags = wanted;
            typeBits = requirements.memoryTypeBits;
            continue;
        }
        if (!(flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) return false;
        flags &= ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        typeBits = requirements.memoryTypeBits;
    }
}

bool VulkanMemory::allocateReadback(const VkMemoryRequirements& requirements,
        VulkanMemoryKind kind, VulkanAllocation* allocation)
{
    // whole atoms, so that the range of an invalidation is valid as it is
    VkMemoryRequirements whole = requirements;
    if (whole.alignment < atom_) whole.alignment = atom_;
    whole.size = (whole.size + atom_ - 1) / atom_ * atom_;
    if (allocate(whole, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
                kind, allocation, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
        return true;
    return allocate(whole,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, kind,
            allocation);
}

void VulkanMemory::invalidate(const VulkanAllocation& allocation) const
{
    if (properties_.memoryTypes[allocation.type].propertyFlags &
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
        return;
    VkMappedMemoryRange range = {};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = allocation.memory;
    range.offset = allocation.offset;
    range.size = allocation.size;
    vkInvalidateMappedMemoryRanges(device_, 1, &range);
}

bool VulkanMemory::allocateOfType(std::uint32_t type, const VkMemoryRequirements& requirements,
        VulkanMemoryKind kind, VulkanAllocation* allocation)
{
    const bool dedicated = requirements.size > kBlockSize / 2;
    if (!dedicated)
    {
        ct::LockGuard guard(mutex_);
        if (takeFromBlocks(type, kind, requirements, allocation)) return true;
    }

    const VkDeviceSize heap = properties_.memoryHeaps[properties_.memoryTypes[type].heapIndex].size;
    VkDeviceSize size = dedicated ? requirements.size : kBlockSize;
    while (!dedicated && size > kSmallestBlock && size > heap / 8) size /= 2;
    if (size < requirements.size) size = requirements.size;
    Block block;
    bool created = createBlock(size, type, kind, dedicated, &block);
    while (!created && !dedicated && size / 2 >= requirements.size)
    {
        size /= 2;
        created = createBlock(size, type, kind, dedicated, &block);
    }
    if (!created) return false;

    ct::LockGuard guard(mutex_);
    block.id = nextId_++;
    std::uint64_t offset = 0;
    blocks_.push_back(block);
    ranges_.add(block.id, block.size);
    if (!ranges_.take(block.id, requirements.size, requirements.alignment, &offset)) return false;
    fill(block, offset, requirements.size, allocation);
    return true;
}

void VulkanMemory::free(const VulkanAllocation& allocation)
{
    if (!allocation.valid()) return;
    Block dead = {};
    bool destroy = false;
    {
        ct::LockGuard guard(mutex_);
        std::size_t index = blocks_.size();
        for (std::size_t i = 0; i < blocks_.size(); ++i)
            if (blocks_[i].id == allocation.block) index = i;
        if (index == blocks_.size()) return;

        const Block block = blocks_[index];
        ranges_.give(block.id, allocation.offset, allocation.size);
        if (!ranges_.whole(block.id, block.size)) return;
        if (!block.dedicated)
        {
            for (std::size_t i = 0; i < blocks_.size() && !destroy; ++i)
            {
                const Block& other = blocks_[i];
                destroy = i != index && !other.dedicated && other.type == block.type &&
                          other.kind == block.kind;
            }
        }
        else
            destroy = true;
        if (!destroy) return;
        dead = block;
        ranges_.remove(block.id);
        blocks_[index] = blocks_[blocks_.size() - 1];
        blocks_.pop_back();
    }
    releaseBlock(dead);
}

} // namespace prisma
