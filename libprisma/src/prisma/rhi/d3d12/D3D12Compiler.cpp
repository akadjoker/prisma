#include "D3D12Compiler.h"
#include "D3D12Common.h"
#include "D3D12Hlsl.h"
#include "D3D12Reflection.h"

#include <vkd3d_dxcapi.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace prisma
{
namespace d3d12
{

struct IDxcVersionInfo2Query : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetVersion(UINT32* major, UINT32* minor) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetFlags(UINT32* flags) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCommitInfo(UINT32* commits, char** hash) = 0;
};

namespace
{

void* openLibrary(const char* path)
{
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA(path));
#else
    return dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
}

void* findSymbol(void* module, const char* name)
{
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module), name));
#else
    return dlsym(module, name);
#endif
}

void closeLibrary(void* module)
{
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(module));
#else
    dlclose(module);
#endif
}

const std::uint32_t kCacheMagic = 0x58445036u;

const GUID kIidVersionInfo2 = { 0xfb6904c4, 0x42f0, 0x4b62,
    { 0x9c, 0x46, 0x98, 0x3a, 0xf7, 0xda, 0x7c, 0x83 } };
const std::uint64_t kSeedA = 1469598103934665603ull;
const std::uint64_t kSeedB = 0x9E3779B97F4A7C15ull;

std::uint64_t hashBytes(const void* data, std::size_t size, std::uint64_t seed)
{
    const unsigned char* bytes = static_cast<const unsigned char*>(data);
    std::uint64_t hash = seed;
    for (std::size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 1099511628211ull;
    return hash;
}

const wchar_t* targetProfile(ShaderStage stage, std::uint32_t model)
{
    switch (stage)
    {
        case ShaderStage::Vertex:
            return model >= 68   ? L"vs_6_8"
                   : model >= 67 ? L"vs_6_7"
                                 : (model >= 65 ? L"vs_6_5" : L"vs_6_0");
        case ShaderStage::Fragment:
            return model >= 67 ? L"ps_6_7" : (model >= 65 ? L"ps_6_5" : L"ps_6_0");
        case ShaderStage::Compute:
            return model >= 67 ? L"cs_6_7" : (model >= 65 ? L"cs_6_5" : L"cs_6_0");
        case ShaderStage::Geometry:
            return model >= 67 ? L"gs_6_7" : (model >= 65 ? L"gs_6_5" : L"gs_6_0");
        case ShaderStage::TessControl:
            return model >= 67 ? L"hs_6_7" : (model >= 65 ? L"hs_6_5" : L"hs_6_0");
        case ShaderStage::TessEval:
            return model >= 67 ? L"ds_6_7" : (model >= 65 ? L"ds_6_5" : L"ds_6_0");
        case ShaderStage::Task:
            return L"as_6_5";
        case ShaderStage::Mesh:
            return L"ms_6_5";
    }
    return L"vs_6_0";
}

const GUID kIidShaderReflection = { 0x5a58797d, 0xa72c, 0x478d,
    { 0x8b, 0xa2, 0xef, 0xc6, 0xb0, 0xef, 0xe8, 0x8e } };

// The shader type in the upper half of D3D12_SHADER_DESC::Version.
UINT programType(ShaderStage stage)
{
    switch (stage)
    {
        case ShaderStage::Fragment:
            return 0;
        case ShaderStage::Vertex:
            return 1;
        case ShaderStage::Geometry:
            return 2;
        case ShaderStage::TessControl:
            return 3;
        case ShaderStage::TessEval:
            return 4;
        case ShaderStage::Compute:
            return 5;
        case ShaderStage::Task:
            return 14;
        case ShaderStage::Mesh:
            return 13;
    }
    return 0;
}

// The bits of the registers of one binding in mask, when all of them are below limit.
bool markRegisters(const ShaderResource& bound, UINT space, std::uint32_t limit,
        std::uint32_t* mask)
{
    if (bound.space != space || bound.bindCount == 0 || bound.bindCount > limit ||
            bound.bindPoint > limit - bound.bindCount)
        return false;
    if (mask)
        for (UINT i = 0; i < bound.bindCount; ++i) *mask |= 1u << (bound.bindPoint + i);
    return true;
}

// Null when the driver's root signature holds the binding, else what it should have been.
const char* placeResource(const ShaderResource& bound, ShaderReflection* reflection)
{
    switch (bound.type)
    {
        case kInputCbuffer:
            if (bound.space == kPushSpace)
                return bound.bindPoint == 0 && bound.bindCount == 1
                               ? nullptr
                               : "space15 holds only the push constants, in b0";
            return markRegisters(bound, 0, ComputePipelineDesc::kMaxUniformBlocks, nullptr)
                           ? nullptr
                           : "a constant buffer goes in b0 to b11 of space0";
        case kInputTexture:
            if (bound.dimension == kDimensionBuffer) return "typed buffers are not supported";
            return markRegisters(bound, 1, ComputePipelineDesc::kMaxTextures, &reflection->textures)
                           ? nullptr
                           : "a texture goes in t0 to t31 of space1";
        case kInputSampler:
            return markRegisters(bound, 1, ComputePipelineDesc::kMaxTextures, nullptr)
                           ? nullptr
                           : "a sampler goes in s0 to s31 of space1";
        case kInputUavByteAddress:
            if (!markRegisters(bound, 2, PipelineDesc::kMaxStorageBuffers,
                        &reflection->storageBuffers))
                return "a RWByteAddressBuffer goes in u0 to u10 of space2";
            reflection->storageWritten = reflection->storageBuffers;
            return nullptr;
        case kInputUavTyped:
            if (bound.dimension == kDimensionBuffer) return "typed buffers are not supported";
            return markRegisters(bound, 3, ComputePipelineDesc::kMaxStorageTextures,
                           &reflection->storageImages)
                           ? nullptr
                           : "a storage texture goes in u0 to u7 of space3";
        default:
            return "only cbuffer, textures, samplers, RWByteAddressBuffer (also for buffers that "
                   "are only read) and RWTexture are supported";
    }
}

} // namespace

bool ShaderCompiler::reflect(ShaderStage stage, const ct::Vector<unsigned char>& dxil,
        ShaderReflection* reflection, ct::String* error)
{
    DxcBuffer buffer;
    buffer.Ptr = dxil.data();
    buffer.Size = dxil.size();
    buffer.Encoding = 0;
    IShaderReflectionQuery* query = nullptr;
    if (FAILED(static_cast<IDxcUtils*>(utils_)->CreateReflection(&buffer, kIidShaderReflection,
                reinterpret_cast<void**>(&query))) ||
            !query)
    {
        *error = "the DXIL cannot be read; it must be a DXIL container with its reflection data";
        return false;
    }
    ShaderSummary summary = {};
    if (FAILED(query->GetDesc(&summary)))
    {
        *error = "the DXIL cannot be read";
        query->Release();
        return false;
    }
    if (summary.version >> 16 != programType(stage))
    {
        *error = "the shader is not of the stage given in ShaderDesc::stage";
        query->Release();
        return false;
    }
    *reflection = ShaderReflection();
    for (UINT i = 0; i < summary.boundResources; ++i)
    {
        ShaderResource bound = {};
        if (FAILED(query->GetResourceBindingDesc(i, &bound)))
        {
            *error = "a resource of the shader cannot be read";
            query->Release();
            return false;
        }
        const char* wrong = placeResource(bound, reflection);
        if (wrong)
        {
            *error = "resource ";
            *error += bound.name ? bound.name : "?";
            *error += ": ";
            *error += wrong;
            query->Release();
            return false;
        }
    }
    query->Release();
    return true;
}

bool ShaderCompiler::compileNative(const ShaderDesc& desc, ShaderReflection* reflection,
        ct::Vector<unsigned char>* dxil, ct::String* error)
{
    if (!compiler_)
    {
        *error = "the shader compiler is not loaded";
        return false;
    }
    if (desc.dxil)
    {
        if (desc.dxilSize == 0)
        {
            *error = "ShaderDesc::dxilSize is zero";
            return false;
        }
        dxil->resize(desc.dxilSize);
        memcpy(dxil->data(), desc.dxil, desc.dxilSize);
    }
    else if (!compileHlsl(desc.hlsl, strlen(desc.hlsl), targetProfile(desc.stage, highestModel_),
                     true, dxil, error, desc.entryPoint ? desc.entryPoint : "main"))
        return false;
    return reflect(desc.stage, *dxil, reflection, error);
}

ShaderCompiler::CacheKey ShaderCompiler::makeKey(const char* source, std::size_t size,
        const wchar_t* profile, bool hlsl2021, const char* entryPoint) const
{
    char flags[128] = {};
    snprintf(flags, sizeof(flags), "%ls|%d|prisma.d3d12.dxil.1|dxc %u.%u.%u.%016llx", profile,
            hlsl2021 ? 1 : 0, dxcMajor_, dxcMinor_, dxcCommits_,
            static_cast<unsigned long long>(dxcCommit_));
    CacheKey key;
    key.hashA = hashBytes(entryPoint, strlen(entryPoint) + 1,
            hashBytes(flags, strlen(flags), hashBytes(source, size, kSeedA)));
    key.hashB = hashBytes(entryPoint, strlen(entryPoint) + 1,
            hashBytes(flags, strlen(flags), hashBytes(source, size, kSeedB)));
    return key;
}

ShaderCompiler::~ShaderCompiler()
{
    if (compiler_) static_cast<IDxcCompiler3*>(compiler_)->Release();
    if (utils_) static_cast<IDxcUtils*>(utils_)->Release();
    if (module_) closeLibrary(module_);
}

bool ShaderCompiler::load(ct::String* error)
{
    const char* path = getenv("PRISMA_DXC_LIBRARY");
    if (!path || !*path)
    {
#ifdef _WIN32
        path = "dxcompiler.dll";
#else
        path = "libdxcompiler.so";
#endif
    }
    module_ = openLibrary(path);
    if (!module_)
    {
        *error = "could not load the shader compiler ";
        *error += path;
#ifdef _WIN32
        char code[32];
        snprintf(code, sizeof(code), " (error %lu)", static_cast<unsigned long>(GetLastError()));
        *error += code;
#else
        const char* reason = dlerror();
        if (reason)
        {
            *error += ": ";
            *error += reason;
        }
#endif
        return false;
    }
    DxcCreateInstanceProc create =
            reinterpret_cast<DxcCreateInstanceProc>(findSymbol(module_, "DxcCreateInstance"));
    if (!create)
    {
        *error = "DxcCreateInstance not found";
        return false;
    }
    IDxcUtils* utils = nullptr;
    IDxcCompiler3* compiler = nullptr;
    if (FAILED(create(CLSID_DxcUtils, IID_IDxcUtils, reinterpret_cast<void**>(&utils))) ||
            FAILED(create(CLSID_DxcCompiler, IID_IDxcCompiler3,
                    reinterpret_cast<void**>(&compiler))))
    {
        if (utils) utils->Release();
        *error = "could not create the shader compiler";
        return false;
    }
    utils_ = utils;
    compiler_ = compiler;
    readVersion();
    return true;
}

void ShaderCompiler::readVersion()
{
    IDxcVersionInfo2Query* info = nullptr;
    if (FAILED(static_cast<IDxcCompiler3*>(compiler_)->QueryInterface(kIidVersionInfo2,
                reinterpret_cast<void**>(&info))) ||
            !info)
        return;
    UINT32 major = 0;
    UINT32 minor = 0;
    UINT32 commits = 0;
    char* commit = nullptr;
    if (SUCCEEDED(info->GetVersion(&major, &minor)) &&
            SUCCEEDED(info->GetCommitInfo(&commits, &commit)) && commit)
    {
        dxcMajor_ = major;
        dxcMinor_ = minor;
        dxcCommits_ = commits;
        dxcCommit_ = hashBytes(commit, strlen(commit), kSeedA);
        versionKnown_ = true;
    }
#ifdef _WIN32
    if (commit) CoTaskMemFree(commit);
#else
    if (commit) free(commit);
#endif
    info->Release();
}

bool ShaderCompiler::compatibleHeader(const CacheHeader& header) const
{
    return versionKnown_ && header.magic == kCacheMagic && header.dxcMajor == dxcMajor_ &&
           header.dxcMinor == dxcMinor_ && header.dxcCommits == dxcCommits_ &&
           header.dxcCommit == dxcCommit_;
}

bool ShaderCompiler::compile(const ShaderDesc& desc, const HlslOptions& options,
        ShaderReflection* reflection, ct::Vector<unsigned char>* dxil, ct::String* hlsl,
        ct::String* error)
{
    if (!compiler_)
    {
        *error = "the shader compiler is not loaded";
        return false;
    }
    std::uint32_t model = 60;
    if (!spirvToHlsl(desc, options, &model, reflection, hlsl, error))
    {
        if (!strstr(error->c_str(), "SM < 6.7")) return false;
        if (!model67_)
        {
            *error = "the shader samples an integer texture, which needs shader model 6.7 with "
                     "advanced texture operations, and this device does not support them";
            return false;
        }
        model = 67;
        error->clear();
        if (!spirvToHlsl(desc, options, &model, reflection, hlsl, error)) return false;
    }
    if (options.reflectOnly) return true;
    if (model68_ && desc.stage == ShaderStage::Vertex && reflection->vertexBase)
    {
        model = 68;
        error->clear();
        if (!spirvToHlsl(desc, options, &model, reflection, hlsl, error)) return false;
    }
    return compileHlsl(hlsl->data(), hlsl->size(), targetProfile(desc.stage, model), false, dxil,
            error);
}

bool ShaderCompiler::compileHlsl(const char* source, std::size_t size, const wchar_t* profile,
        bool hlsl2021, ct::Vector<unsigned char>* dxil, ct::String* error, const char* entryPoint)
{
    if (!compiler_)
    {
        *error = "the shader compiler is not loaded";
        return false;
    }
    CacheKey key;
    const bool cached = versionKnown_ && (blobs_.retrieve || blobs_.insert);
    if (cached)
    {
        key = makeKey(source, size, profile, hlsl2021, entryPoint);
        if (loadCached(key, dxil)) return true;
    }
    if (!compileUncached(source, size, profile, hlsl2021, entryPoint, dxil, error)) return false;
    if (cached) storeCached(key, *dxil);
    return true;
}

bool ShaderCompiler::loadCached(const CacheKey& key, ct::Vector<unsigned char>* dxil)
{
    if (!blobs_.retrieve) return false;
    unsigned char probe = 0;
    const std::size_t size = blobs_.retrieve(blobs_.user, &key, sizeof(key), &probe, 0);
    if (size <= sizeof(CacheHeader)) return false;
    ct::Vector<unsigned char> blob;
    blob.resize(size);
    if (blobs_.retrieve(blobs_.user, &key, sizeof(key), blob.data(), size) != size) return false;
    CacheHeader header;
    memcpy(&header, blob.data(), sizeof(header));
    const unsigned char* payload = blob.data() + sizeof(header);
    const std::size_t payloadSize = size - sizeof(header);
    if (!compatibleHeader(header) || header.size != payloadSize ||
            header.hash != hashBytes(payload, payloadSize, kSeedA))
        return false;
    dxil->resize(payloadSize);
    memcpy(dxil->data(), payload, payloadSize);
    return true;
}

void ShaderCompiler::storeCached(const CacheKey& key, const ct::Vector<unsigned char>& dxil)
{
    if (!blobs_.insert) return;
    ct::Vector<unsigned char> blob;
    blob.resize(sizeof(CacheHeader) + dxil.size());
    CacheHeader header;
    header.magic = kCacheMagic;
    header.dxcMajor = dxcMajor_;
    header.dxcMinor = dxcMinor_;
    header.dxcCommits = dxcCommits_;
    header.dxcCommit = dxcCommit_;
    header.size = dxil.size();
    header.hash = hashBytes(dxil.data(), dxil.size(), kSeedA);
    memcpy(blob.data(), &header, sizeof(header));
    memcpy(blob.data() + sizeof(header), dxil.data(), dxil.size());
    blobs_.insert(blobs_.user, &key, sizeof(key), blob.data(), blob.size());
}

bool ShaderCompiler::compileUncached(const char* source, std::size_t size, const wchar_t* profile,
        bool hlsl2021, const char* entryPoint, ct::Vector<unsigned char>* dxil, ct::String* error)
{
    wchar_t entry[256] = {};
    std::size_t length = 0;
    for (; entryPoint[length] && length < 255; ++length)
        entry[length] = static_cast<unsigned char>(entryPoint[length]);
    if (length == 0 || entryPoint[length])
    {
        *error = "the entry point name is empty or too long";
        return false;
    }
    const wchar_t* arguments[] = { L"-E", entry, L"-T", profile, L"-HV", L"2021" };
    DxcBuffer buffer;
    buffer.Ptr = source;
    buffer.Size = size;
    buffer.Encoding = DXC_CP_UTF8;
    IDxcResult* result = nullptr;
    const HRESULT status = static_cast<IDxcCompiler3*>(compiler_)->Compile(&buffer,
            reinterpret_cast<LPCWSTR*>(arguments), hlsl2021 ? 6 : 4, nullptr, IID_IDxcResult,
            reinterpret_cast<void**>(&result));
    if (FAILED(status) || !result)
    {
        *error = "dxc did not run";
        return false;
    }

    HRESULT compiled = E_FAIL;
    result->GetStatus(&compiled);
    IDxcBlobEncoding* errors = nullptr;
    result->GetErrorBuffer(&errors);
    if (errors && errors->GetBufferSize() > 0)
        error->assign(static_cast<const char*>(errors->GetBufferPointer()),
                errors->GetBufferSize());
    if (errors) errors->Release();

    bool done = false;
    if (SUCCEEDED(compiled))
    {
        IDxcBlob* object = nullptr;
        result->GetResult(&object);
        if (object && object->GetBufferSize() > 0)
        {
            dxil->resize(object->GetBufferSize());
            memcpy(dxil->data(), object->GetBufferPointer(), object->GetBufferSize());
            done = true;
        }
        if (object) object->Release();
    }
    result->Release();
    if (!done && error->empty()) *error = "dxc produced no code";
    return done;
}

} // namespace d3d12
} // namespace prisma
