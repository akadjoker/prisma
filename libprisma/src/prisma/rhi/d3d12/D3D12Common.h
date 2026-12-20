#pragma once

#include "prisma/rhi/Types.h"

#ifdef _WIN32
#include <d3d12.h>
#else
#include <vkd3d_windows.h>

#include <vkd3d_d3d12.h>
#endif

#include <cstdint>

#ifdef _WIN32
typedef HRESULT(__stdcall* PFN_D3D12_SERIALIZE_ROOT_SIGNATURE)(
        const D3D12_ROOT_SIGNATURE_DESC* root_signature_desc, D3D_ROOT_SIGNATURE_VERSION version,
        ID3DBlob** blob, ID3DBlob** error_blob);

#ifndef D3D12_CS_THREAD_GROUP_MAX_THREADS_PER_GROUP
#define D3D12_CS_THREAD_GROUP_MAX_THREADS_PER_GROUP 1024
#endif
#ifndef D3D12_ENCODE_BASIC_FILTER
#define D3D12_ENCODE_BASIC_FILTER(min, mag, mip, reduction)                                        \
    ((D3D12_FILTER) ((((min) & D3D12_FILTER_TYPE_MASK) << D3D12_MIN_FILTER_SHIFT) |                \
                     (((mag) & D3D12_FILTER_TYPE_MASK) << D3D12_MAG_FILTER_SHIFT) |                \
                     (((mip) & D3D12_FILTER_TYPE_MASK) << D3D12_MIP_FILTER_SHIFT) |                \
                     (((reduction) & D3D12_FILTER_REDUCTION_TYPE_MASK)                             \
                             << D3D12_FILTER_REDUCTION_TYPE_SHIFT)))
#endif
#ifndef D3D12_ENCODE_ANISOTROPIC_FILTER
#define D3D12_ENCODE_ANISOTROPIC_FILTER(reduction)                                                 \
    ((D3D12_FILTER) (D3D12_ANISOTROPIC_FILTERING_BIT |                                             \
                     D3D12_ENCODE_BASIC_FILTER(D3D12_FILTER_TYPE_LINEAR, D3D12_FILTER_TYPE_LINEAR, \
                             D3D12_FILTER_TYPE_LINEAR, reduction)))
#endif
#endif

namespace prisma
{
namespace d3d12
{

const D3D_SHADER_MODEL kShaderModel67 = static_cast<D3D_SHADER_MODEL>(0x67);
const D3D12_FEATURE kFeatureOptions14 = static_cast<D3D12_FEATURE>(43);
// D3D12_IA_PATCH_MAX_CONTROL_POINT_COUNT, which MinGW's headers do not have.
const std::uint32_t kMaxPatchControlPoints = 32;

struct FeatureOptions14
{
    BOOL AdvancedTextureOpsSupported;
    BOOL WriteableMSAATexturesSupported;
    BOOL IndependentFrontAndBackStencilRefMaskSupported;
};

template<typename T>
class ComPtr
{
public:
    ComPtr() = default;
    explicit ComPtr(T* raw)
            : ptr_(raw)
    {
        if (ptr_) ptr_->AddRef();
    }
    ComPtr(const ComPtr& other)
            : ptr_(other.ptr_)
    {
        if (ptr_) ptr_->AddRef();
    }
    ComPtr(ComPtr&& other) noexcept
            : ptr_(other.ptr_)
    {
        other.ptr_ = nullptr;
    }
    ~ComPtr() { reset(); }

    ComPtr& operator=(const ComPtr& other)
    {
        if (this != &other)
        {
            if (other.ptr_) other.ptr_->AddRef();
            reset();
            ptr_ = other.ptr_;
        }
        return *this;
    }
    ComPtr& operator=(ComPtr&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    void reset()
    {
        if (ptr_) ptr_->Release();
        ptr_ = nullptr;
    }
    T* get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }
    void** put()
    {
        reset();
        return reinterpret_cast<void**>(&ptr_);
    }

private:
    T* ptr_ = nullptr;
};

inline std::uint64_t alignUp(std::uint64_t value, std::uint64_t alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

inline D3D12_COMPARISON_FUNC toD3D(CompareOp op)
{
    switch (op)
    {
        case CompareOp::Never:
            return D3D12_COMPARISON_FUNC_NEVER;
        case CompareOp::Less:
            return D3D12_COMPARISON_FUNC_LESS;
        case CompareOp::Equal:
            return D3D12_COMPARISON_FUNC_EQUAL;
        case CompareOp::LessEqual:
            return D3D12_COMPARISON_FUNC_LESS_EQUAL;
        case CompareOp::Greater:
            return D3D12_COMPARISON_FUNC_GREATER;
        case CompareOp::NotEqual:
            return D3D12_COMPARISON_FUNC_NOT_EQUAL;
        case CompareOp::GreaterEqual:
            return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        case CompareOp::Always:
            return D3D12_COMPARISON_FUNC_ALWAYS;
    }
    return D3D12_COMPARISON_FUNC_ALWAYS;
}

inline D3D12_STENCIL_OP toD3D(StencilOp op)
{
    switch (op)
    {
        case StencilOp::Keep:
            return D3D12_STENCIL_OP_KEEP;
        case StencilOp::Zero:
            return D3D12_STENCIL_OP_ZERO;
        case StencilOp::Replace:
            return D3D12_STENCIL_OP_REPLACE;
        case StencilOp::IncrementClamp:
            return D3D12_STENCIL_OP_INCR_SAT;
        case StencilOp::DecrementClamp:
            return D3D12_STENCIL_OP_DECR_SAT;
        case StencilOp::Invert:
            return D3D12_STENCIL_OP_INVERT;
        case StencilOp::IncrementWrap:
            return D3D12_STENCIL_OP_INCR;
        case StencilOp::DecrementWrap:
            return D3D12_STENCIL_OP_DECR;
    }
    return D3D12_STENCIL_OP_KEEP;
}

inline D3D12_BLEND toD3D(BlendFactor factor)
{
    switch (factor)
    {
        case BlendFactor::Zero:
            return D3D12_BLEND_ZERO;
        case BlendFactor::One:
            return D3D12_BLEND_ONE;
        case BlendFactor::SrcColor:
            return D3D12_BLEND_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor:
            return D3D12_BLEND_INV_SRC_COLOR;
        case BlendFactor::SrcAlpha:
            return D3D12_BLEND_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha:
            return D3D12_BLEND_INV_SRC_ALPHA;
        case BlendFactor::DstColor:
            return D3D12_BLEND_DEST_COLOR;
        case BlendFactor::OneMinusDstColor:
            return D3D12_BLEND_INV_DEST_COLOR;
        case BlendFactor::DstAlpha:
            return D3D12_BLEND_DEST_ALPHA;
        case BlendFactor::OneMinusDstAlpha:
            return D3D12_BLEND_INV_DEST_ALPHA;
        case BlendFactor::ConstantColor:
            return D3D12_BLEND_BLEND_FACTOR;
        case BlendFactor::OneMinusConstantColor:
            return D3D12_BLEND_INV_BLEND_FACTOR;
        case BlendFactor::SrcAlphaSaturate:
            return D3D12_BLEND_SRC_ALPHA_SAT;
        case BlendFactor::Src1Color:
            return D3D12_BLEND_SRC1_COLOR;
        case BlendFactor::OneMinusSrc1Color:
            return D3D12_BLEND_INV_SRC1_COLOR;
        case BlendFactor::Src1Alpha:
            return D3D12_BLEND_SRC1_ALPHA;
        case BlendFactor::OneMinusSrc1Alpha:
            return D3D12_BLEND_INV_SRC1_ALPHA;
    }
    return D3D12_BLEND_ZERO;
}

inline D3D12_BLEND toD3DAlpha(BlendFactor factor)
{
    switch (factor)
    {
        case BlendFactor::SrcColor:
            return D3D12_BLEND_SRC_ALPHA;
        case BlendFactor::OneMinusSrcColor:
            return D3D12_BLEND_INV_SRC_ALPHA;
        case BlendFactor::DstColor:
            return D3D12_BLEND_DEST_ALPHA;
        case BlendFactor::OneMinusDstColor:
            return D3D12_BLEND_INV_DEST_ALPHA;
        case BlendFactor::Src1Color:
            return D3D12_BLEND_SRC1_ALPHA;
        case BlendFactor::OneMinusSrc1Color:
            return D3D12_BLEND_INV_SRC1_ALPHA;
        default:
            return toD3D(factor);
    }
}

inline D3D12_BLEND_OP toD3D(BlendOp op)
{
    switch (op)
    {
        case BlendOp::Add:
            return D3D12_BLEND_OP_ADD;
        case BlendOp::Subtract:
            return D3D12_BLEND_OP_SUBTRACT;
        case BlendOp::ReverseSubtract:
            return D3D12_BLEND_OP_REV_SUBTRACT;
        case BlendOp::Min:
            return D3D12_BLEND_OP_MIN;
        case BlendOp::Max:
            return D3D12_BLEND_OP_MAX;
    }
    return D3D12_BLEND_OP_ADD;
}

inline D3D12_CULL_MODE toD3D(CullMode mode)
{
    switch (mode)
    {
        case CullMode::None:
            return D3D12_CULL_MODE_NONE;
        case CullMode::Front:
            return D3D12_CULL_MODE_FRONT;
        case CullMode::Back:
            return D3D12_CULL_MODE_BACK;
    }
    return D3D12_CULL_MODE_NONE;
}

inline D3D_PRIMITIVE_TOPOLOGY toD3D(Topology topology, std::uint32_t controlPoints)
{
    switch (topology)
    {
        case Topology::Triangles:
            return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        case Topology::TriangleStrip:
            return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
        case Topology::Lines:
            return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
        case Topology::LineStrip:
            return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
        case Topology::Points:
            return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
        case Topology::LinesAdjacency:
            return D3D_PRIMITIVE_TOPOLOGY_LINELIST_ADJ;
        case Topology::LineStripAdjacency:
            return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ;
        case Topology::TrianglesAdjacency:
            return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST_ADJ;
        case Topology::TriangleStripAdjacency:
            return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ;
        case Topology::Patches:
            if (controlPoints == 0 || controlPoints > kMaxPatchControlPoints)
                return D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
            return static_cast<D3D_PRIMITIVE_TOPOLOGY>(
                    D3D_PRIMITIVE_TOPOLOGY_1_CONTROL_POINT_PATCHLIST + (controlPoints - 1));
    }
    return D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
}

inline D3D12_PRIMITIVE_TOPOLOGY_TYPE toD3DType(Topology topology)
{
    switch (topology)
    {
        case Topology::Points:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
        case Topology::Lines:
        case Topology::LineStrip:
        case Topology::LinesAdjacency:
        case Topology::LineStripAdjacency:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        case Topology::Patches:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
        default:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    }
}

inline DXGI_FORMAT toDxgi(VertexFormat format)
{
    switch (format)
    {
        case VertexFormat::Float1:
            return DXGI_FORMAT_R32_FLOAT;
        case VertexFormat::Float2:
            return DXGI_FORMAT_R32G32_FLOAT;
        case VertexFormat::Float3:
            return DXGI_FORMAT_R32G32B32_FLOAT;
        case VertexFormat::Float4:
            return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case VertexFormat::Half2:
            return DXGI_FORMAT_R16G16_FLOAT;
        case VertexFormat::Half4:
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case VertexFormat::UByte4Norm:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case VertexFormat::Byte4Norm:
            return DXGI_FORMAT_R8G8B8A8_SNORM;
        case VertexFormat::UShort2Norm:
            return DXGI_FORMAT_R16G16_UNORM;
        case VertexFormat::UShort4Norm:
            return DXGI_FORMAT_R16G16B16A16_UNORM;
        case VertexFormat::Short2Norm:
            return DXGI_FORMAT_R16G16_SNORM;
        case VertexFormat::Short4Norm:
            return DXGI_FORMAT_R16G16B16A16_SNORM;
        case VertexFormat::Int1010102Norm:
            return DXGI_FORMAT_UNKNOWN;
        case VertexFormat::UByte4:
            return DXGI_FORMAT_R8G8B8A8_UINT;
        case VertexFormat::UShort4:
            return DXGI_FORMAT_R16G16B16A16_UINT;
        case VertexFormat::UInt1:
            return DXGI_FORMAT_R32_UINT;
        case VertexFormat::UInt2:
            return DXGI_FORMAT_R32G32_UINT;
        case VertexFormat::UInt3:
            return DXGI_FORMAT_R32G32B32_UINT;
        case VertexFormat::UInt4:
            return DXGI_FORMAT_R32G32B32A32_UINT;
    }
    return DXGI_FORMAT_UNKNOWN;
}

inline DXGI_FORMAT toDxgi(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::None:
            return DXGI_FORMAT_UNKNOWN;
        case TextureFormat::R8:
            return DXGI_FORMAT_R8_UNORM;
        case TextureFormat::RG8:
            return DXGI_FORMAT_R8G8_UNORM;
        case TextureFormat::RGBA8:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case TextureFormat::RGBA8Srgb:
            return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case TextureFormat::RGB10A2:
            return DXGI_FORMAT_R10G10B10A2_UNORM;
        case TextureFormat::RGBA16F:
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case TextureFormat::R11G11B10F:
            return DXGI_FORMAT_R11G11B10_FLOAT;
        case TextureFormat::R16F:
            return DXGI_FORMAT_R16_FLOAT;
        case TextureFormat::RG16F:
            return DXGI_FORMAT_R16G16_FLOAT;
        case TextureFormat::R32F:
            return DXGI_FORMAT_R32_FLOAT;
        case TextureFormat::RG32F:
            return DXGI_FORMAT_R32G32_FLOAT;
        case TextureFormat::RGBA32F:
            return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case TextureFormat::R32UInt:
            return DXGI_FORMAT_R32_UINT;
        case TextureFormat::Depth32F:
            return DXGI_FORMAT_D32_FLOAT;
        case TextureFormat::Depth24Stencil8:
            return DXGI_FORMAT_D24_UNORM_S8_UINT;
        case TextureFormat::BC1:
            return DXGI_FORMAT_BC1_UNORM;
        case TextureFormat::BC1Srgb:
            return DXGI_FORMAT_BC1_UNORM_SRGB;
        case TextureFormat::BC2:
            return DXGI_FORMAT_BC2_UNORM;
        case TextureFormat::BC2Srgb:
            return DXGI_FORMAT_BC2_UNORM_SRGB;
        case TextureFormat::BC3:
            return DXGI_FORMAT_BC3_UNORM;
        case TextureFormat::BC3Srgb:
            return DXGI_FORMAT_BC3_UNORM_SRGB;
        case TextureFormat::BC4:
            return DXGI_FORMAT_BC4_UNORM;
        case TextureFormat::BC5:
            return DXGI_FORMAT_BC5_UNORM;
        case TextureFormat::BC6H:
            return DXGI_FORMAT_BC6H_UF16;
        case TextureFormat::BC7:
            return DXGI_FORMAT_BC7_UNORM;
        case TextureFormat::BC7Srgb:
            return DXGI_FORMAT_BC7_UNORM_SRGB;
        case TextureFormat::RGBA32UInt:
            return DXGI_FORMAT_R32G32B32A32_UINT;
        default:
            return DXGI_FORMAT_UNKNOWN;
    }
}

inline DXGI_FORMAT toTypeless(DXGI_FORMAT format)
{
    switch (format)
    {
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            return DXGI_FORMAT_R8G8B8A8_TYPELESS;
        case DXGI_FORMAT_BC1_UNORM:
        case DXGI_FORMAT_BC1_UNORM_SRGB:
            return DXGI_FORMAT_BC1_TYPELESS;
        case DXGI_FORMAT_BC2_UNORM:
        case DXGI_FORMAT_BC2_UNORM_SRGB:
            return DXGI_FORMAT_BC2_TYPELESS;
        case DXGI_FORMAT_BC3_UNORM:
        case DXGI_FORMAT_BC3_UNORM_SRGB:
            return DXGI_FORMAT_BC3_TYPELESS;
        case DXGI_FORMAT_BC7_UNORM:
        case DXGI_FORMAT_BC7_UNORM_SRGB:
            return DXGI_FORMAT_BC7_TYPELESS;
        case DXGI_FORMAT_D32_FLOAT:
            return DXGI_FORMAT_R32_TYPELESS;
        case DXGI_FORMAT_D24_UNORM_S8_UINT:
            return DXGI_FORMAT_R24G8_TYPELESS;
        default:
            return format;
    }
}

inline DXGI_FORMAT depthShaderFormat(TextureFormat format)
{
    return format == TextureFormat::Depth32F ? DXGI_FORMAT_R32_FLOAT
                                             : DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
}

inline DXGI_FORMAT uavFormat(DXGI_FORMAT format)
{
    return format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ? DXGI_FORMAT_R8G8B8A8_UNORM : format;
}

inline D3D12_FILTER_TYPE toD3D(Filter filter)
{
    return filter == Filter::Linear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
}

inline D3D12_TEXTURE_ADDRESS_MODE toD3D(AddressMode mode)
{
    switch (mode)
    {
        case AddressMode::Repeat:
            return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        case AddressMode::MirroredRepeat:
            return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        case AddressMode::ClampToEdge:
            return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    }
    return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
}

} // namespace d3d12
} // namespace prisma
