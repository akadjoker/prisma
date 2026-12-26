#pragma once

#include <ct/vector.hpp>
#include <cstdint>
#include <initializer_list>

namespace prisma
{

// gl_PointCoord follows the rows of the framebuffer. In a texture those run against clip space y,
// so a sprite would come out upside down compared with OpenGL. Writes to out the SPIR-V module
// with gl_PointCoord.y mirrored; returns false when the module does not read gl_PointCoord.
inline bool mirrorPointCoord(const std::uint32_t* words, std::uint32_t count,
        ct::Vector<std::uint32_t>* out)
{
    enum : std::uint32_t
    {
        kOpTypeVector = 23,
        kOpTypePointer = 32,
        kOpConstant = 43,
        kOpFunction = 54,
        kOpVariable = 59,
        kOpLoad = 61,
        kOpAccessChain = 65,
        kOpInBoundsAccessChain = 66,
        kOpDecorate = 71,
        kOpVectorExtractDynamic = 77,
        kOpCompositeConstruct = 80,
        kOpCompositeExtract = 81,
        kOpFSub = 131,
        kDecorationBuiltIn = 11,
        kBuiltInPointCoord = 16
    };

    if (count < 5) return false;
    std::uint32_t variable = 0;
    std::uint32_t pointerType = 0;
    std::uint32_t vectorType = 0;
    std::uint32_t floatType = 0;
    bool read = false;
    for (std::uint32_t i = 5; i < count;)
    {
        const std::uint32_t* op = words + i;
        const std::uint32_t length = op[0] >> 16;
        const std::uint32_t code = op[0] & 0xFFFFu;
        if (length == 0 || i + length > count) return false;
        if (code == kOpDecorate && length == 4 && op[2] == kDecorationBuiltIn &&
                op[3] == kBuiltInPointCoord)
            variable = op[1];
        if (variable && code == kOpVariable && op[2] == variable) pointerType = op[1];
        if (variable && ((code == kOpLoad && op[3] == variable) ||
                                ((code == kOpAccessChain || code == kOpInBoundsAccessChain) &&
                                        op[3] == variable)))
            read = true;
        i += length;
    }
    if (!read || !pointerType) return false;
    // The types come before the variable, so they need a pass of their own, from last to first.
    for (int step = 0; step < 2; ++step)
        for (std::uint32_t i = 5; i < count; i += words[i] >> 16)
        {
            const std::uint32_t* op = words + i;
            const std::uint32_t code = op[0] & 0xFFFFu;
            if (step == 0 && code == kOpTypePointer && op[1] == pointerType) vectorType = op[3];
            if (step == 1 && code == kOpTypeVector && op[1] == vectorType) floatType = op[2];
        }
    if (!vectorType || !floatType) return false;

    struct Chain
    {
        std::uint32_t id;
        std::uint32_t index;
    };
    ct::Vector<Chain> chains;
    std::uint32_t bound = words[3];
    const std::uint32_t one = bound++;
    bool oneWritten = false;

    out->clear();
    const auto emit = [out](std::initializer_list<std::uint32_t> operands, std::uint32_t code) {
        out->push_back(((static_cast<std::uint32_t>(operands.size()) + 1) << 16) | code);
        for (std::uint32_t operand: operands) out->push_back(operand);
    };
    for (std::uint32_t i = 0; i < 5; ++i) out->push_back(words[i]);
    for (std::uint32_t i = 5; i < count;)
    {
        const std::uint32_t* op = words + i;
        const std::uint32_t length = op[0] >> 16;
        const std::uint32_t code = op[0] & 0xFFFFu;
        i += length;
        if (code == kOpFunction && !oneWritten)
        {
            emit({ floatType, one, 0x3F800000u }, kOpConstant);
            oneWritten = true;
        }
        if ((code == kOpAccessChain || code == kOpInBoundsAccessChain) && op[3] == variable &&
                length == 5)
            chains.push_back(Chain{ op[2], op[4] });

        const Chain* chain = nullptr;
        if (code == kOpLoad)
            for (std::size_t c = 0; c < chains.size(); ++c)
                if (chains[c].id == op[3]) chain = &chains[c];
        if (code != kOpLoad || (op[3] != variable && !chain))
        {
            for (std::uint32_t w = 0; w < length; ++w) out->push_back(op[w]);
            continue;
        }
        const std::uint32_t loaded = bound++;
        const std::uint32_t x = bound++;
        const std::uint32_t y = bound++;
        const std::uint32_t mirrored = bound++;
        const std::uint32_t whole = chain ? bound++ : op[2];
        emit({ vectorType, loaded, variable }, kOpLoad);
        emit({ floatType, x, loaded, 0 }, kOpCompositeExtract);
        emit({ floatType, y, loaded, 1 }, kOpCompositeExtract);
        emit({ floatType, mirrored, one, y }, kOpFSub);
        emit({ vectorType, whole, x, mirrored }, kOpCompositeConstruct);
        if (chain) emit({ floatType, op[2], whole, chain->index }, kOpVectorExtractDynamic);
    }
    (*out)[3] = bound;
    return true;
}

} // namespace prisma
