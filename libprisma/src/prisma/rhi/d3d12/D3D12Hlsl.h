#pragma once

#include "prisma/rhi/Types.h"

#include <ct/string.hpp>
#include <ct/vector.hpp>

namespace prisma
{
namespace d3d12
{

const std::uint32_t kPushSpace = 15;
const std::uint32_t kBaseRegister = 1;

struct ShaderReflection
{
    std::uint32_t textures = 0;
    std::uint32_t storageBuffers = 0;
    std::uint32_t storageWritten = 0;
    std::uint32_t storageImages = 0;
    bool vertexBase = false;
    ct::Vector<std::uint32_t> constantIds;
};

struct HlslOptions
{
    bool flipY = false;
    const SpecializationConstant* constants = nullptr;
    std::uint32_t constantCount = 0;
};

bool spirvToHlsl(const ShaderDesc& desc, const HlslOptions& options, std::uint32_t* model,
        ShaderReflection* reflection, ct::String* hlsl, ct::String* error);

} // namespace d3d12
} // namespace prisma
