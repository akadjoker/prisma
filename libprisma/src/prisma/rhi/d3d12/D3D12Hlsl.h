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
    ct::Vector<std::uint32_t> inputs;
    ct::Vector<std::uint32_t> outputs;
    // Tessellation stages: the execution modes (SPIR-V ExecutionMode values) other than
    // OutputVertices, and OutputVertices' count. Each stage needs some of the other's to be written
    // as HLSL.
    ct::Vector<std::uint32_t> tessellationModes;
    std::uint32_t tessellationVertices = 0;
};

struct HlslOptions
{
    bool flipY = false;
    const SpecializationConstant* constants = nullptr;
    std::uint32_t constantCount = 0;
    const ct::Vector<std::uint32_t>* readInputs = nullptr;
    // Reflection only, no HLSL: tessellation shaders are written when the pipeline pairs them.
    bool reflectOnly = false;
    // Tessellation stages: the other stage of the pair and the control points of the draw's
    // patches.
    const ShaderReflection* tessellationPartner = nullptr;
    std::uint32_t patchControlPoints = 0;
};

bool interfaceRead(const ct::Vector<std::uint32_t>& outputs,
        const ct::Vector<std::uint32_t>& inputs);

bool spirvToHlsl(const ShaderDesc& desc, const HlslOptions& options, std::uint32_t* model,
        ShaderReflection* reflection, ct::String* hlsl, ct::String* error);

} // namespace d3d12
} // namespace prisma
