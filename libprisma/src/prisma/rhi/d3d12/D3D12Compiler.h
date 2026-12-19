#pragma once

#include "D3D12Hlsl.h"
#include "prisma/rhi/Types.h"

#include <ct/string.hpp>
#include <ct/vector.hpp>

namespace prisma
{
namespace d3d12
{

class ShaderCompiler
{
public:
    ShaderCompiler() = default;
    ShaderCompiler(const ShaderCompiler&) = delete;
    ShaderCompiler& operator=(const ShaderCompiler&) = delete;
    ~ShaderCompiler();

    bool load(ct::String* error);
    bool compile(const ShaderDesc& desc, bool flipY, ShaderReflection* reflection,
            ct::Vector<unsigned char>* dxil, ct::String* hlsl, ct::String* error);
    void setShaderModel67(bool supported) { model67_ = supported; }
    void setShaderModel68(bool supported) { model68_ = supported; }
    bool compileHlsl(const char* source, std::size_t size, const wchar_t* profile, bool hlsl2021,
            ct::Vector<unsigned char>* dxil, ct::String* error);

private:
    void* module_ = nullptr;
    void* utils_ = nullptr;
    void* compiler_ = nullptr;
    bool model67_ = false;
    bool model68_ = false;
};

} // namespace d3d12
} // namespace prisma
