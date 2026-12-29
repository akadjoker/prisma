#pragma once

#include <cstdint>
#include <ct/vector.hpp>
#include <string.h>

namespace prisma
{

// Whether a function of the module refers to a storage buffer, storage image or storage texel
// buffer variable that is not NonWritable. A stage may only have those when the device has the
// stores feature of that stage, even if it never writes them. True for a malformed module.
inline bool declaresWritableStorage(const std::uint32_t* words, std::uint32_t count)
{
    enum : std::uint32_t
    {
        kOpTypeImage = 25,
        kOpTypeArray = 28,
        kOpTypeRuntimeArray = 29,
        kOpTypeStruct = 30,
        kOpTypePointer = 32,
        kOpFunction = 54,
        kOpFunctionCall = 57,
        kOpVariable = 59,
        kOpImageTexelPointer = 60,
        kOpLoad = 61,
        kOpStore = 62,
        kOpCopyMemory = 63,
        kOpCopyMemorySized = 64,
        kOpAccessChain = 65,
        kOpInBoundsAccessChain = 66,
        kOpPtrAccessChain = 67,
        kOpArrayLength = 68,
        kOpInBoundsPtrAccessChain = 70,
        kOpDecorate = 71,
        kOpMemberDecorate = 72,
        kOpCopyObject = 83,
        kOpSelect = 169,
        kOpAtomicLoad = 227,
        kOpAtomicStore = 228,
        kOpAtomicExchange = 229,
        kOpAtomicXor = 242,
        kOpPhi = 245,
        kOpReturnValue = 254,
        kOpAtomicFlagTestAndSet = 318,
        kOpAtomicFlagClear = 319,
        kOpAtomicFMinEXT = 5614,
        kOpAtomicFMaxEXT = 5615,
        kOpAtomicFAddEXT = 6035,
        kStorageClassUniformConstant = 0,
        kStorageClassUniform = 2,
        kStorageClassStorageBuffer = 12,
        kDecorationBufferBlock = 3,
        kDecorationNonWritable = 24,
        kDimSubpassData = 6
    };
    enum : std::uint32_t
    {
        kNonWritable = 1,
        kBufferBlock = 2,
        kStruct = 4,
        kReadOnlyMembers = 8,
        kStorageImage = 16,
        kArray = 32,
        kWritable = 64
    };
    struct Id
    {
        // Of a pointer: what it points to. Of an array: the type under all its arrays.
        std::uint32_t inner;
        std::uint32_t nonWritableMembers;
        std::uint32_t flags;
    };

    const std::uint32_t bound = count > 5 ? words[3] : 0;
    if (bound == 0 || bound > 0x400000) return true;
    ct::Vector<Id> ids;
    ids.resize(bound);
    memset(ids.data(), 0, bound * sizeof(Id));

    bool inFunction = false;
    for (std::uint32_t i = 5; i < count;)
    {
        const std::uint32_t* op = words + i;
        const std::uint32_t length = op[0] >> 16;
        const std::uint32_t code = op[0] & 0xFFFFu;
        if (length == 0 || length > count - i) return true;
        i += length;

        const auto writable = [&](std::uint32_t w)
        { return w < length && op[w] < bound && (ids[op[w]].flags & kWritable) != 0; };
        if (code == kOpFunction) inFunction = true;
        if (!inFunction)
        {
            if (code == kOpDecorate && length >= 3 && op[1] < bound)
            {
                if (op[2] == kDecorationNonWritable) ids[op[1]].flags |= kNonWritable;
                if (op[2] == kDecorationBufferBlock) ids[op[1]].flags |= kBufferBlock;
            }
            else if (code == kOpMemberDecorate && length >= 4 && op[1] < bound &&
                     op[3] == kDecorationNonWritable)
                ++ids[op[1]].nonWritableMembers;
            else if (code == kOpTypeStruct && length >= 2 && op[1] < bound)
            {
                Id& type = ids[op[1]];
                type.flags |= kStruct;
                if (length > 2 && type.nonWritableMembers >= length - 2)
                    type.flags |= kReadOnlyMembers;
            }
            else if (code == kOpTypeImage && length >= 9 && op[1] < bound)
            {
                if (op[3] != kDimSubpassData && op[7] == 2) ids[op[1]].flags |= kStorageImage;
            }
            else if ((code == kOpTypeArray || code == kOpTypeRuntimeArray) && length >= 3 &&
                     op[1] < bound && op[2] < bound)
            {
                ids[op[1]].flags |= kArray;
                ids[op[1]].inner = (ids[op[2]].flags & kArray) ? ids[op[2]].inner : op[2];
            }
            else if (code == kOpTypePointer && length >= 4 && op[1] < bound)
                ids[op[1]].inner = op[3];
            else if (code == kOpVariable && length >= 4 && op[1] < bound && op[2] < bound)
            {
                std::uint32_t type = ids[op[1]].inner;
                if (type >= bound) continue;
                if (ids[type].flags & kArray) type = ids[type].inner;
                if (type >= bound || (ids[op[2]].flags & kNonWritable)) continue;
                const std::uint32_t flags = ids[type].flags;
                const bool buffer =
                        (flags & kStruct) && !(flags & kReadOnlyMembers) &&
                        (op[3] == kStorageClassStorageBuffer ||
                                (op[3] == kStorageClassUniform && (flags & kBufferBlock)));
                const bool image = op[3] == kStorageClassUniformConstant && (flags & kStorageImage);
                if (buffer || image) ids[op[2]].flags |= kWritable;
            }
            continue;
        }

        // Only the words that are pointer or object ids: a literal could equal a variable's id.
        switch (code)
        {
            case kOpStore:
            case kOpCopyMemory:
            case kOpCopyMemorySized:
                if (writable(1) || writable(2)) return true;
                break;
            case kOpLoad:
            case kOpAccessChain:
            case kOpInBoundsAccessChain:
            case kOpPtrAccessChain:
            case kOpInBoundsPtrAccessChain:
            case kOpArrayLength:
            case kOpImageTexelPointer:
            case kOpCopyObject:
            case kOpAtomicLoad:
            case kOpAtomicFlagTestAndSet:
            case kOpAtomicFMinEXT:
            case kOpAtomicFMaxEXT:
            case kOpAtomicFAddEXT:
                if (writable(3)) return true;
                break;
            case kOpAtomicStore:
            case kOpAtomicFlagClear:
            case kOpReturnValue:
                if (writable(1)) return true;
                break;
            case kOpSelect:
                if (writable(4) || writable(5)) return true;
                break;
            case kOpPhi:
                for (std::uint32_t w = 3; w < length; w += 2)
                    if (writable(w)) return true;
                break;
            case kOpFunctionCall:
                for (std::uint32_t w = 4; w < length; ++w)
                    if (writable(w)) return true;
                break;
            default:
                if (code >= kOpAtomicExchange && code <= kOpAtomicXor && writable(3)) return true;
                break;
        }
    }
    return false;
}

} // namespace prisma
