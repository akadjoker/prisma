#pragma once

#include "D3D12Common.h"

namespace prisma
{
namespace d3d12
{

// The parts of ID3D12ShaderReflection that the driver reads. d3d12shader.h comes with the
// Windows SDK only, so they are declared here, in the order of that header.
struct ShaderSummary
{
    UINT version;
    LPCSTR creator;
    UINT flags;
    UINT constantBuffers;
    UINT boundResources;
    // The rest of D3D12_SHADER_DESC, which GetDesc writes and nothing here reads.
    UINT unread[64];
};

struct ShaderResource
{
    LPCSTR name;
    UINT type;
    UINT bindPoint;
    UINT bindCount;
    UINT flags;
    UINT returnType;
    UINT dimension;
    UINT samples;
    UINT space;
    UINT id;
};

// D3D_SHADER_INPUT_TYPE and D3D_SRV_DIMENSION values.
const UINT kInputCbuffer = 0;
const UINT kInputTexture = 2;
const UINT kInputSampler = 3;
const UINT kInputUavTyped = 4;
const UINT kInputUavStructured = 6;
const UINT kInputUavByteAddress = 8;
const UINT kDimensionBuffer = 1;

struct IShaderReflectionQuery : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetDesc(ShaderSummary* summary) = 0;
    virtual void* STDMETHODCALLTYPE GetConstantBufferByIndex(UINT index) = 0;
    virtual void* STDMETHODCALLTYPE GetConstantBufferByName(LPCSTR name) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResourceBindingDesc(UINT index, ShaderResource* bound) = 0;
};

} // namespace d3d12
} // namespace prisma
