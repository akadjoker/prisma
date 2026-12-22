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
    bool compile(const ShaderDesc& desc, const HlslOptions& options, ShaderReflection* reflection,
            ct::Vector<unsigned char>* dxil, ct::String* hlsl, ct::String* error);
    void setBlobCache(const BlobCache& blobs) { blobs_ = blobs; }
    void setShaderModel67(bool supported) { model67_ = supported; }
    void setShaderModel68(bool supported) { model68_ = supported; }
    // The highest shader model of the device, as 60 to 68: the one an application's HLSL gets.
    void setHighestShaderModel(std::uint32_t model) { highestModel_ = model; }
    // The DXIL of a shader given as HLSL or DXIL (ShaderDesc::hlsl, dxil) and what it binds,
    // refused when it declares something outside the driver's root signature.
    bool compileNative(const ShaderDesc& desc, ShaderReflection* reflection,
            ct::Vector<unsigned char>* dxil, ct::String* error);
    bool compileHlsl(const char* source, std::size_t size, const wchar_t* profile, bool hlsl2021,
            ct::Vector<unsigned char>* dxil, ct::String* error, const char* entryPoint = "main");

private:
    struct CacheKey
    {
        char tag[16] = "prisma.d3d12.cs";
        std::uint64_t hashA = 0;
        std::uint64_t hashB = 0;
    };

    struct CacheHeader
    {
        std::uint32_t magic = 0;
        std::uint32_t dxcMajor = 0;
        std::uint32_t dxcMinor = 0;
        std::uint32_t dxcCommits = 0;
        std::uint64_t dxcCommit = 0;
        std::uint64_t size = 0;
        std::uint64_t hash = 0;
    };

    CacheKey makeKey(const char* source, std::size_t size, const wchar_t* profile, bool hlsl2021,
            const char* entryPoint) const;
    bool reflect(ShaderStage stage, const ct::Vector<unsigned char>& dxil,
            ShaderReflection* reflection, ct::String* error);
    void readVersion();
    bool compatibleHeader(const CacheHeader& header) const;
    bool loadCached(const CacheKey& key, ct::Vector<unsigned char>* dxil);
    void storeCached(const CacheKey& key, const ct::Vector<unsigned char>& dxil);
    bool compileUncached(const char* source, std::size_t size, const wchar_t* profile,
            bool hlsl2021, const char* entryPoint, ct::Vector<unsigned char>* dxil,
            ct::String* error);

    void* module_ = nullptr;
    void* utils_ = nullptr;
    void* compiler_ = nullptr;
    bool model67_ = false;
    bool model68_ = false;
    std::uint32_t highestModel_ = 60;
    bool versionKnown_ = false;
    std::uint32_t dxcMajor_ = 0;
    std::uint32_t dxcMinor_ = 0;
    std::uint32_t dxcCommits_ = 0;
    std::uint64_t dxcCommit_ = 0;
    BlobCache blobs_;
};

} // namespace d3d12
} // namespace prisma
