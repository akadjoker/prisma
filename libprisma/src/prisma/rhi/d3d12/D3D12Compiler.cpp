#include "D3D12Compiler.h"
#include "D3D12Common.h"
#include "D3D12Hlsl.h"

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

} // namespace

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
    return true;
}

bool ShaderCompiler::compile(const ShaderDesc& desc, bool flipY, ShaderReflection* reflection,
        ct::Vector<unsigned char>* dxil, ct::String* hlsl, ct::String* error)
{
    if (!compiler_)
    {
        *error = "the shader compiler is not loaded";
        return false;
    }
    std::uint32_t model = 60;
    if (!spirvToHlsl(desc, flipY, &model, reflection, hlsl, error))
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
        if (!spirvToHlsl(desc, flipY, &model, reflection, hlsl, error)) return false;
    }
    if (model68_ && desc.stage == ShaderStage::Vertex && reflection->vertexBase)
    {
        model = 68;
        error->clear();
        if (!spirvToHlsl(desc, flipY, &model, reflection, hlsl, error)) return false;
    }
    return compileHlsl(hlsl->data(), hlsl->size(), targetProfile(desc.stage, model), false, dxil,
            error);
}

bool ShaderCompiler::compileHlsl(const char* source, std::size_t size, const wchar_t* profile,
        bool hlsl2021, ct::Vector<unsigned char>* dxil, ct::String* error)
{
    if (!compiler_)
    {
        *error = "the shader compiler is not loaded";
        return false;
    }
    const wchar_t* arguments[] = { L"-E", L"main", L"-T", profile, L"-HV", L"2021" };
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
