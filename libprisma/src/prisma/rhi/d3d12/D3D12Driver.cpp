#define INITGUID
#include "D3D12Common.h"

#include <vkd3d_dxcapi.h>

#include "D3D12Compiler.h"
#include "D3D12Hlsl.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/Format.h"
#include "prisma/rhi/HandleCast.h"

#include <ct/hashmap.hpp>
#include <ct/slotmap32.hpp>
#include <ct/string.hpp>
#include <ct/thread.hpp>
#include <ct/vector.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <dxgi1_5.h>
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace prisma
{

namespace
{

using namespace d3d12;

const std::uint32_t kFrames = 2;
const std::uint32_t kUniformSlots = 12;
const std::uint32_t kTextureSlots = 32;
const std::uint32_t kStorageBufferSlots = 16;
const std::uint32_t kStorageTextureSlots = 8;
const std::uint32_t kPushDwords = kMaxPushConstantSize / 4;
const std::uint32_t kRootPush = 0;
const std::uint32_t kRootUniforms = 1;
const std::uint32_t kViewDescriptors = 262144;
const std::uint64_t kUploadRingBytes = 8u << 20;
const DXGI_FORMAT kDepthStencilFormat = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
const DXGI_FORMAT kWindowFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
const std::uint32_t kRootSrvs = 2;
const std::uint32_t kRootSamplers = 3;
const std::uint32_t kRootUavBuffers = 4;
const std::uint32_t kRootUavTextures = 5;
const std::uint32_t kRootBase = 6;
const std::uint32_t kSamplerHeapSize = 2048;
const std::uint32_t kSamplerTables = kSamplerHeapSize / kTextureSlots;
const std::uint32_t kMaxMipViews = 16;
const std::uint32_t kAllMips = 0xFFFFFFFFu;
const std::uint64_t kPendingFence = ~0ull;
const std::uint32_t kCpuDescriptorBlock = 256;
const std::uint32_t kFillChunk = 65536;
const std::uint32_t kImmediateViews = 65536;
const std::uint32_t kNoSampler = 0xFFFFFFFFu;
const std::uint32_t kQuerySlots = 4;
const std::uint32_t kPoolQueries = 4096;
const std::uint32_t kNullUavViews = kStorageBufferSlots + kStorageTextureSlots;
const std::uint32_t kMaxSegments = 255;
const std::uint32_t kMaxListWaits = 8;
const D3D12_RESOURCE_STATES kShaderResourceState =
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
const UINT kPromotedTextureReads = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                   D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
                                   D3D12_RESOURCE_STATE_COPY_SOURCE;
const UINT kPromotedBufferReads =
        kPromotedTextureReads | D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER |
        D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;

const char* const kMipgenCommon = R"(
cbuffer Mipgen : register(b0, space15)
{
    uint3 outputResolution;
    uint arrayIndex;
    float3 outputResolution_rcp;
    uint mipgen_options;
};
SamplerState customsampler : register(s0, space1);

float3 ApplySRGBCurve_Fast(float3 x)
{
    return select(x < 0.0031308, 12.92 * x, 1.13005 * sqrt(x - 0.00228) - 0.13448 * x + 0.005719);
}

float3 uv_to_cubemap(float2 uv, uint faceIndex)
{
    uv = uv * 2 - 1;
    uv.y *= -1;
    switch (faceIndex)
    {
        case 0:
            return float3(1, uv.y, -uv.x);
        case 1:
            return float3(-1, uv.yx);
        case 2:
            return float3(uv.x, 1, -uv.y);
        case 3:
            return float3(uv.x, -1, uv.y);
        case 4:
            return float3(uv, 1);
        case 5:
            return float3(-uv.x, uv.y, -1);
        default:
            return 0;
    }
}
)";

const char* const kMipgen2D = R"(
Texture2DArray<float4> input : register(t0, space1);
RWTexture2DArray<float4> output : register(u0, space3);

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    if (DTid.x < outputResolution.x && DTid.y < outputResolution.y)
    {
        float2 uv = ((float2)DTid.xy + 0.5f) * (float2)outputResolution_rcp.xy;
        float4 color = input.SampleLevel(customsampler, float3(uv, DTid.z), 0);

        if (mipgen_options & (1 << 1))
        {
            color.rgb = ApplySRGBCurve_Fast(color.rgb);
        }

        output[DTid] = color;
    }
}
)";

const char* const kMipgenCube = R"(
TextureCubeArray<float4> input : register(t0, space1);
RWTexture2DArray<float4> output : register(u0, space3);

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    if (DTid.x < outputResolution.x && DTid.y < outputResolution.y)
    {
        float2 uv = ((float2)DTid.xy + 0.5f) * outputResolution_rcp.xy;
        float3 N = uv_to_cubemap(uv, DTid.z);

        float4 color = input.SampleLevel(customsampler, float4(N, arrayIndex), 0);
        if (mipgen_options & (1 << 1))
        {
            color.rgb = ApplySRGBCurve_Fast(color.rgb);
        }
        output[uint3(DTid.xy, DTid.z + arrayIndex * 6)] = color;
    }
}
)";

const char* const kMipgen3D = R"(
Texture3D<float4> input : register(t0, space1);
RWTexture3D<float4> output : register(u0, space3);

[numthreads(4, 4, 4)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    if (DTid.x < outputResolution.x && DTid.y < outputResolution.y && DTid.z < outputResolution.z)
    {
        float4 color = input.SampleLevel(customsampler, ((float3)DTid + 0.5f) * (float3)outputResolution_rcp, 0);
        if (mipgen_options & (1 << 1))
        {
            color.rgb = ApplySRGBCurve_Fast(color.rgb);
        }
        output[DTid] = color;
    }
}
)";

const char* const kDepthResolveVS = R"(
void main(uint vertexID : SV_VertexID, out float4 pos : SV_Position)
{
    pos.x = (float)(vertexID / 2) * 4.0 - 1.0;
    pos.y = (float)(vertexID % 2) * 4.0 - 1.0;
    pos.z = 0;
    pos.w = 1;
}
)";

const char* const kDepthResolvePS = R"(
Texture2DMS<float> input : register(t0, space1);

float main(float4 pos : SV_Position) : SV_Depth
{
    return input.Load(int2(pos.xy), 0).r;
}
)";

struct PendingMap
{
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
    std::uint64_t ringOffset = 0;
    std::uint64_t frame = 0;
    unsigned char* pointer = nullptr;
    ComPtr<ID3D12Resource> staging;
    bool ring = false;
    bool active = false;
};

struct D3D12Buffer
{
    ComPtr<ID3D12Resource> resource;
    D3D12_GPU_VIRTUAL_ADDRESS address = 0;
    std::uint32_t size = 0;
    BufferUsage usage = BufferUsage::Vertex;
    IndexFormat indexFormat = IndexFormat::UInt16;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    ct::Handle32<D3D12Buffer> self;
    bool touched = false;
    std::uint64_t bytes = 0;
    PendingMap map;
};

struct D3D12ShaderVariant
{
    ct::Vector<std::uint32_t> key;
    ct::Vector<unsigned char> code;
};

struct D3D12Shader
{
    ShaderStage stage = ShaderStage::Vertex;
    ct::Vector<unsigned char> code;
    ct::Vector<unsigned char> flippedCode;
    // Tessellation stages have no code of their own: each pairing of a pipeline writes one.
    ct::Vector<D3D12ShaderVariant> variants;
    ShaderReflection reflection;
    ct::Vector<std::uint32_t> spirv;
    // Given as HLSL or DXIL: code is used as it is, without the variants made from SPIR-V.
    bool native = false;
};

struct D3D12Pipeline
{
    ComPtr<ID3D12PipelineState> state;
    D3D_PRIMITIVE_TOPOLOGY topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    std::uint32_t strides[PipelineDesc::kMaxVertexBuffers] = {};
    VertexStep steps[PipelineDesc::kMaxVertexBuffers] = {};
    std::uint32_t vertexBufferCount = 0;
    std::uint32_t textureSlots[kTextureSlots] = {};
    std::uint32_t textureCount = 0;
    std::uint32_t storageSlots[PipelineDesc::kMaxStorageBuffers] = {};
    std::uint32_t storageCount = 0;
    std::uint32_t storageReadOnly = 0;
    std::uint32_t imageSlots[kStorageTextureSlots] = {};
    std::uint32_t imageCount = 0;
    bool compute = false;
    bool vertexBase = false;
    bool native = false;
    TargetFormats targets;
};

class DescriptorAllocator
{
public:
    void init(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type)
    {
        device_ = device;
        type_ = type;
        size_ = device->GetDescriptorHandleIncrementSize(type);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE allocate()
    {
        if (free_.empty())
        {
            D3D12_DESCRIPTOR_HEAP_DESC desc = {};
            desc.Type = type_;
            desc.NumDescriptors = kCpuDescriptorBlock;
            ComPtr<ID3D12DescriptorHeap> heap;
            if (FAILED(device_->CreateDescriptorHeap(&desc, IID_ID3D12DescriptorHeap, heap.put())))
                return D3D12_CPU_DESCRIPTOR_HANDLE();
            const D3D12_CPU_DESCRIPTOR_HANDLE start = heap->GetCPUDescriptorHandleForHeapStart();
            for (std::uint32_t i = 0; i < kCpuDescriptorBlock; ++i)
            {
                D3D12_CPU_DESCRIPTOR_HANDLE handle = start;
                handle.ptr += static_cast<SIZE_T>(kCpuDescriptorBlock - 1 - i) * size_;
                free_.push_back(handle);
            }
            heaps_.push_back(heap);
        }
        const D3D12_CPU_DESCRIPTOR_HANDLE handle = free_.back();
        free_.pop_back();
        return handle;
    }

    void release(D3D12_CPU_DESCRIPTOR_HANDLE handle)
    {
        if (handle.ptr) free_.push_back(handle);
    }

    void clear()
    {
        free_.clear();
        heaps_.clear();
    }

private:
    ID3D12Device* device_ = nullptr;
    D3D12_DESCRIPTOR_HEAP_TYPE type_ = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    UINT size_ = 0;
    ct::Vector<ComPtr<ID3D12DescriptorHeap>> heaps_;
    ct::Vector<D3D12_CPU_DESCRIPTOR_HANDLE> free_;
};

struct D3D12Image
{
    ComPtr<ID3D12Resource> resource;
    ct::Vector<D3D12_RESOURCE_STATES> states;
    std::uint32_t mipLevels = 1;
    std::uint32_t arraySize = 1;
    std::uint32_t planes = 1;
    std::uint32_t owners = 1;
    std::uint64_t bytes = 0;
    ct::Handle32<D3D12Image> self;
    bool touched = false;
};

struct TargetView
{
    std::uint32_t mip = 0;
    std::uint32_t layer = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE handle = {};
};

struct D3D12Texture
{
    ct::Handle32<D3D12Image> image;
    TextureType type = TextureType::Texture2D;
    TextureFormat format = TextureFormat::RGBA8;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::uint32_t mipLevels = 1;
    std::uint32_t samples = 1;
    std::uint32_t usage = 0;
    std::uint32_t requestedUsage = 0;
    std::uint64_t viewFormats = 0;
    DXGI_FORMAT plainFormat = DXGI_FORMAT_UNKNOWN;
    DXGI_FORMAT srvFormat = DXGI_FORMAT_UNKNOWN;
    D3D12_CPU_DESCRIPTOR_HANDLE srv = {};
    D3D12_CPU_DESCRIPTOR_HANDLE mipSrv[kMaxMipViews] = {};
    ct::Vector<TargetView> targetViews;
};

struct D3D12Sampler
{
    D3D12_CPU_DESCRIPTOR_HANDLE handle = {};
    std::uint32_t id = 0;
};

struct D3D12Readback
{
    ComPtr<ID3D12Resource> resource;
    std::uint64_t fenceValue = kPendingFence;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t rowPitch = 0;
    std::uint32_t bytes = 0;
};

struct BoundTexture
{
    TextureHandle texture;
    SamplerHandle sampler;
    std::uint32_t mip = kAllMips;
};

struct SamplerTable
{
    std::uint32_t ids[kTextureSlots];
    std::uint32_t slot = 0;
    std::uint64_t used = 0;
    bool valid = false;
};

struct ResolvePair
{
    ct::Handle32<D3D12Image> source;
    ct::Handle32<D3D12Image> destination;
    UINT sourceSubresource = 0;
    UINT destinationSubresource = 0;
    std::uint32_t sourceMip = 0;
    std::uint32_t sourceLayer = 0;
    std::uint32_t destinationMip = 0;
    std::uint32_t destinationLayer = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    bool depth = false;
    TextureFormat depthFormat = TextureFormat::Depth32F;
    D3D12_CPU_DESCRIPTOR_HANDLE destinationView = {};
};

D3D12_QUERY_TYPE occlusionType(QueryType type)
{
    return type == QueryType::Samples ? D3D12_QUERY_TYPE_OCCLUSION
                                      : D3D12_QUERY_TYPE_BINARY_OCCLUSION;
}

struct D3D12Query
{
    QueryType type = QueryType::Occlusion;
    std::uint32_t slots[kQuerySlots] = {};
    std::uint64_t sequence[kQuerySlots] = {};
    std::uint64_t usedFrame[kQuerySlots] = {};
    std::uint64_t fence[kQuerySlots] = {};
    bool used[kQuerySlots] = {};
    std::int32_t active = -1;
    std::uint32_t next = 0;
};

struct QueryResolve
{
    ct::Handle32<D3D12Query> query;
    std::uint32_t slot = 0;
};

struct ComputeAccess
{
    std::uint64_t object = 0;
    std::uint32_t mip = 0;

    bool operator==(const ComputeAccess& other) const
    {
        return object == other.object && mip == other.mip;
    }
};

struct BoundStorage
{
    BufferHandle handle;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

struct DrawSignature
{
    bool indexed = false;
    std::uint32_t stride = 0;
    ComPtr<ID3D12CommandSignature> signature;
};

struct BoundImage
{
    TextureHandle texture;
    std::uint32_t mip = 0;
    StorageAccess access = StorageAccess::ReadWrite;
};

struct UniformBinding
{
    BufferHandle buffer;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

struct TrackedState
{
    ID3D12Resource* resource = nullptr;
    UINT subresource = 0;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    bool buffer = false;
    bool promoted = false;
};

struct StateRef
{
    D3D12_RESOURCE_STATES* state = nullptr;
    bool* promoted = nullptr;
};

struct RecordingState
{
    bool passActive_ = false;
    bool passSkipped_ = false;
    bool passOffscreen_ = false;
    // The pipeline last bound in the pass has HLSL or DXIL shaders, so viewport and scissor are
    // not mirrored.
    bool passNative_ = false;
    Viewport viewport_;
    Rect scissor_;
    std::uint32_t passWidth_ = 0;
    std::uint32_t passHeight_ = 0;
    TargetFormats passFormats_;
    ct::Vector<ResolvePair> resolves_;
    ct::Vector<D3D12_RESOURCE_BARRIER> barriers_;
    bool computeActive_ = false;
    bool computeRootSet_ = false;
    bool storageUsedInPass_ = false;
    bool occlusionActive_ = false;
    QueryHandle openOcclusion_;
    ct::Vector<ComputeAccess> computeWrites_;
    ct::Vector<ComputeAccess> computeReads_;
    bool storageDirty_ = true;
    bool imageDirty_ = true;
    bool textureDirty_ = true;
    bool uniformDirty_ = true;
    bool vertexDirty_ = true;
    bool indexDirty_ = true;
    bool pushDirty_ = true;
    bool baseDirty_ = true;
    bool rootSet_ = false;
    PipelineHandle storageTablePipeline_;
    PipelineHandle imageTablePipeline_;
    PipelineHandle texturesPipeline_;
    PipelineHandle pipeline_;
    PipelineHandle boundPipeline_;
    BoundStorage storageBindings_[PipelineDesc::kMaxStorageBuffers];
    BoundImage imageBindings_[kStorageTextureSlots];
    BoundTexture boundTextures_[kTextureSlots];
    BufferHandle vertexBuffers_[PipelineDesc::kMaxVertexBuffers];
    std::uint32_t vertexOffsets_[PipelineDesc::kMaxVertexBuffers] = {};
    BufferHandle indexBuffer_;
    UniformBinding uniforms_[kUniformSlots];
    std::uint32_t push_[kPushDwords] = {};
    std::int32_t baseVertex_ = 0;
    std::uint32_t baseInstance_ = 0;
    std::uint32_t operationDepth_ = 0;
    bool operationImmediate_ = false;
    ct::Vector<ComPtr<ID3D12Resource>> operationStaging_;
    ct::HashMap<std::uint64_t, TrackedState> tracked_;

    void clearState()
    {
        ct::Vector<ResolvePair> resolves;
        ct::Vector<D3D12_RESOURCE_BARRIER> barriers;
        ct::Vector<ComputeAccess> writes;
        ct::Vector<ComputeAccess> reads;
        ct::Vector<ComPtr<ID3D12Resource>> staging;
        resolves.swap(resolves_);
        barriers.swap(barriers_);
        writes.swap(computeWrites_);
        reads.swap(computeReads_);
        staging.swap(operationStaging_);
        resolves.clear();
        barriers.clear();
        writes.clear();
        reads.clear();
        staging.clear();
        tracked_.clear();
        ct::HashMap<std::uint64_t, TrackedState> tracked =
                static_cast<decltype(tracked_)&&>(tracked_);
        *this = RecordingState();
        tracked_ = static_cast<decltype(tracked_)&&>(tracked);
        resolves.swap(resolves_);
        barriers.swap(barriers_);
        writes.swap(computeWrites_);
        reads.swap(computeReads_);
        staging.swap(operationStaging_);
    }
};

struct Recording : RecordingState
{
    const void* owner = nullptr;
    Queue queue = Queue::Graphics;
    D3D12_COMMAND_LIST_TYPE type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    bool implicit = false;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ID3D12GraphicsCommandList* commands_ = nullptr;
    std::uint32_t segment = 0;
    std::uint32_t epoch = 0;
    ct::Atomic<int> users;
};

struct Segment
{
    Recording* list = nullptr;
    ID3D12GraphicsCommandList* commands = nullptr;
    Queue queue = Queue::Graphics;
    std::uint32_t waitCount = 0;
    std::uint32_t waits[kMaxListWaits] = {};
    bool closed = false;
    bool decays = false;
    std::uint64_t value = 0;
};

thread_local Recording* tlsRecording = nullptr;
thread_local std::uint32_t tlsEpoch = 0;
thread_local char tlsThreadMark = 0;

class SharedLock
{
public:
    SharedLock(ct::Mutex& mutex, bool shared)
            : mutex_(shared ? &mutex : nullptr)
    {
        if (mutex_) mutex_->lock();
    }
    ~SharedLock()
    {
        if (mutex_) mutex_->unlock();
    }
    SharedLock(const SharedLock&) = delete;
    SharedLock& operator=(const SharedLock&) = delete;

private:
    ct::Mutex* mutex_;
};

struct Frame
{
    ComPtr<ID3D12CommandAllocator> allocator;
    ct::Vector<ComPtr<ID3D12GraphicsCommandList>> mainLists;
    std::size_t usedMain = 0;
    ct::Vector<Recording*> lists;
    std::size_t usedLists = 0;
    ComPtr<ID3D12DescriptorHeap> viewHeap;
    ComPtr<ID3D12Resource> upload;
    unsigned char* uploadMapped = nullptr;
    std::uint64_t uploadUsed = 0;
    std::uint32_t viewUsed = kNullUavViews;
    std::uint64_t fenceValue = 0;
};

struct Retired
{
    ComPtr<IUnknown> object;
    std::uint64_t fenceValue = 0;
};

class D3D12Driver final : public Driver
{
public:
    explicit D3D12Driver(const DriverDesc& desc)
            : log_(desc.log),
              asyncQueues_(desc.asyncQueues),
              blobs_(desc.blobCache)
    {
        main_.implicit = true;
        main_.owner = this;
        if (desc.d3d12)
        {
            platform_ = *desc.d3d12;
            havePlatform_ = true;
        }
    }

    ~D3D12Driver() override
    {
        if (queue_ && fence_) waitIdle();
        retired_.clear();
        buffers_.clear();
        pipelines_.clear();
        shaders_.clear();
        textures_.clear();
        images_.clear();
        samplers_.clear();
        readbacks_.clear();
        r().operationStaging_.clear();
        samplerTables_.clear();
        for (int i = 0; i < 3; ++i) mipPipelines_[i].reset();
        for (int i = 0; i < 2; ++i) depthResolvePipelines_[i].reset();
        queries_.clear();
        if (occlusionData_ && occlusionMapped_) occlusionData_->Unmap(0, nullptr);
        if (timeData_ && timeMapped_) timeData_->Unmap(0, nullptr);
        occlusionData_.reset();
        timeData_.reset();
        occlusionHeap_.reset();
        timeHeap_.reset();
        dispatchSignature_.reset();
        drawSignatures_.clear();
        samplerHeap_.reset();
        immediateHeap_.reset();
        srvAllocator_.clear();
        rtvAllocator_.clear();
        dsvAllocator_.clear();
        samplerAllocator_.clear();
        for (std::uint32_t i = 0; i < kFrames; ++i)
        {
            if (frames_[i].upload && frames_[i].uploadMapped) frames_[i].upload->Unmap(0, nullptr);
            destroyLists(frames_[i]);
            frames_[i] = Frame();
        }
        main_.list.reset();
        main_.allocator.reset();
        window_ = Window();
        immediateList_.reset();
        immediateAllocator_.reset();
        nullHeap_.reset();
        rootSignature_.reset();
        for (int i = 0; i < 2; ++i)
        {
            asyncFences_[i].reset();
            asyncQueue_[i].reset();
        }
        queue_.reset();
        fence_.reset();
        device_.reset();
#ifdef _WIN32
        adapter_.reset();
        factory_.reset();
        if (dxgiModule_) FreeLibrary(dxgiModule_);
#endif
        if (module_)
        {
#ifdef _WIN32
            FreeLibrary(static_cast<HMODULE>(module_));
#else
            dlclose(module_);
#endif
        }
    }

    bool init(DriverError* error)
    {
        if (!havePlatform_ || !platform_.framebufferSize)
        {
            log("d3d12: the platform needs a framebufferSize function");
            *error = DriverError::MissingPlatform;
            return false;
        }
        if (!loadLibrary())
        {
            *error = DriverError::LoaderFailed;
            return false;
        }
        ct::String compilerError;
        compiler_.setBlobCache(blobs_);
        if (!compiler_.load(&compilerError))
        {
            ct::String message = "d3d12: ";
            message += compilerError;
            log(message.c_str());
            *error = DriverError::LoaderFailed;
            return false;
        }
        if (!createDevice())
        {
            *error = DriverError::ContextFailed;
            return false;
        }
        return true;
    }

    DriverType type() const override { return DriverType::D3D12; }

    bool deviceLost() const override
    {
        return lost_ || (device_ && FAILED(device_->GetDeviceRemovedReason()));
    }

    MemoryUsage memoryUsage() const override
    {
        MemoryUsage usage;
        usage.usage = memoryOwn_;
#ifdef _WIN32
        if (adapter_)
        {
            DXGI_QUERY_VIDEO_MEMORY_INFO info = {};
            if (SUCCEEDED(
                        adapter_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
            {
                usage.budget = info.Budget;
                if (usage.usage < info.CurrentUsage) usage.usage = info.CurrentUsage;
            }
            else
                usage.budget = memoryCapacity_ * 8 / 10;
        }
#endif
        return usage;
    }
    const Caps& caps() const override { return caps_; }

    BufferHandle createBuffer(const BufferDesc& desc) override
    {
        if (desc.size == 0) return BufferHandle();
        D3D12Buffer buffer;
        buffer.size = desc.size;
        buffer.usage = desc.usage;
        buffer.indexFormat = desc.indexFormat;
        std::uint64_t size = desc.size;
        if (desc.usage == BufferUsage::Uniform) size = alignUp(size, 256);
        else if (desc.usage == BufferUsage::Storage)
            size = alignUp(size, 4);
        D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
        if (desc.usage == BufferUsage::Storage) flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if (!createResource(D3D12_HEAP_TYPE_DEFAULT, size, flags, D3D12_RESOURCE_STATE_COMMON,
                    &buffer.resource))
        {
            log("d3d12: createBuffer: could not create the buffer");
            return BufferHandle();
        }
        buffer.address = buffer.resource->GetGPUVirtualAddress();
        const D3D12_RESOURCE_DESC placed = buffer.resource->GetDesc();
        buffer.bytes = device_->GetResourceAllocationInfo(0, 1, &placed).SizeInBytes;
        memoryOwn_ += buffer.bytes;
        const BufferSlot slot = buffers_.insert(buffer);
        D3D12Buffer* stored = buffers_.get(slot);
        stored->self = slot;
        if (desc.data && !uploadNow(stored, 0, desc.data, desc.size))
        {
            log("d3d12: createBuffer: could not upload the data");
            memoryOwn_ -= stored->bytes;
            retire(stored->resource);
            buffers_.erase(slot);
            return BufferHandle();
        }
        return handleCast<BufferHandle>(slot);
    }

    ShaderHandle createShader(const ShaderDesc& desc) override
    {
        if (desc.stage == ShaderStage::Task || desc.stage == ShaderStage::Mesh)
        {
            log("d3d12: createShader: mesh and task shaders are not supported (Caps::meshShaders)");
            return ShaderHandle();
        }
        D3D12Shader shader;
        shader.stage = desc.stage;
        if (desc.hlsl || desc.dxil)
        {
            ct::String failure;
            if (!compiler_.compileNative(desc, &shader.reflection, &shader.code, &failure))
            {
                ct::String message = "d3d12: createShader failed: ";
                message += failure;
                log(message.c_str());
                return ShaderHandle();
            }
            shader.native = true;
            return handleCast<ShaderHandle>(shaders_.insert(shader));
        }
        ct::String hlsl;
        ct::String error;
        HlslOptions options;
        options.reflectOnly = isTessellation(desc.stage);
        if (!compiler_.compile(desc, options, &shader.reflection, &shader.code, &hlsl, &error))
        {
            ct::String message = "d3d12: createShader failed: ";
            message += error;
            if (!hlsl.empty())
            {
                message += "\n--- HLSL ---\n";
                message += hlsl;
            }
            log(message.c_str());
            return ShaderHandle();
        }
        shader.spirv.resize(desc.spirvSize / 4);
        memcpy(shader.spirv.data(), desc.spirv, desc.spirvSize / 4 * 4);
        return handleCast<ShaderHandle>(shaders_.insert(shader));
    }

    PipelineHandle createPipeline(const PipelineDesc& desc) override
    {
        const D3D12Shader* vertex = shaders_.get(handleCast<ShaderSlot>(desc.vertexShader));
        const D3D12Shader* fragment = shaders_.get(handleCast<ShaderSlot>(desc.fragmentShader));
        if (!vertex || (desc.fragmentShader.valid() && !fragment))
        {
            log("d3d12: createPipeline: invalid shader");
            return PipelineHandle();
        }
        if (!vertexLayoutFits(desc, caps_) || !bindingsFit(desc, caps_) || !rasterFits(desc, caps_))
        {
            log("d3d12: createPipeline: invalid vertex input or bindings, or a rasterizer "
                "setting the device does not support");
            return PipelineHandle();
        }
        const D3D12Shader* geometry = shaders_.get(handleCast<ShaderSlot>(desc.geometryShader));
        const D3D12Shader* control = shaders_.get(handleCast<ShaderSlot>(desc.tessControlShader));
        const D3D12Shader* evaluation = shaders_.get(handleCast<ShaderSlot>(desc.tessEvalShader));
        const bool patches = desc.topology == Topology::Patches;
        bool stagesValid = vertex->stage == ShaderStage::Vertex;
        if (desc.geometryShader.valid() &&
                (!geometry || geometry->stage != ShaderStage::Geometry || !caps_.geometryShaders))
            stagesValid = false;
        if (isAdjacency(desc.topology) && !geometry) stagesValid = false;
        if ((desc.tessControlShader.valid() &&
                    (!control || control->stage != ShaderStage::TessControl)) ||
                (desc.tessEvalShader.valid() &&
                        (!evaluation || evaluation->stage != ShaderStage::TessEval)) ||
                patches != (control && evaluation) ||
                (control != nullptr) != (evaluation != nullptr) ||
                (patches && (desc.patchControlPoints == 0 ||
                                    desc.patchControlPoints > caps_.maxPatchControlPoints)) ||
                ((control || evaluation) && !caps_.tessellation))
            stagesValid = false;
        for (std::uint32_t i = 0; stagesValid && i < desc.storageBufferCount; ++i)
            if (desc.storageBuffers[i].slot >= PipelineDesc::kMaxStorageBuffers)
                stagesValid = false;
        if (!specializationFits(desc.specializationConstants, desc.specializationConstantCount))
            stagesValid = false;
        if (!stagesValid)
        {
            log("d3d12: createPipeline: invalid shader handle, shader stage or topology, or a "
                "stage "
                "the device does not support");
            return PipelineHandle();
        }
        if (desc.taskShader.valid() || desc.meshShader.valid() || desc.feedbackVaryingCount > 0)
        {
            log("d3d12: createPipeline: mesh shaders and feedback not done yet");
            return PipelineHandle();
        }
        if (desc.attributeCount > PipelineDesc::kMaxAttributes ||
                desc.vertexBufferCount > PipelineDesc::kMaxVertexBuffers)
        {
            log("d3d12: createPipeline: too many vertex attributes or buffers");
            return PipelineHandle();
        }

        D3D12_INPUT_ELEMENT_DESC elements[PipelineDesc::kMaxAttributes] = {};
        for (std::uint32_t i = 0; i < desc.attributeCount; ++i)
        {
            const VertexAttribute& attribute = desc.attributes[i];
            if (attribute.buffer >= desc.vertexBufferCount ||
                    toDxgi(attribute.format) == DXGI_FORMAT_UNKNOWN)
            {
                log("d3d12: createPipeline: invalid vertex attribute");
                return PipelineHandle();
            }
            const bool instance = desc.vertexBuffers[attribute.buffer].step == VertexStep::Instance;
            elements[i].SemanticName = "TEXCOORD";
            elements[i].SemanticIndex = attribute.location;
            elements[i].Format = toDxgi(attribute.format);
            elements[i].InputSlot = attribute.buffer;
            elements[i].AlignedByteOffset = attribute.offset;
            elements[i].InputSlotClass = instance ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA
                                                  : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
            elements[i].InstanceDataStepRate = instance ? 1 : 0;
        }

        const D3D12Shader* all[5] = { vertex, control, evaluation, geometry, fragment };
        for (int i = 1; i < 5; ++i)
            if (all[i] && all[i]->native != vertex->native)
            {
                log("d3d12: createPipeline: HLSL or DXIL shaders cannot be mixed with SPIR-V ones");
                return PipelineHandle();
            }
        if (vertex->native && desc.specializationConstantCount > 0)
        {
            log("d3d12: createPipeline: HLSL and DXIL shaders have no specialization constants");
            return PipelineHandle();
        }
        const bool flip = !desc.targets.window && !vertex->native;
        D3D12Shader* vertexShader = shaders_.get(handleCast<ShaderSlot>(desc.vertexShader));
        D3D12Shader* geometryShader = shaders_.get(handleCast<ShaderSlot>(desc.geometryShader));
        D3D12Shader* tessControlShader =
                shaders_.get(handleCast<ShaderSlot>(desc.tessControlShader));
        D3D12Shader* tessEvalShader = shaders_.get(handleCast<ShaderSlot>(desc.tessEvalShader));
        D3D12Shader* lastStage =
                geometryShader ? geometryShader : (tessEvalShader ? tessEvalShader : vertexShader);
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state = {};
        state.pRootSignature = rootSignature_.get();
        // In pipeline order. D3D12 links the stages by register, so each stage leaves out the
        // outputs the next one does not read.
        const D3D12Shader* stages[5] = { vertexShader, tessControlShader, tessEvalShader,
            geometryShader, fragment };
        D3D12_SHADER_BYTECODE* outputs[4] = { &state.VS, &state.HS, &state.DS, &state.GS };
        ct::Vector<unsigned char> variants[5];
        const D3D12Shader* partners[4] = { nullptr, tessEvalShader, tessControlShader, nullptr };
        for (int i = 0; i < 4; ++i)
        {
            if (!stages[i]) continue;
            const D3D12Shader* next = nullptr;
            for (int n = i + 1; n < 5 && !next; ++n) next = stages[n];
            if (!stageCode(stages[i], flip && stages[i] == lastStage, desc.specializationConstants,
                        desc.specializationConstantCount, &variants[i], outputs[i],
                        next ? &next->reflection.inputs : nullptr, partners[i],
                        desc.patchControlPoints))
                return PipelineHandle();
        }
        if (fragment && !stageCode(fragment, false, desc.specializationConstants,
                                desc.specializationConstantCount, &variants[4], &state.PS))
            return PipelineHandle();

        state.SampleMask = 0xFFFFFFFFu;
        state.InputLayout.pInputElementDescs = elements;
        state.InputLayout.NumElements = desc.attributeCount;
        state.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
        state.PrimitiveTopologyType = toD3DType(desc.topology);

        D3D12_RASTERIZER_DESC& raster = state.RasterizerState;
        raster.FillMode = desc.wireframe ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
        raster.CullMode = toD3D(desc.cullMode);
        raster.FrontCounterClockwise = (desc.frontFace == FrontFace::CounterClockwise) != flip;
        raster.DepthBias = static_cast<INT>(desc.depthBiasConstant);
        raster.DepthBiasClamp = desc.depthBiasClamp;
        raster.SlopeScaledDepthBias = desc.depthBiasSlope;
        raster.DepthClipEnable = !desc.depthClamp;
        raster.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

        D3D12_DEPTH_STENCIL_DESC& depth = state.DepthStencilState;
        depth.DepthEnable = desc.depthTest;
        depth.DepthWriteMask =
                desc.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = toD3D(desc.depthCompare);
        depth.StencilEnable = desc.stencilTest;
        depth.StencilReadMask = desc.stencilReadMask;
        depth.StencilWriteMask = desc.stencilWriteMask;
        depth.FrontFace.StencilFailOp = toD3D(desc.stencilFront.failOp);
        depth.FrontFace.StencilDepthFailOp = toD3D(desc.stencilFront.depthFailOp);
        depth.FrontFace.StencilPassOp = toD3D(desc.stencilFront.passOp);
        depth.FrontFace.StencilFunc = toD3D(desc.stencilFront.compare);
        depth.BackFace.StencilFailOp = toD3D(desc.stencilBack.failOp);
        depth.BackFace.StencilDepthFailOp = toD3D(desc.stencilBack.depthFailOp);
        depth.BackFace.StencilPassOp = toD3D(desc.stencilBack.passOp);
        depth.BackFace.StencilFunc = toD3D(desc.stencilBack.compare);

        D3D12_BLEND_DESC& blend = state.BlendState;
        blend.AlphaToCoverageEnable = desc.alphaToCoverage;
        blend.IndependentBlendEnable = desc.independentBlend;
        for (std::uint32_t i = 0; i < TargetFormats::kMaxColors; ++i)
        {
            BlendState target;
            if (desc.independentBlend) target = desc.targetBlend[i];
            else
            {
                target.blend = desc.blend;
                target.srcColor = desc.srcColor;
                target.dstColor = desc.dstColor;
                target.srcAlpha = desc.srcAlpha;
                target.dstAlpha = desc.dstAlpha;
                target.colorBlendOp = desc.colorBlendOp;
                target.alphaBlendOp = desc.alphaBlendOp;
                target.colorMask = desc.colorMask;
            }
            D3D12_RENDER_TARGET_BLEND_DESC& out = blend.RenderTarget[i];
            out.BlendEnable = target.blend;
            out.SrcBlend = toD3D(target.srcColor);
            out.DestBlend = toD3D(target.dstColor);
            out.BlendOp = toD3D(target.colorBlendOp);
            out.SrcBlendAlpha = toD3DAlpha(target.srcAlpha);
            out.DestBlendAlpha = toD3DAlpha(target.dstAlpha);
            out.BlendOpAlpha = toD3D(target.alphaBlendOp);
            out.LogicOp = D3D12_LOGIC_OP_NOOP;
            out.RenderTargetWriteMask = target.colorMask;
        }

        if (desc.targets.window)
        {
            state.NumRenderTargets = 1;
            state.RTVFormats[0] = kWindowFormat;
            state.DSVFormat = kDepthStencilFormat;
            state.SampleDesc.Count = 1;
        }
        else
        {
            if (desc.targets.colorCount > TargetFormats::kMaxColors)
            {
                log("d3d12: createPipeline: too many colour targets");
                return PipelineHandle();
            }
            state.NumRenderTargets = desc.targets.colorCount;
            for (std::uint32_t i = 0; i < desc.targets.colorCount; ++i)
                state.RTVFormats[i] = toDxgi(desc.targets.colors[i]);
            state.DSVFormat = toDxgi(desc.targets.depth);
            state.SampleDesc.Count = desc.targets.samples ? desc.targets.samples : 1;
        }

        D3D12Pipeline pipeline;
        pipeline.targets = desc.targets;
        std::uint32_t textureMask = 0;
        std::uint32_t storageMask = 0;
        std::uint32_t storageWritten = 0;
        std::uint32_t storageImages = 0;
        for (int i = 0; i < 5; ++i)
        {
            const D3D12Shader* stage = stages[i];
            if (!stage) continue;
            textureMask |= stage->reflection.textures;
            storageMask |= stage->reflection.storageBuffers;
            storageWritten |= stage->reflection.storageWritten;
            storageImages |= stage->reflection.storageImages;
            if (stage->stage == ShaderStage::Vertex)
                pipeline.vertexBase = stage->reflection.vertexBase;
        }
        if (storageImages)
        {
            log("d3d12: createPipeline: storage images in graphics shaders are not supported; "
                "the pipeline description has no storage textures to bind to them");
            return PipelineHandle();
        }
        for (std::uint32_t slot = 0; slot < kTextureSlots; ++slot)
            if (textureMask & (1u << slot)) pipeline.textureSlots[pipeline.textureCount++] = slot;
        if (storageMask >> PipelineDesc::kMaxStorageBuffers)
        {
            log("d3d12: createPipeline: a shader uses a storage buffer slot out of range");
            return PipelineHandle();
        }
        for (std::uint32_t slot = 0; slot < PipelineDesc::kMaxStorageBuffers; ++slot)
            if (storageMask & (1u << slot)) pipeline.storageSlots[pipeline.storageCount++] = slot;
        pipeline.storageReadOnly = storageMask & ~storageWritten;
        pipeline.native = vertex->native;
        pipeline.topology = toD3D(desc.topology, desc.patchControlPoints);
        pipeline.vertexBufferCount = desc.vertexBufferCount;
        for (std::uint32_t i = 0; i < desc.vertexBufferCount; ++i)
        {
            pipeline.strides[i] = desc.vertexBuffers[i].stride;
            pipeline.steps[i] = desc.vertexBuffers[i].step;
        }
        const HRESULT result = device_->CreateGraphicsPipelineState(&state, IID_ID3D12PipelineState,
                pipeline.state.put());
        if (FAILED(result))
        {
            logResult("createPipeline: CreateGraphicsPipelineState", result);
            return PipelineHandle();
        }
        return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
    }

    PipelineHandle createComputePipeline(const ComputePipelineDesc& desc) override
    {
        const D3D12Shader* shader = shaders_.get(handleCast<ShaderSlot>(desc.shader));
        bool valid = shader && shader->stage == ShaderStage::Compute &&
                     desc.uniformBlockCount <= ComputePipelineDesc::kMaxUniformBlocks &&
                     desc.textureCount <= ComputePipelineDesc::kMaxTextures &&
                     desc.storageBufferCount <= caps_.maxComputeStorageBuffers &&
                     desc.storageTextureCount <= caps_.maxComputeStorageTextures;
        for (std::uint32_t i = 0; valid && i < desc.uniformBlockCount; ++i)
            if (desc.uniformBlocks[i].slot >= kUniformSlots) valid = false;
        for (std::uint32_t i = 0; valid && i < desc.textureCount; ++i)
            if (desc.textures[i].slot >= kTextureSlots) valid = false;
        for (std::uint32_t i = 0; valid && i < desc.storageBufferCount; ++i)
            if (desc.storageBuffers[i].slot >= ComputePipelineDesc::kMaxStorageBuffers)
                valid = false;
        for (std::uint32_t i = 0; valid && i < desc.storageTextureCount; ++i)
            if (desc.storageTextures[i].slot >= ComputePipelineDesc::kMaxStorageTextures)
                valid = false;
        valid = valid && bindingsFit(desc, caps_) &&
                specializationFits(desc.specializationConstants, desc.specializationConstantCount);
        if (valid && (shader->reflection.storageBuffers >> ComputePipelineDesc::kMaxStorageBuffers))
            valid = false;
        if (!valid)
        {
            log("d3d12: createComputePipeline: invalid shader, or too many bindings or "
                "specialization constants");
            return PipelineHandle();
        }
        D3D12Pipeline pipeline;
        pipeline.compute = true;
        for (std::uint32_t slot = 0; slot < kTextureSlots; ++slot)
            if (shader->reflection.textures & (1u << slot))
                pipeline.textureSlots[pipeline.textureCount++] = slot;
        for (std::uint32_t slot = 0; slot < ComputePipelineDesc::kMaxStorageBuffers; ++slot)
            if (shader->reflection.storageBuffers & (1u << slot))
                pipeline.storageSlots[pipeline.storageCount++] = slot;
        for (std::uint32_t slot = 0; slot < kStorageTextureSlots; ++slot)
            if (shader->reflection.storageImages & (1u << slot))
                pipeline.imageSlots[pipeline.imageCount++] = slot;
        pipeline.storageReadOnly =
                shader->reflection.storageBuffers & ~shader->reflection.storageWritten;
        if (pipeline.storageCount > caps_.maxComputeStorageBuffers ||
                pipeline.imageCount > caps_.maxComputeStorageTextures)
        {
            log("d3d12: createComputePipeline: the shader uses too many storage bindings");
            return PipelineHandle();
        }

        D3D12_COMPUTE_PIPELINE_STATE_DESC state = {};
        state.pRootSignature = rootSignature_.get();
        ct::Vector<unsigned char> variant;
        if (shader->native && desc.specializationConstantCount > 0)
        {
            log("d3d12: createComputePipeline: HLSL and DXIL shaders have no specialization "
                "constants");
            return PipelineHandle();
        }
        if (!stageCode(shader, false, desc.specializationConstants,
                    desc.specializationConstantCount, &variant, &state.CS))
            return PipelineHandle();
        const HRESULT result = device_->CreateComputePipelineState(&state, IID_ID3D12PipelineState,
                pipeline.state.put());
        if (FAILED(result))
        {
            logResult("createComputePipeline: CreateComputePipelineState", result);
            return PipelineHandle();
        }
        return handleCast<PipelineHandle>(pipelines_.insert(pipeline));
    }

    TextureHandle createTexture(const TextureDesc& desc) override
    {
        D3D12Texture texture;
        if (!buildTexture(desc, &texture)) return TextureHandle();
        const bool depth = isDepthFormat(desc.format);
        const bool volume = desc.type == TextureType::Texture3D;
        const std::uint32_t layers = imageLayers(texture);
        const TextureHandle handle = handleCast<TextureHandle>(textures_.insert(texture));
        if (desc.data && !depth)
        {
            beginOperation();
            const std::uint32_t images = volume ? 1 : layers;
            const std::size_t imageBytes = levelBytes(desc.format, desc.width, desc.height);
            for (std::uint32_t i = 0; i < images; ++i)
            {
                TextureRegion region;
                region.layer = volume ? 0 : i;
                region.width = desc.width;
                region.height = desc.height;
                region.depth = volume ? texture.depth : 1;
                uploadRegion(handle, region, static_cast<const char*>(desc.data) + i * imageBytes);
            }
            if (desc.generateMipmaps && canGenerateMipmaps(desc.format, caps_.floatLinearFiltering))
                recordMipmaps(handle);
            endOperation();
        }
        return handle;
    }

    TextureHandle createTextureView(TextureHandle handle, TextureFormat format,
            const char*) override
    {
        const D3D12Texture* source = textures_.get(handleCast<TextureSlot>(handle));
        if (!source || !(source->viewFormats & formatBit(format)))
        {
            log("d3d12: createTextureView: invalid texture, or a format not in its viewFormats");
            return TextureHandle();
        }
        D3D12Texture view = *source;
        view.targetViews.clear();
        for (std::uint32_t i = 0; i < kMaxMipViews; ++i)
            view.mipSrv[i] = D3D12_CPU_DESCRIPTOR_HANDLE();
        view.format = format;
        view.plainFormat = toDxgi(format);
        view.srvFormat = view.plainFormat;
        view.usage = usageFor(view.requestedUsage, format);
        view.srv = srvAllocator_.allocate();
        D3D12Image* image = images_.get(view.image);
        createSrv(view, image->resource.get(), 0, view.mipLevels, view.srv);
        ++image->owners;
        return handleCast<TextureHandle>(textures_.insert(view));
    }

    SamplerHandle createSampler(const SamplerDesc& desc) override
    {
        D3D12_SAMPLER_DESC sampler = {};
        const bool anisotropic = desc.maxAnisotropy > 1.0f && caps_.maxAnisotropy > 1.0f;
        const D3D12_FILTER_REDUCTION_TYPE reduction =
                desc.compare ? D3D12_FILTER_REDUCTION_TYPE_COMPARISON
                             : D3D12_FILTER_REDUCTION_TYPE_STANDARD;
        if (anisotropic) sampler.Filter = D3D12_ENCODE_ANISOTROPIC_FILTER(reduction);
        else
            sampler.Filter = D3D12_ENCODE_BASIC_FILTER(toD3D(desc.minFilter), toD3D(desc.magFilter),
                    desc.mipFilter == MipFilter::Linear ? D3D12_FILTER_TYPE_LINEAR
                                                        : D3D12_FILTER_TYPE_POINT,
                    reduction);
        sampler.AddressU = toD3D(desc.addressU);
        sampler.AddressV = toD3D(desc.addressV);
        sampler.AddressW = toD3D(desc.addressW);
        sampler.MaxAnisotropy = 1;
        if (anisotropic)
            sampler.MaxAnisotropy = static_cast<UINT>(desc.maxAnisotropy < caps_.maxAnisotropy
                                                              ? desc.maxAnisotropy
                                                              : caps_.maxAnisotropy);
        sampler.ComparisonFunc = desc.compare ? toD3D(desc.compareOp) : D3D12_COMPARISON_FUNC_NEVER;
        sampler.MinLOD = 0.0f;
        sampler.MaxLOD = desc.mipFilter == MipFilter::None ? 0.25f : D3D12_FLOAT32_MAX;

        D3D12Sampler entry;
        entry.handle = samplerAllocator_.allocate();
        if (!entry.handle.ptr)
        {
            log("d3d12: createSampler: could not allocate a descriptor");
            return SamplerHandle();
        }
        device_->CreateSampler(&sampler, entry.handle);
        if (!freeSamplerIds_.empty())
        {
            entry.id = freeSamplerIds_.back();
            freeSamplerIds_.pop_back();
        }
        else
        {
            entry.id = static_cast<std::uint32_t>(samplerHandles_.size());
            samplerHandles_.push_back(D3D12_CPU_DESCRIPTOR_HANDLE());
        }
        samplerHandles_[entry.id] = entry.handle;
        return handleCast<SamplerHandle>(samplers_.insert(entry));
    }

    void updateTexture(TextureHandle handle, std::uint32_t mip, std::uint32_t layer,
            const void* data) override
    {
        const D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (r().passActive_ || !texture || (texture->usage & kTextureTransient) || !data ||
                isDepthFormat(texture->format) || texture->samples > 1 ||
                mip >= texture->mipLevels ||
                (texture->type != TextureType::Texture3D && layer >= layerCount(*texture, mip)))
        {
            log("d3d12: updateTexture: invalid handle, mip or layer, or called inside a render "
                "pass");
            return;
        }
        const bool volume = texture->type == TextureType::Texture3D;
        TextureRegion region;
        region.mip = mip;
        region.layer = volume ? 0 : layer;
        region.width = mipSize(texture->width, mip);
        region.height = mipSize(texture->height, mip);
        region.depth = volume ? mipSize(texture->depth, mip) : 1;
        beginOperation();
        uploadRegion(handle, region, data);
        endOperation();
    }

    void updateTextureRegion(TextureHandle handle, const TextureRegion& region,
            const void* data) override
    {
        const D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (r().passActive_ || !texture || (texture->usage & kTextureTransient) || !data ||
                isDepthFormat(texture->format) || texture->samples > 1 ||
                region.mip >= texture->mipLevels ||
                static_cast<std::uint64_t>(region.layer) + region.depth >
                        layerCount(*texture, region.mip) ||
                !validRegion(texture->format, mipSize(texture->width, region.mip),
                        mipSize(texture->height, region.mip), region))
        {
            log("d3d12: updateTextureRegion: invalid handle, mip, layer or rectangle, or called "
                "inside a render pass");
            return;
        }
        beginOperation();
        uploadRegion(handle, region, data);
        endOperation();
    }

    void generateMipmaps(TextureHandle handle) override
    {
        const D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (r().passActive_ || !texture || (texture->usage & kTextureTransient) ||
                texture->samples > 1 ||
                !canGenerateMipmaps(texture->format, caps_.floatLinearFiltering))
        {
            log("d3d12: generateMipmaps: invalid handle, a format that cannot be filtered, or "
                "called inside a render pass");
            return;
        }
        beginOperation();
        recordMipmaps(handle);
        endOperation();
    }

    void copyTexture(const TextureCopy& copy) override
    {
        const D3D12Texture* source = textures_.get(handleCast<TextureSlot>(copy.source));
        const D3D12Texture* destination = textures_.get(handleCast<TextureSlot>(copy.destination));
        if (r().passActive_ ||
                !validCopy(source, destination, copy,
                        source ? layerCount(*source, copy.sourceMip) : 0,
                        destination ? layerCount(*destination, copy.destinationMip) : 0) ||
                (source->usage & kTextureTransient) || (destination->usage & kTextureTransient))
        {
            log("d3d12: copyTexture: invalid textures, formats or rectangles, or called inside a "
                "render pass");
            return;
        }
        const bool sourceVolume = source->type == TextureType::Texture3D;
        const bool destinationVolume = destination->type == TextureType::Texture3D;
        const std::uint32_t sourceLayer = sourceVolume ? 0 : copy.sourceLayer;
        const std::uint32_t destinationLayer = destinationVolume ? 0 : copy.destinationLayer;
        D3D12Image* sourceImage = images_.get(source->image);
        D3D12Image* destinationImage = images_.get(destination->image);
        if (sourceImage == destinationImage && copy.sourceMip == copy.destinationMip &&
                sourceLayer == destinationLayer)
        {
            log("d3d12: copyTexture: the source and the destination are the same subresource");
            return;
        }
        if (isDepthFormat(source->format) &&
                (copy.sourceX != 0 || copy.sourceY != 0 || copy.destinationX != 0 ||
                        copy.destinationY != 0 ||
                        copy.width != mipSize(source->width, copy.sourceMip) ||
                        copy.height != mipSize(source->height, copy.sourceMip) ||
                        copy.width != mipSize(destination->width, copy.destinationMip) ||
                        copy.height != mipSize(destination->height, copy.destinationMip)))
        {
            log("d3d12: copyTexture: a depth texture can only be copied whole, from a level to a "
                "level of the same size");
            return;
        }

        beginOperation();
        ID3D12GraphicsCommandList* list = operationList();
        transitionRange(list, sourceImage, copy.sourceMip, 1, sourceLayer, 1,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
        transitionRange(list, destinationImage, copy.destinationMip, 1, destinationLayer, 1,
                D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_BOX box;
        box.left = copy.sourceX;
        box.top = copy.sourceY;
        box.front = sourceVolume ? copy.sourceLayer : 0;
        box.right = copy.sourceX + copy.width;
        box.bottom = copy.sourceY + copy.height;
        box.back = box.front + 1;
        for (std::uint32_t plane = 0; plane < sourceImage->planes; ++plane)
        {
            D3D12_TEXTURE_COPY_LOCATION from = {};
            from.pResource = sourceImage->resource.get();
            from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            from.SubresourceIndex =
                    subresourceIndex(*sourceImage, copy.sourceMip, sourceLayer, plane);
            D3D12_TEXTURE_COPY_LOCATION to = {};
            to.pResource = destinationImage->resource.get();
            to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            to.SubresourceIndex = subresourceIndex(*destinationImage, copy.destinationMip,
                    destinationLayer, plane);
            list->CopyTextureRegion(&to, copy.destinationX, copy.destinationY,
                    destinationVolume ? copy.destinationLayer : 0, &from, &box);
        }
        endOperation();
    }

    void copyBuffer(BufferHandle sourceHandle, std::uint32_t sourceOffset,
            BufferHandle destinationHandle, std::uint32_t destinationOffset,
            std::uint32_t size) override
    {
        D3D12Buffer* source = buffers_.get(handleCast<BufferSlot>(sourceHandle));
        D3D12Buffer* destination = buffers_.get(handleCast<BufferSlot>(destinationHandle));
        if (r().passActive_ || !source || !destination ||
                !validBufferCopy(true, source == destination, source->usage == BufferUsage::Index,
                        destination->usage == BufferUsage::Index, source->size, sourceOffset,
                        destination->size, destinationOffset, size))
        {
            log("d3d12: copyBuffer: invalid buffers or ranges, index and other buffers mixed, or "
                "called inside a render pass");
            return;
        }
        beginOperation();
        ID3D12GraphicsCommandList* list = operationList();
        if (source != destination) transitionBuffer(list, source, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transitionBuffer(list, destination, D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyBufferRegion(destination->resource.get(), destinationOffset,
                source->resource.get(), sourceOffset, size);
        endOperation();
        r().vertexDirty_ = true;
        r().indexDirty_ = true;
        r().uniformDirty_ = true;
    }

    void fillBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size,
            std::uint32_t value) override
    {
        D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (r().passActive_ || !buffer || size == 0 || offset % 4 != 0 || size % 4 != 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size)
        {
            log("d3d12: fillBuffer: invalid buffer, offset or size not a multiple of four or out "
                "of range, or called inside a render pass");
            return;
        }
        beginOperation();
        ID3D12GraphicsCommandList* list = operationList();
        transitionBuffer(list, buffer, D3D12_RESOURCE_STATE_COPY_DEST);
        std::uint32_t done = 0;
        while (done < size)
        {
            const std::uint32_t chunk = size - done < kFillChunk ? size - done : kFillChunk;
            unsigned char* mapped = nullptr;
            std::uint64_t sourceOffset = 0;
            ID3D12Resource* sourceResource = nullptr;
            if (!allocateStaging(chunk, 4, &sourceResource, &mapped, &sourceOffset)) break;
            std::uint32_t* words = reinterpret_cast<std::uint32_t*>(mapped);
            for (std::uint32_t i = 0; i < chunk / 4; ++i) words[i] = value;
            list->CopyBufferRegion(buffer->resource.get(), offset + done, sourceResource,
                    sourceOffset, chunk);
            done += chunk;
        }
        endOperation();
        r().vertexDirty_ = true;
        r().indexDirty_ = true;
        r().uniformDirty_ = true;
    }

    void clearDepth(TextureHandle handle, float depth) override
    {
        const D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (r().passActive_ || !texture || (texture->usage & kTextureTransient) ||
                !isDepthFormat(texture->format) || !(texture->usage & kTextureRenderTarget))
        {
            log("d3d12: clearDepth: not a depth render target, or called inside a render pass");
            return;
        }
        const std::uint32_t layers = layerCount(*texture, 0);
        for (std::uint32_t layer = 0; layer < layers; ++layer)
        {
            RenderPassDesc pass;
            pass.depth.texture = handle;
            pass.depth.layer = layer;
            pass.clearDepth = depth;
            beginRenderPass(pass);
            if (!r().passActive_) return;
            endRenderPass();
        }
    }

    void updateBuffer(BufferHandle handle, std::uint32_t offset, const void* data,
            std::uint32_t size) override
    {
        D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->map.active || !data || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size)
        {
            log("d3d12: updateBuffer: invalid buffer or range, or the buffer is mapped");
            return;
        }
        if (r().passActive_)
        {
            log("d3d12: updateBuffer: not allowed inside a render pass");
            return;
        }
        writeBuffer(buffer, offset, data, size);
    }

    void* mapBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size) override
    {
        D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || size == 0 || static_cast<std::uint64_t>(offset) + size > buffer->size ||
                r().passActive_ || buffer->map.active)
        {
            log("d3d12: mapBuffer: invalid buffer or range, or another map is open, or called "
                "inside a render pass");
            return nullptr;
        }
        PendingMap map;
        map.offset = offset;
        map.size = size;
        map.frame = frameCounter_;
        if (frameOpen_)
        {
            map.pointer = static_cast<unsigned char*>(allocateUpload(size, &map.ringOffset));
            map.ring = map.pointer != nullptr;
        }
        if (!map.pointer)
        {
            if (!createResource(D3D12_HEAP_TYPE_UPLOAD, size, D3D12_RESOURCE_FLAG_NONE,
                        D3D12_RESOURCE_STATE_GENERIC_READ, &map.staging))
            {
                log("d3d12: mapBuffer: could not create an upload buffer");
                return nullptr;
            }
            void* mapped = nullptr;
            D3D12_RANGE none = { 0, 0 };
            if (FAILED(map.staging->Map(0, &none, &mapped)))
            {
                log("d3d12: mapBuffer: could not map the upload buffer");
                return nullptr;
            }
            map.pointer = static_cast<unsigned char*>(mapped);
        }
        map.active = true;
        buffer->map = map;
        return map.pointer;
    }

    void unmapBuffer(BufferHandle handle) override
    {
        D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || !buffer->map.active)
        {
            log("d3d12: unmapBuffer: the buffer is not mapped");
            return;
        }
        if (r().passActive_)
        {
            log("d3d12: unmapBuffer: not allowed inside a render pass");
            return;
        }
        const PendingMap map = buffer->map;
        buffer->map = PendingMap();
        if (map.ring && frameOpen_ && map.frame == frameCounter_)
        {
            recordUpload(buffer, map.offset, map.size, map.ringOffset);
            return;
        }
        if (map.ring && frameCounter_ - map.frame >= kFrames)
        {
            log("d3d12: unmapBuffer: the frame of the map ended long ago, the data was dropped");
            return;
        }
        writeBuffer(buffer, map.offset, map.pointer, map.size);
    }

    void destroy(BufferHandle handle) override
    {
        D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer) return;
        memoryOwn_ -= buffer->bytes;
        retire(buffer->resource);
        buffers_.erase(handleCast<BufferSlot>(handle));
    }

    void destroy(ShaderHandle handle) override { shaders_.erase(handleCast<ShaderSlot>(handle)); }

    void destroy(PipelineHandle handle) override
    {
        D3D12Pipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(handle));
        if (!pipeline) return;
        retire(pipeline->state);
        pipelines_.erase(handleCast<PipelineSlot>(handle));
    }

    void destroy(TextureHandle handle) override
    {
        D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (!texture) return;
        releaseTextureViews(texture);
        const ct::Handle32<D3D12Image> imageHandle = texture->image;
        D3D12Image* image = images_.get(imageHandle);
        if (image && --image->owners == 0)
        {
            memoryOwn_ -= image->bytes;
            retire(image->resource);
            images_.erase(imageHandle);
        }
        textures_.erase(handleCast<TextureSlot>(handle));
        r().textureDirty_ = true;
    }

    void destroy(SamplerHandle handle) override
    {
        D3D12Sampler* sampler = samplers_.get(handleCast<SamplerSlot>(handle));
        if (!sampler) return;
        const std::uint32_t id = sampler->id;
        samplerAllocator_.release(sampler->handle);
        samplerHandles_[id] = D3D12_CPU_DESCRIPTOR_HANDLE();
        freeSamplerIds_.push_back(id);
        for (std::size_t i = 0; i < samplerTables_.size(); ++i)
        {
            for (std::uint32_t k = 0; k < kTextureSlots; ++k)
            {
                if (samplerTables_[i].ids[k] == id)
                {
                    samplerTables_[i].valid = false;
                    break;
                }
            }
        }
        samplers_.erase(handleCast<SamplerSlot>(handle));
        r().textureDirty_ = true;
    }

    QueryHandle createQuery(QueryType type) override
    {
        const bool time = type == QueryType::Time;
        if ((time && !caps_.timerQueries) || (!time && !caps_.occlusionQueries))
            return QueryHandle();

        D3D12Query query;
        query.type = type;
        ct::Vector<std::uint32_t>& freeSlots = time ? freeTime_ : freeOcclusion_;
        std::uint32_t& top = time ? timeTop_ : occlusionTop_;
        const std::uint32_t step = time ? 2 : 1;
        for (std::uint32_t i = 0; i < kQuerySlots; ++i)
        {
            if (!freeSlots.empty())
            {
                query.slots[i] = freeSlots[freeSlots.size() - 1];
                freeSlots.pop_back();
            }
            else if (top + step <= kPoolQueries)
            {
                query.slots[i] = top;
                top += step;
            }
            else
            {
                log("d3d12: createQuery: no query slots left");
                for (std::uint32_t used = 0; used < i; ++used)
                    freeSlots.push_back(query.slots[used]);
                return QueryHandle();
            }
        }
        return handleCast<QueryHandle>(queries_.insert(query));
    }

    void destroy(QueryHandle handle) override
    {
        const QuerySlot slot = handleCast<QuerySlot>(handle);
        const D3D12Query* query = queries_.get(slot);
        if (!query) return;
        if (query->active >= 0 && query->type != QueryType::Time) endQuery(handle);
        const bool time = query->type == QueryType::Time;
        for (std::uint32_t i = 0; i < kQuerySlots; ++i)
            (time ? freeTime_ : freeOcclusion_).push_back(query->slots[i]);
        queries_.erase(slot);
    }

    AccelerationStructureHandle createAccelerationStructure(
            const AccelerationStructureDesc&) override
    {
        notDone("createAccelerationStructure");
        return AccelerationStructureHandle();
    }
    void destroy(AccelerationStructureHandle) override
    {
        notDone("destroy(AccelerationStructureHandle)");
    }
    void buildTopLevel(AccelerationStructureHandle, const RayInstance*, std::uint32_t) override
    {
        notDone("buildTopLevel");
    }
    void refitBottomLevel(AccelerationStructureHandle) override { notDone("refitBottomLevel"); }
    void bindAccelerationStructure(std::uint32_t, AccelerationStructureHandle) override
    {
        notDone("bindAccelerationStructure");
    }

    SwapchainHandle createSwapchain(const SwapchainDesc&) override
    {
        notDone("createSwapchain");
        return SwapchainHandle();
    }
    void destroy(SwapchainHandle) override { notDone("destroy(SwapchainHandle)"); }

    ReadbackHandle requestReadback(const RenderTarget& source, const Rect& rect) override
    {
        if (onList("d3d12: requestReadback: not on a command list, only on the frame list"))
            return ReadbackHandle();
        D3D12Readback readback;
        beginOperation();
        const bool recorded = recordRead(source, rect, &readback.resource, &readback.rowPitch);
        const bool immediate = r().operationImmediate_;
        endOperation();
        if (!recorded) return ReadbackHandle();
        readback.width = rect.width;
        readback.height = rect.height;
        readback.fenceValue = immediate ? fenceValue_ : kPendingFence;
        const ReadbackSlot slot = readbacks_.insert(readback);
        if (!immediate) pendingReadbacks_.push_back(slot);
        return handleCast<ReadbackHandle>(slot);
    }

    bool readbackResult(ReadbackHandle handle, void* rgba) override
    {
        const D3D12Readback* readback = readbacks_.get(handleCast<ReadbackSlot>(handle));
        if (!readback || !rgba || readback->fenceValue == kPendingFence ||
                fence_->GetCompletedValue() < readback->fenceValue)
            return false;
        const std::uint32_t rowBytes = readback->bytes ? readback->bytes : readback->width * 4;
        const std::uint32_t rows = readback->bytes ? 1 : readback->height;
        const std::uint32_t pitch = readback->bytes ? readback->bytes : readback->rowPitch;
        void* mapped = nullptr;
        D3D12_RANGE range = { 0, static_cast<SIZE_T>(pitch) * rows };
        if (FAILED(readback->resource->Map(0, &range, &mapped))) return false;
        for (std::uint32_t y = 0; y < rows; ++y)
            memcpy(static_cast<unsigned char*>(rgba) + static_cast<std::size_t>(y) * rowBytes,
                    static_cast<const unsigned char*>(mapped) + static_cast<std::size_t>(y) * pitch,
                    rowBytes);
        D3D12_RANGE none = { 0, 0 };
        readback->resource->Unmap(0, &none);
        return true;
    }

    ReadbackHandle requestBufferReadback(BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) override
    {
        if (onList("d3d12: requestBufferReadback: not on a command list, only on the frame list"))
            return ReadbackHandle();
        D3D12Buffer* source = buffers_.get(handleCast<BufferSlot>(handle));
        if (r().passActive_ || !source || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > source->size)
        {
            log("d3d12: requestBufferReadback: invalid buffer or range, or called inside a render "
                "pass");
            return ReadbackHandle();
        }
        D3D12Readback readback;
        if (!createResource(D3D12_HEAP_TYPE_READBACK, size, D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_COPY_DEST, &readback.resource))
        {
            log("d3d12: requestBufferReadback: could not create the buffer");
            return ReadbackHandle();
        }
        beginOperation();
        ID3D12GraphicsCommandList* list = operationList();
        transitionBuffer(list, source, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyBufferRegion(readback.resource.get(), 0, source->resource.get(), offset, size);
        const bool immediate = r().operationImmediate_;
        endOperation();
        readback.bytes = size;
        readback.fenceValue = immediate ? fenceValue_ : kPendingFence;
        const ReadbackSlot slot = readbacks_.insert(readback);
        if (!immediate) pendingReadbacks_.push_back(slot);
        return handleCast<ReadbackHandle>(slot);
    }

    void destroy(ReadbackHandle handle) override
    {
        const ReadbackSlot slot = handleCast<ReadbackSlot>(handle);
        D3D12Readback* readback = readbacks_.get(slot);
        if (!readback) return;
        retire(readback->resource);
        readbacks_.erase(slot);
    }

    bool readBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size,
            void* data) override
    {
        if (onList("d3d12: readBuffer: not on a command list, only on the frame list"))
            return false;
        D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (r().passActive_ || !buffer || !data || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size)
        {
            log("d3d12: readBuffer: invalid buffer or range, or called inside a render pass");
            return false;
        }
        ComPtr<ID3D12Resource> readback;
        if (!createResource(D3D12_HEAP_TYPE_READBACK, size, D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_COPY_DEST, &readback))
            return false;
        ID3D12GraphicsCommandList* list = beginImmediate();
        if (!list) return false;
        transitionBuffer(list, buffer, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyBufferRegion(readback.get(), 0, buffer->resource.get(), offset, size);
        if (!endImmediate()) return false;
        void* mapped = nullptr;
        D3D12_RANGE range = { 0, size };
        if (FAILED(readback->Map(0, &range, &mapped))) return false;
        memcpy(data, mapped, size);
        D3D12_RANGE none = { 0, 0 };
        readback->Unmap(0, &none);
        return true;
    }

    void beginQuery(QueryHandle handle) override
    {
        if (onList("d3d12: beginQuery: not on a command list, only on the frame list")) return;
        D3D12Query* query = queries_.get(handleCast<QuerySlot>(handle));
        if (!query || !frameOpen_ || query->active >= 0 ||
                (query->type != QueryType::Time && (!r().passActive_ || r().occlusionActive_)))
        {
            log("d3d12: beginQuery: invalid or already open query, or an occlusion query outside a "
                "render pass");
            return;
        }
        std::uint32_t slot = kQuerySlots;
        for (std::uint32_t i = 0; i < kQuerySlots && slot == kQuerySlots; ++i)
        {
            const std::uint32_t candidate = (query->next + i) % kQuerySlots;
            if (!query->used[candidate] || query->usedFrame[candidate] + kFrames <= frameCounter_)
                slot = candidate;
        }
        if (slot == kQuerySlots)
        {
            log("d3d12: beginQuery: every copy of this query is still in use by the GPU");
            return;
        }
        query->next = (slot + 1) % kQuerySlots;
        query->active = static_cast<std::int32_t>(slot);
        query->sequence[slot] = 0;
        query->fence[slot] = 0;
        query->used[slot] = true;
        query->usedFrame[slot] = frameCounter_;

        ID3D12GraphicsCommandList* list = commands();
        const std::uint32_t index = query->slots[slot];
        if (query->type != QueryType::Time)
        {
            list->BeginQuery(occlusionHeap_.get(), occlusionType(query->type), index);
            r().occlusionActive_ = true;
            r().openOcclusion_ = handle;
        }
        else
            list->EndQuery(timeHeap_.get(), D3D12_QUERY_TYPE_TIMESTAMP, index);
    }

    void endQuery(QueryHandle handle) override
    {
        if (onList("d3d12: endQuery: not on a command list, only on the frame list")) return;
        D3D12Query* query = queries_.get(handleCast<QuerySlot>(handle));
        if (!query || query->active < 0 || !frameOpen_)
        {
            log("d3d12: endQuery: the query is not open");
            return;
        }
        const std::uint32_t slot = static_cast<std::uint32_t>(query->active);
        query->active = -1;
        query->sequence[slot] = ++querySequence_;
        query->fence[slot] = kPendingFence;

        ID3D12GraphicsCommandList* list = commands();
        const std::uint32_t index = query->slots[slot];
        if (query->type != QueryType::Time)
        {
            list->EndQuery(occlusionHeap_.get(), occlusionType(query->type), index);
            r().occlusionActive_ = false;
            r().openOcclusion_ = QueryHandle();
        }
        else
            list->EndQuery(timeHeap_.get(), D3D12_QUERY_TYPE_TIMESTAMP, index + 1);
        QueryResolve resolve;
        resolve.query = handleCast<QuerySlot>(handle);
        resolve.slot = slot;
        queryResolves_.push_back(resolve);
    }

    bool queryResult(QueryHandle handle, std::uint64_t* result, bool wait) override
    {
        D3D12Query* query = queries_.get(handleCast<QuerySlot>(handle));
        if (!query || !result) return false;

        const bool time = query->type == QueryType::Time;
        std::uint64_t bestSequence = 0;
        std::uint32_t bestSlot = 0;
        bool found = false;
        std::uint32_t newest = kQuerySlots;
        if (wait)
            for (std::uint32_t slot = 0; slot < kQuerySlots; ++slot)
                if (query->sequence[slot] != 0 &&
                        (newest == kQuerySlots || query->sequence[slot] > query->sequence[newest]))
                    newest = slot;
        if (wait && newest != kQuerySlots && frameOpen_ &&
                query->usedFrame[newest] == frameCounter_)
        {
            if (r().passActive_ || r().computeActive_)
            {
                log("d3d12: queryResult: waiting for a query of this frame needs its pass to be "
                    "ended");
                return false;
            }
            flushFrame();
        }
        for (std::uint32_t slot = 0; slot < kQuerySlots; ++slot)
        {
            if (query->sequence[slot] == 0 || query->sequence[slot] < bestSequence) continue;
            if (wait && slot != newest) continue;
            const std::uint64_t fence = query->fence[slot];
            if (fence == 0 || fence == kPendingFence) continue;
            if (fence_->GetCompletedValue() < fence)
            {
                if (!wait) continue;
                waitFence(fence);
            }
            const unsigned char* data =
                    (time ? timeMapped_ : occlusionMapped_) + query->slots[slot] * 8ull;
            std::uint64_t values[2] = { 0, 0 };
            memcpy(values, data, time ? 16 : 8);
            found = true;
            bestSequence = query->sequence[slot];
            bestSlot = slot;
            if (time)
                *result = static_cast<std::uint64_t>(static_cast<double>(values[1] - values[0]) *
                                                     1000000000.0 /
                                                     static_cast<double>(timestampFrequency_));
            else
                *result = query->type == QueryType::Samples ? values[0] : (values[0] ? 1 : 0);
        }
        if (found) query->sequence[bestSlot] = 0;
        return found;
    }

    void beginFrame() override
    {
        if (frameOpen_ || framePending_) present();
        Frame& frame = frames_[frameIndex_];
        waitFence(frame.fenceValue);
        ++frameCounter_;
        collectRetired();
        frame.allocator->Reset();
        resetLists(frame);
        frame.usedMain = 0;
        frame.uploadUsed = 0;
        frame.viewUsed = kNullUavViews;
        segmentCount_ = 0;
        mainWaitCount_ = 0;
        lastMainSegment_ = kMaxSegments;
        listsOpen_ = false;
        main_.commands_ = nullptr;
        main_.computeActive_ = false;
        main_.occlusionActive_ = false;
        main_.storageUsedInPass_ = false;
        resetBound(main_);
        tlsRecording = nullptr;
        frameThread_ = &tlsThreadMark;

        std::uint32_t width = 0;
        std::uint32_t height = 0;
        platform_.framebufferSize(platform_.user, &width, &height);
        windowReady_ = width != 0 && height != 0;
        if (windowReady_ &&
                (!window_.color[0] || width != window_.width || height != window_.height))
        {
            if (width == failedWidth_ && height == failedHeight_) windowReady_ = false;
            else if (!rebuildWindow(width, height))
            {
                failedWidth_ = width;
                failedHeight_ = height;
                return;
            }
            else
            {
                failedWidth_ = 0;
                failedHeight_ = 0;
            }
        }
        if (windowReady_)
        {
#ifdef _WIN32
            if (window_.swapChain) windowIndex_ = window_.swapChain->GetCurrentBackBufferIndex();
            else
#endif
                windowIndex_ = (windowIndex_ + 1) % kFrames;
        }
        frameOpen_ = true;
        framePending_ = true;
    }

    void beginRenderPass(const RenderPassDesc& desc) override
    {
        r().passActive_ = false;
        if (r().computeActive_)
        {
            log("d3d12: beginRenderPass: a compute pass is still open");
            return;
        }
        if (!frameOpen_)
        {
            log("d3d12: beginRenderPass: no frame in progress");
            return;
        }
        r().passOffscreen_ = desc.colorCount > 0 || desc.depth.texture.valid();
        r().passSkipped_ = false;
        if (!r().implicit && (r().queue != Queue::Graphics || !r().passOffscreen_))
        {
            log("d3d12: beginRenderPass: a command list draws only on the graphics queue, and "
                "only to textures");
            r().passSkipped_ = true;
            return;
        }
        ID3D12GraphicsCommandList* list = commands();
        if (r().passOffscreen_)
        {
            if (!setupTexturePass(desc)) return;
        }
        else if (!windowReady_)
        {
            r().passSkipped_ = true;
            r().passWidth_ = 0;
            r().passHeight_ = 0;
        }
        else
        {
            transition(list, window_.color[windowIndex_].get(), &window_.colorState[windowIndex_],
                    D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(list, window_.depth.get(), &window_.depthState,
                    D3D12_RESOURCE_STATE_DEPTH_WRITE);

            D3D12_CPU_DESCRIPTOR_HANDLE rtv = window_.rtv;
            rtv.ptr += static_cast<SIZE_T>(windowIndex_) * rtvSize_;
            const D3D12_CPU_DESCRIPTOR_HANDLE dsv = window_.dsv;
            list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
            if (desc.colorLoad == LoadOp::Clear)
                list->ClearRenderTargetView(rtv, desc.clearColor, 0, nullptr);
            UINT flags = 0;
            if (desc.depthLoad == LoadOp::Clear) flags |= D3D12_CLEAR_FLAG_DEPTH;
            if (desc.stencilLoad == LoadOp::Clear) flags |= D3D12_CLEAR_FLAG_STENCIL;
            if (flags)
                list->ClearDepthStencilView(dsv, static_cast<D3D12_CLEAR_FLAGS>(flags),
                        desc.clearDepth, static_cast<UINT8>(desc.clearStencil), 0, nullptr);

            r().passWidth_ = window_.width;
            r().passHeight_ = window_.height;
            r().passFormats_ = TargetFormats();
        }
        r().passActive_ = true;
        r().passNative_ = false;
        r().pipeline_ = PipelineHandle();
        r().boundPipeline_ = PipelineHandle();
        r().vertexDirty_ = true;
        r().indexDirty_ = true;
        for (std::uint32_t i = 0; i < PipelineDesc::kMaxVertexBuffers; ++i)
            r().vertexBuffers_[i] = BufferHandle();
        r().indexBuffer_ = BufferHandle();
        const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        list->OMSetBlendFactor(zero);
        list->OMSetStencilRef(0);

        Viewport viewport;
        viewport.width = static_cast<float>(r().passWidth_);
        viewport.height = static_cast<float>(r().passHeight_);
        setViewport(viewport);
        Rect scissor;
        scissor.width = r().passWidth_;
        scissor.height = r().passHeight_;
        setScissor(scissor);
    }

    void setViewport(const Viewport& viewport) override
    {
        if (!r().passActive_ || r().passSkipped_) return;
        r().viewport_ = viewport;
        D3D12_VIEWPORT converted;
        converted.TopLeftX = viewport.x;
        converted.TopLeftY = mirrored() ? static_cast<float>(r().passHeight_) -
                                                          (viewport.y + viewport.height)
                                                : viewport.y;
        converted.Width = viewport.width;
        converted.Height = viewport.height;
        converted.MinDepth = viewport.minDepth;
        converted.MaxDepth = viewport.maxDepth;
        commands()->RSSetViewports(1, &converted);
    }

    void setScissor(const Rect& rect) override
    {
        if (!r().passActive_ || r().passSkipped_) return;
        r().scissor_ = rect;
        std::int64_t left = rect.x < 0 ? 0 : rect.x;
        std::int64_t top = rect.y < 0 ? 0 : rect.y;
        std::int64_t right = static_cast<std::int64_t>(rect.x) + rect.width;
        std::int64_t bottom = static_cast<std::int64_t>(rect.y) + rect.height;
        if (right > r().passWidth_) right = r().passWidth_;
        if (bottom > r().passHeight_) bottom = r().passHeight_;
        if (right < left) right = left;
        if (bottom < top) bottom = top;
        D3D12_RECT converted;
        converted.left = static_cast<LONG>(left);
        converted.top = static_cast<LONG>(mirrored() ? r().passHeight_ - bottom : top);
        converted.right = static_cast<LONG>(right);
        converted.bottom = static_cast<LONG>(mirrored() ? r().passHeight_ - top : bottom);
        commands()->RSSetScissorRects(1, &converted);
    }

    void setStencilReference(std::uint32_t reference) override
    {
        if (r().passActive_) commands()->OMSetStencilRef(reference);
    }

    void setBlendConstants(const float color[4]) override
    {
        if (r().passActive_ && color) commands()->OMSetBlendFactor(color);
    }

    void bindPipeline(PipelineHandle handle) override
    {
        r().pipeline_ = handle;
        r().vertexDirty_ = true;
        const D3D12Pipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(handle));
        if (r().passActive_ && !r().passSkipped_ && pipeline && !pipeline->compute &&
                pipeline->native != r().passNative_)
        {
            r().passNative_ = pipeline->native;
            const Viewport viewport = r().viewport_;
            const Rect scissor = r().scissor_;
            setViewport(viewport);
            setScissor(scissor);
        }
    }

    bool mirrored() { return r().passOffscreen_ && !r().passNative_; }

    void bindVertexBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset) override
    {
        if (slot >= PipelineDesc::kMaxVertexBuffers)
        {
            log("d3d12: bindVertexBuffer: slot out of range");
            return;
        }
        r().vertexBuffers_[slot] = handle;
        r().vertexOffsets_[slot] = offset;
        r().vertexDirty_ = true;
    }

    void bindIndexBuffer(BufferHandle handle) override
    {
        r().indexBuffer_ = handle;
        r().indexDirty_ = true;
    }

    void bindUniformBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) override
    {
        const D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->usage != BufferUsage::Uniform || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size || slot >= kUniformSlots ||
                offset % 256 != 0 || size > 65536)
        {
            log("d3d12: bindUniformBuffer: invalid buffer, slot, offset or size");
            return;
        }
        r().uniforms_[slot].buffer = handle;
        r().uniforms_[slot].offset = offset;
        r().uniforms_[slot].size = size;
        r().uniformDirty_ = true;
    }

    void bindTexture(std::uint32_t slot, TextureHandle texture, SamplerHandle sampler) override
    {
        const D3D12Texture* bound = textures_.get(handleCast<TextureSlot>(texture));
        if (slot >= kTextureSlots || !bound || (bound->usage & kTextureTransient) ||
                (bound->samples > 1 && !(bound->usage & kTextureSampled)) ||
                !samplers_.contains(handleCast<SamplerSlot>(sampler)))
        {
            log("d3d12: bindTexture: invalid texture handle, sampler handle or slot");
            return;
        }
        r().boundTextures_[slot].texture = texture;
        r().boundTextures_[slot].sampler = sampler;
        r().boundTextures_[slot].mip = kAllMips;
        r().textureDirty_ = true;
    }

    void setPushConstants(std::uint32_t offset, const void* data, std::uint32_t size) override
    {
        if (!data || offset % 4 != 0 || size % 4 != 0 || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > kMaxPushConstantSize)
        {
            log("d3d12: setPushConstants: invalid range");
            return;
        }
        memcpy(reinterpret_cast<unsigned char*>(r().push_) + offset, data, size);
        r().pushDirty_ = true;
    }

    void bindTextureMip(std::uint32_t slot, TextureHandle texture, std::uint32_t mip,
            SamplerHandle sampler) override
    {
        const D3D12Texture* bound = textures_.get(handleCast<TextureSlot>(texture));
        if (slot >= kTextureSlots || !bound || (bound->usage & kTextureTransient) ||
                bound->samples > 1 || isDepthFormat(bound->format) || mip >= bound->mipLevels ||
                mip >= kMaxMipViews || !samplers_.contains(handleCast<SamplerSlot>(sampler)))
        {
            log("d3d12: bindTextureMip: invalid texture handle, mip, sampler handle or slot");
            return;
        }
        r().boundTextures_[slot].texture = texture;
        r().boundTextures_[slot].sampler = sampler;
        r().boundTextures_[slot].mip = mip;
        r().textureDirty_ = true;
    }

    void draw(std::uint32_t vertexCount, std::uint32_t firstVertex, std::uint32_t instanceCount,
            std::uint32_t firstInstance) override
    {
        if (!prepareDraw(false, static_cast<std::uint64_t>(firstVertex) + vertexCount,
                    instanceCount, static_cast<std::int32_t>(firstVertex), firstInstance))
            return;
        commands()->DrawInstanced(vertexCount, instanceCount, firstVertex, firstInstance);
    }

    void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex,
            std::uint32_t instanceCount, std::int32_t baseVertex,
            std::uint32_t firstInstance) override
    {
        const D3D12Buffer* indices = buffers_.get(handleCast<BufferSlot>(r().indexBuffer_));
        if (!indices || indices->usage != BufferUsage::Index)
        {
            log("d3d12: drawIndexed: no valid index buffer bound");
            return;
        }
        const std::uint64_t indexSize = indices->indexFormat == IndexFormat::UInt32 ? 4 : 2;
        if ((static_cast<std::uint64_t>(firstIndex) + indexCount) * indexSize > indices->size)
        {
            log("d3d12: drawIndexed: index range is outside the index buffer");
            return;
        }
        if (!prepareDraw(true, 0, instanceCount, baseVertex, firstInstance)) return;
        commands()->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, baseVertex,
                firstInstance);
    }

    void drawIndirect(BufferHandle handle, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride) override
    {
        indirectDraw(false, handle, offset, drawCount, stride, false, BufferHandle(), 0);
    }

    void drawIndexedIndirect(BufferHandle handle, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride) override
    {
        indirectDraw(true, handle, offset, drawCount, stride, false, BufferHandle(), 0);
    }

    void drawIndirectCount(BufferHandle handle, std::uint32_t offset, BufferHandle count,
            std::uint32_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride) override
    {
        if (!validCount(count, countOffset)) return;
        indirectDraw(false, handle, offset, maxDrawCount, stride, true, count, countOffset);
    }

    void drawIndexedIndirectCount(BufferHandle handle, std::uint32_t offset, BufferHandle count,
            std::uint32_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride) override
    {
        if (!validCount(count, countOffset)) return;
        indirectDraw(true, handle, offset, maxDrawCount, stride, true, count, countOffset);
    }
    void drawMesh(std::uint32_t, std::uint32_t, std::uint32_t) override { notDone("drawMesh"); }
    void drawMeshIndirect(BufferHandle, std::uint32_t, std::uint32_t, std::uint32_t) override
    {
        notDone("drawMeshIndirect");
    }

    void endRenderPass() override
    {
        if (!r().passActive_) return;
        if (r().occlusionActive_)
        {
            log("d3d12: endRenderPass: an occlusion query is still open");
            endQuery(r().openOcclusion_);
        }
        if (r().passOffscreen_) resolvePass();
        r().passActive_ = false;
        if (r().storageUsedInPass_)
        {
            uavBarrier(commands());
            r().storageUsedInPass_ = false;
        }
    }

    void drawFeedback(BufferHandle, std::uint32_t, std::uint32_t, std::uint32_t) override
    {
        notDone("drawFeedback");
    }

    void beginComputePass() override
    {
        if (r().passActive_ || r().computeActive_ || !frameOpen_)
        {
            log("d3d12: beginComputePass: needs a frame in progress and no other pass open");
            return;
        }
        if (r().queue == Queue::Transfer)
        {
            log("d3d12: beginComputePass: a transfer list records copies only");
            return;
        }
        r().computeActive_ = true;
        r().computeWrites_.clear();
        r().computeReads_.clear();
        r().pipeline_ = PipelineHandle();
        r().boundPipeline_ = PipelineHandle();
        r().computeRootSet_ = false;
    }

    void bindStorageBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) override
    {
        const D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!buffer || buffer->usage != BufferUsage::Storage || size == 0 ||
                static_cast<std::uint64_t>(offset) + size > buffer->size ||
                slot >= PipelineDesc::kMaxStorageBuffers ||
                offset % caps_.storageBufferOffsetAlignment != 0)
        {
            log("d3d12: bindStorageBuffer: invalid buffer handle, range, alignment or slot");
            return;
        }
        BoundStorage& bound = r().storageBindings_[slot];
        if (bound.handle == handle && bound.offset == offset && bound.size == size) return;
        bound.handle = handle;
        bound.offset = offset;
        bound.size = size;
        r().storageDirty_ = true;
    }

    void bindStorageTexture(std::uint32_t slot, TextureHandle handle, std::uint32_t mip,
            StorageAccess access) override
    {
        const D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (!texture || !(texture->usage & kTextureStorage) || mip >= texture->mipLevels ||
                slot >= ComputePipelineDesc::kMaxStorageTextures)
        {
            log("d3d12: bindStorageTexture: invalid slot or mip, or the texture was not created "
                "with kTextureStorage");
            return;
        }
        if (access != StorageAccess::Write && !uavLoadSupported(uavFormat(texture->plainFormat)))
        {
            log("d3d12: bindStorageTexture: the device cannot read this format from a shader as a "
                "storage texture, only write it");
            return;
        }
        BoundImage& bound = r().imageBindings_[slot];
        bound.texture = handle;
        bound.mip = mip;
        bound.access = access;
        r().imageDirty_ = true;
    }

    void dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) override
    {
        if (!r().computeActive_)
        {
            log("d3d12: dispatch: no active compute pass or no compute pipeline bound in this "
                "pass");
            return;
        }
        ID3D12GraphicsCommandList* list = commands();
        const D3D12Pipeline* pipeline = prepareDispatch(list);
        if (!pipeline) return;
        trackDispatch(list, *pipeline, nullptr);
        list->Dispatch(x, y, z);
    }

    void dispatchIndirect(BufferHandle handle, std::uint32_t offset) override
    {
        D3D12Buffer* arguments = buffers_.get(handleCast<BufferSlot>(handle));
        if (!r().computeActive_ || !arguments ||
                (arguments->usage != BufferUsage::Indirect &&
                        arguments->usage != BufferUsage::Storage) ||
                offset % 4 != 0 ||
                static_cast<std::uint64_t>(offset) + sizeof(DispatchIndirectCommand) >
                        arguments->size)
        {
            log("d3d12: dispatchIndirect: invalid buffer or offset, or no active compute pass");
            return;
        }
        const D3D12Pipeline* bound = pipelines_.get(handleCast<PipelineSlot>(r().pipeline_));
        if (bound && bound->compute && boundAsStorage(bound, arguments))
        {
            log("d3d12: dispatchIndirect: the argument buffer is also bound as a storage buffer "
                "of the pipeline");
            return;
        }
        ID3D12GraphicsCommandList* list = commands();
        const D3D12Pipeline* pipeline = prepareDispatch(list);
        if (!pipeline) return;
        trackDispatch(list, *pipeline, arguments);
        transitionBuffer(list, arguments, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        list->ExecuteIndirect(dispatchSignature_.get(), 1, arguments->resource.get(), offset,
                nullptr, 0);
    }

    void endComputePass() override
    {
        if (!r().computeActive_) return;
        if (!r().computeWrites_.empty()) uavBarrier(commands());
        r().computeWrites_.clear();
        r().computeReads_.clear();
        r().computeActive_ = false;
        r().pipeline_ = PipelineHandle();
        r().boundPipeline_ = PipelineHandle();
        r().pushDirty_ = true;
        r().baseDirty_ = true;
        r().uniformDirty_ = true;
        r().textureDirty_ = true;
        r().storageDirty_ = true;
    }

    void endFrame() override
    {
        if (!frameOpen_) return;
        releaseList();
        if (main_.computeActive_) endComputePass();
        main_.passActive_ = false;
        ID3D12GraphicsCommandList* list = cmd(main_);
        if (list && windowReady_)
            transition(list, window_.color[windowIndex_].get(), &window_.colorState[windowIndex_],
                    D3D12_RESOURCE_STATE_COMMON);
        if (list) recordQueryResolves(list);
        if (listsOpen_) settleRecording(main_);
        submitSegments();
        stampPending();
        resetTouchedBuffers();
        frameOpen_ = false;
    }

    void present() override
    {
        if (frameOpen_) endFrame();
        if (!framePending_) return;
        framePending_ = false;
#ifdef _WIN32
        presentWindow();
#endif
        frameIndex_ = (frameIndex_ + 1) % kFrames;
    }

#ifdef _WIN32
    void setVSync(bool enabled, bool mailbox) override
    {
        vsync_ = enabled;
        mailbox_ = mailbox;
    }
#endif

    bool readPixels(const RenderTarget& source, const Rect& rect, void* rgba) override
    {
        if (onList("d3d12: readPixels: not on a command list, only on the frame list"))
            return false;
        if (!rgba)
        {
            log("d3d12: readPixels: no destination");
            return false;
        }
        ComPtr<ID3D12Resource> readback;
        std::uint32_t rowPitch = 0;
        beginOperation();
        const bool recorded = recordRead(source, rect, &readback, &rowPitch);
        const bool immediate = r().operationImmediate_;
        endOperation();
        if (!recorded) return false;
        if (!immediate && !flushFrame()) return false;

        void* mapped = nullptr;
        D3D12_RANGE range = { 0, static_cast<SIZE_T>(rowPitch) * rect.height };
        if (FAILED(readback->Map(0, &range, &mapped))) return false;
        for (std::uint32_t y = 0; y < rect.height; ++y)
            memcpy(static_cast<unsigned char*>(rgba) + static_cast<std::size_t>(y) * rect.width * 4,
                    static_cast<const unsigned char*>(mapped) +
                            static_cast<std::size_t>(y) * rowPitch,
                    static_cast<std::size_t>(rect.width) * 4);
        D3D12_RANGE none = { 0, 0 };
        readback->Unmap(0, &none);
        return true;
    }

private:
    using BufferSlot = ct::Handle32<D3D12Buffer>;
    using ShaderSlot = ct::Handle32<D3D12Shader>;
    using PipelineSlot = ct::Handle32<D3D12Pipeline>;
    using TextureSlot = ct::Handle32<D3D12Texture>;
    using SamplerSlot = ct::Handle32<D3D12Sampler>;
    using ReadbackSlot = ct::Handle32<D3D12Readback>;
    using QuerySlot = ct::Handle32<D3D12Query>;

    struct Window
    {
        ComPtr<ID3D12Resource> color[kFrames];
        D3D12_RESOURCE_STATES colorState[kFrames] = { D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_COMMON };
        ComPtr<ID3D12Resource> depth;
        D3D12_RESOURCE_STATES depthState = D3D12_RESOURCE_STATE_COMMON;
        ComPtr<ID3D12DescriptorHeap> rtvHeap;
        ComPtr<ID3D12DescriptorHeap> dsvHeap;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = {};
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = {};
        std::uint32_t width = 0;
        std::uint32_t height = 0;
#ifdef _WIN32
        ComPtr<IDXGISwapChain3> swapChain;
#endif
    };

    static std::uint32_t mipSize(std::uint32_t size, std::uint32_t mip)
    {
        const std::uint32_t reduced = size >> mip;
        return reduced > 0 ? reduced : 1;
    }

    static std::uint32_t fullMipCount(std::uint32_t size)
    {
        std::uint32_t levels = 1;
        while (size > 1)
        {
            size >>= 1;
            ++levels;
        }
        return levels;
    }

    static bool isCube(TextureType type)
    {
        return type == TextureType::TextureCube || type == TextureType::TextureCubeArray;
    }

    static std::uint32_t imageLayers(const D3D12Texture& texture)
    {
        if (texture.type == TextureType::TextureCube) return 6;
        if (texture.type == TextureType::TextureCubeArray) return texture.depth * 6;
        if (texture.type == TextureType::Texture2DArray) return texture.depth;
        return 1;
    }

    static std::uint32_t layerCount(const D3D12Texture& texture, std::uint32_t mip)
    {
        if (texture.type == TextureType::Texture3D) return mipSize(texture.depth, mip);
        return imageLayers(texture);
    }

    static UINT subresourceIndex(const D3D12Image& image, std::uint32_t mip, std::uint32_t layer,
            std::uint32_t plane)
    {
        return mip + layer * image.mipLevels + plane * image.mipLevels * image.arraySize;
    }

    static std::uint64_t formatBit(TextureFormat format)
    {
        return 1ull << static_cast<std::uint32_t>(format);
    }

    void uavBarrier(ID3D12GraphicsCommandList* list)
    {
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = nullptr;
        list->ResourceBarrier(1, &barrier);
    }

    bool validCount(BufferHandle handle, std::uint32_t offset)
    {
        const D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(handle));
        if (!caps_.indirectCount || !buffer ||
                (buffer->usage != BufferUsage::Indirect && buffer->usage != BufferUsage::Storage) ||
                offset % 4 != 0 || static_cast<std::uint64_t>(offset) + 4 > buffer->size)
        {
            log("d3d12: drawIndirectCount: not supported, or invalid count buffer or offset");
            return false;
        }
        return true;
    }

    bool createCommandSignature(D3D12_INDIRECT_ARGUMENT_TYPE type, UINT stride,
            ComPtr<ID3D12CommandSignature>* out)
    {
        D3D12_INDIRECT_ARGUMENT_DESC argument = {};
        argument.Type = type;
        D3D12_COMMAND_SIGNATURE_DESC desc = {};
        desc.ByteStride = stride;
        desc.NumArgumentDescs = 1;
        desc.pArgumentDescs = &argument;
        const HRESULT result = device_->CreateCommandSignature(&desc, nullptr,
                IID_ID3D12CommandSignature, out->put());
        if (FAILED(result))
        {
            logResult("CreateCommandSignature", result);
            return false;
        }
        return true;
    }

    bool createCommandSignatures()
    {
        return createCommandSignature(D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH,
                sizeof(D3D12_DISPATCH_ARGUMENTS), &dispatchSignature_);
    }

    ID3D12CommandSignature* drawSignature(bool indexed, std::uint32_t stride)
    {
        SharedLock guard(createMutex_, listsOpen_);
        for (std::size_t i = 0; i < drawSignatures_.size(); ++i)
            if (drawSignatures_[i].indexed == indexed && drawSignatures_[i].stride == stride)
                return drawSignatures_[i].signature.get();
        DrawSignature entry;
        entry.indexed = indexed;
        entry.stride = stride;
        if (!createCommandSignature(indexed ? D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED
                                            : D3D12_INDIRECT_ARGUMENT_TYPE_DRAW,
                    stride, &entry.signature))
            return nullptr;
        drawSignatures_.push_back(entry);
        return drawSignatures_.back().signature.get();
    }

    bool boundAsStorage(const D3D12Pipeline* pipeline, const D3D12Buffer* buffer)
    {
        for (std::uint32_t i = 0; i < pipeline->storageCount; ++i)
        {
            const BoundStorage& binding = r().storageBindings_[pipeline->storageSlots[i]];
            if (buffers_.get(handleCast<BufferSlot>(binding.handle)) == buffer) return true;
        }
        return false;
    }

    void indirectDraw(bool indexed, BufferHandle handle, std::uint32_t offset,
            std::uint32_t drawCount, std::uint32_t stride, bool counted, BufferHandle count,
            std::uint32_t countOffset)
    {
        const std::uint32_t commandSize =
                indexed ? sizeof(DrawIndexedIndirectCommand) : sizeof(DrawIndirectCommand);
        D3D12Buffer* arguments = buffers_.get(handleCast<BufferSlot>(handle));
        const bool usable = arguments && (arguments->usage == BufferUsage::Indirect ||
                                                 arguments->usage == BufferUsage::Storage);
        if (!caps_.indirectDraw || !validIndirect(usable, usable ? arguments->size : 0, offset,
                                           drawCount, stride, commandSize))
        {
            log("d3d12: drawIndirect: indirect draws not supported, or invalid buffer, offset, "
                "count or stride");
            return;
        }
        if (indexed)
        {
            const D3D12Buffer* indices = buffers_.get(handleCast<BufferSlot>(r().indexBuffer_));
            if (!indices || indices->usage != BufferUsage::Index)
            {
                log("d3d12: drawIndexedIndirect: no valid index buffer bound");
                return;
            }
        }
        D3D12Buffer* countBuffer = counted ? buffers_.get(handleCast<BufferSlot>(count)) : nullptr;
        const D3D12Pipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(r().pipeline_));
        if (pipeline && !pipeline->compute)
        {
            if (pipeline->vertexBase && !shaderModel68_)
            {
                log("d3d12: drawIndirect: the vertex shader reads gl_VertexIndex or "
                    "gl_InstanceIndex, whose base values reach it from an indirect draw only "
                    "with shader model 6.8, and this device has less");
                return;
            }
            if (boundAsStorage(pipeline, arguments) ||
                    (countBuffer && boundAsStorage(pipeline, countBuffer)))
            {
                log("d3d12: drawIndirect: the argument or count buffer is also bound as a storage "
                    "buffer of the pipeline");
                return;
            }
        }
        if (!prepareDraw(indexed, 0, 1, 0, 0)) return;
        ID3D12CommandSignature* signature = drawSignature(indexed, stride ? stride : commandSize);
        if (!signature) return;

        ID3D12GraphicsCommandList* list = commands();
        transitionBuffer(list, arguments, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        ID3D12Resource* counts = nullptr;
        if (countBuffer)
        {
            transitionBuffer(list, countBuffer, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
            counts = countBuffer->resource.get();
        }
        list->ExecuteIndirect(signature, drawCount, arguments->resource.get(), offset, counts,
                countOffset);
    }

    static bool listed(const ct::Vector<ComputeAccess>& list, const ComputeAccess& access)
    {
        for (std::size_t i = 0; i < list.size(); ++i)
            if (list[i] == access) return true;
        return false;
    }

    void trackDispatch(ID3D12GraphicsCommandList* list, const D3D12Pipeline& pipeline,
            const D3D12Buffer* arguments)
    {
        const std::uint32_t kMaxAccesses =
                PipelineDesc::kMaxStorageBuffers + kStorageTextureSlots + 1;
        ComputeAccess accesses[kMaxAccesses];
        bool writes[kMaxAccesses];
        std::uint32_t count = 0;
        for (std::uint32_t i = 0; i < pipeline.storageCount; ++i)
        {
            const std::uint32_t slot = pipeline.storageSlots[i];
            const D3D12Buffer* buffer =
                    buffers_.get(handleCast<BufferSlot>(r().storageBindings_[slot].handle));
            if (!buffer) continue;
            accesses[count].object = reinterpret_cast<std::uintptr_t>(buffer->resource.get());
            accesses[count].mip = ~0u;
            writes[count++] = !(pipeline.storageReadOnly & (1u << slot));
        }
        for (std::uint32_t i = 0; i < pipeline.imageCount; ++i)
        {
            const BoundImage& binding = r().imageBindings_[pipeline.imageSlots[i]];
            const D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(binding.texture));
            if (!texture) continue;
            accesses[count].object =
                    reinterpret_cast<std::uintptr_t>(images_.get(texture->image)->resource.get());
            accesses[count].mip = binding.mip;
            writes[count++] = binding.access != StorageAccess::Read;
        }
        if (arguments)
        {
            accesses[count].object = reinterpret_cast<std::uintptr_t>(arguments->resource.get());
            accesses[count].mip = ~0u;
            writes[count++] = false;
        }
        bool hazard = false;
        for (std::uint32_t i = 0; i < count && !hazard; ++i)
            hazard = listed(r().computeWrites_, accesses[i]) ||
                     (writes[i] && listed(r().computeReads_, accesses[i]));
        if (hazard)
        {
            uavBarrier(list);
            r().computeWrites_.clear();
            r().computeReads_.clear();
        }
        for (std::uint32_t i = 0; i < count; ++i)
        {
            ct::Vector<ComputeAccess>& accessList =
                    writes[i] ? r().computeWrites_ : r().computeReads_;
            if (!listed(accessList, accesses[i])) accessList.push_back(accesses[i]);
        }
    }

    const D3D12Pipeline* prepareDispatch(ID3D12GraphicsCommandList* list)
    {
        const D3D12Pipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(r().pipeline_));
        if (!r().computeActive_ || !pipeline || !pipeline->compute)
        {
            log("d3d12: dispatch: no active compute pass or no compute pipeline bound in this "
                "pass");
            return nullptr;
        }
        if (!r().computeRootSet_)
        {
            list->SetComputeRootSignature(rootSignature_.get());
            bindNullUavTables(list, frames_[frameIndex_].viewHeap.get(), true);
            r().computeRootSet_ = true;
            r().pushDirty_ = true;
            r().uniformDirty_ = true;
            r().textureDirty_ = true;
            r().storageDirty_ = true;
            r().imageDirty_ = true;
            r().boundPipeline_ = PipelineHandle();
        }
        if (r().boundPipeline_ != r().pipeline_)
        {
            list->SetPipelineState(pipeline->state.get());
            r().boundPipeline_ = r().pipeline_;
        }
        if (r().pushDirty_)
        {
            list->SetComputeRoot32BitConstants(kRootPush, kPushDwords, r().push_, 0);
            r().pushDirty_ = false;
        }
        if (r().uniformDirty_ && !flushUniforms(list, true)) return nullptr;
        if (pipeline->textureCount > 0 && !flushTextures(list, pipeline, true)) return nullptr;
        if (pipeline->storageCount > 0 && !flushStorage(list, pipeline, true)) return nullptr;
        if (pipeline->imageCount > 0 && !flushImages(list, pipeline)) return nullptr;
        return pipeline;
    }

    bool flushStorage(ID3D12GraphicsCommandList* list, const D3D12Pipeline* pipeline, bool compute)
    {
        D3D12Buffer* buffers[PipelineDesc::kMaxStorageBuffers] = {};
        for (std::uint32_t i = 0; i < pipeline->storageCount; ++i)
        {
            const std::uint32_t slot = pipeline->storageSlots[i];
            buffers[i] = buffers_.get(handleCast<BufferSlot>(r().storageBindings_[slot].handle));
            if (!buffers[i])
            {
                log("d3d12: draw: a storage buffer the pipeline needs is not bound");
                return false;
            }
            transitionBuffer(list, buffers[i], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        if (!r().storageDirty_ && r().storageTablePipeline_ == r().pipeline_) return true;

        D3D12_CPU_DESCRIPTOR_HANDLE cpu;
        D3D12_GPU_DESCRIPTOR_HANDLE gpu;
        if (!allocateFrameViews(kStorageBufferSlots, &cpu, &gpu)) return false;
        device_->CopyDescriptorsSimple(kStorageBufferSlots, cpu, nullUav_,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for (std::uint32_t i = 0; i < pipeline->storageCount; ++i)
        {
            const std::uint32_t slot = pipeline->storageSlots[i];
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
            uav.Format = DXGI_FORMAT_R32_TYPELESS;
            uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            uav.Buffer.FirstElement = r().storageBindings_[slot].offset / 4;
            uav.Buffer.NumElements = (r().storageBindings_[slot].size + 3) / 4;
            uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            D3D12_CPU_DESCRIPTOR_HANDLE target = cpu;
            target.ptr += static_cast<SIZE_T>(slot) * viewSize_;
            device_->CreateUnorderedAccessView(buffers[i]->resource.get(), nullptr, &uav, target);
        }
        if (compute) list->SetComputeRootDescriptorTable(kRootUavBuffers, gpu);
        else
            list->SetGraphicsRootDescriptorTable(kRootUavBuffers, gpu);
        r().storageDirty_ = false;
        r().storageTablePipeline_ = r().pipeline_;
        return true;
    }

    bool flushImages(ID3D12GraphicsCommandList* list, const D3D12Pipeline* pipeline)
    {
        D3D12Texture* textures[kStorageTextureSlots] = {};
        for (std::uint32_t i = 0; i < pipeline->imageCount; ++i)
        {
            const BoundImage& binding = r().imageBindings_[pipeline->imageSlots[i]];
            D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(binding.texture));
            if (!texture || !(texture->usage & kTextureStorage) ||
                    binding.mip >= texture->mipLevels)
            {
                log("d3d12: dispatch: a storage texture the pipeline needs is not bound");
                return false;
            }
            textures[i] = texture;
            D3D12Image* image = images_.get(texture->image);
            transitionRange(list, image, binding.mip, 1, 0, image->arraySize,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        if (!r().imageDirty_ && r().imageTablePipeline_ == r().pipeline_) return true;

        D3D12_CPU_DESCRIPTOR_HANDLE cpu;
        D3D12_GPU_DESCRIPTOR_HANDLE gpu;
        if (!allocateFrameViews(kStorageTextureSlots, &cpu, &gpu)) return false;
        D3D12_CPU_DESCRIPTOR_HANDLE nullTextures = nullUav_;
        nullTextures.ptr += static_cast<SIZE_T>(kStorageBufferSlots) * viewSize_;
        device_->CopyDescriptorsSimple(kStorageTextureSlots, cpu, nullTextures,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for (std::uint32_t i = 0; i < pipeline->imageCount; ++i)
        {
            const std::uint32_t slot = pipeline->imageSlots[i];
            const std::uint32_t mip = r().imageBindings_[slot].mip;
            const D3D12Texture* texture = textures[i];
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
            uav.Format = uavFormat(texture->plainFormat);
            if (texture->type == TextureType::Texture2D)
            {
                uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                uav.Texture2D.MipSlice = mip;
            }
            else if (texture->type == TextureType::Texture3D)
            {
                uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
                uav.Texture3D.MipSlice = mip;
                uav.Texture3D.WSize = mipSize(texture->depth, mip);
            }
            else
            {
                uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
                uav.Texture2DArray.MipSlice = mip;
                uav.Texture2DArray.ArraySize = imageLayers(*texture);
            }
            D3D12_CPU_DESCRIPTOR_HANDLE target = cpu;
            target.ptr += static_cast<SIZE_T>(slot) * viewSize_;
            device_->CreateUnorderedAccessView(images_.get(texture->image)->resource.get(), nullptr,
                    &uav, target);
        }
        list->SetComputeRootDescriptorTable(kRootUavTextures, gpu);
        r().imageDirty_ = false;
        r().imageTablePipeline_ = r().pipeline_;
        return true;
    }

    void recordQueryResolves(ID3D12GraphicsCommandList* list)
    {
        for (std::size_t i = 0; i < queryResolves_.size(); ++i)
        {
            const D3D12Query* query = queries_.get(queryResolves_[i].query);
            if (!query) continue;
            const bool time = query->type == QueryType::Time;
            const std::uint32_t index = query->slots[queryResolves_[i].slot];
            list->ResolveQueryData(time ? timeHeap_.get() : occlusionHeap_.get(),
                    time ? D3D12_QUERY_TYPE_TIMESTAMP : occlusionType(query->type), index,
                    time ? 2 : 1, time ? timeData_.get() : occlusionData_.get(), index * 8ull);
        }
    }

    bool validSamples(const TextureDesc& desc) const
    {
        if (desc.samples == 1) return true;
        return (desc.samples == 2 || desc.samples == 4 || desc.samples == 8) &&
               desc.samples <= caps_.maxSamples && desc.type == TextureType::Texture2D &&
               desc.mipLevels == 1 && (desc.usage & kTextureRenderTarget) &&
               !(desc.usage & kTextureStorage) &&
               !desc.data;
    }

    bool uavStoreSupported(DXGI_FORMAT format) const
    {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support = {};
        support.Format = format;
        if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support,
                    sizeof(support))))
            return false;
        return (support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE) != 0;
    }

    bool uavLoadSupported(DXGI_FORMAT format) const
    {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support = {};
        support.Format = format;
        if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support,
                    sizeof(support))))
            return false;
        return (support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD) != 0;
    }

    bool anyStorageFormat(std::uint64_t formats) const
    {
        for (std::uint32_t f = 0; f < 64; ++f)
        {
            const TextureFormat format = static_cast<TextureFormat>(f);
            if ((formats & (1ull << f)) && isStorageFormat(format, false) &&
                    uavStoreSupported(uavFormat(toDxgi(format))))
                return true;
        }
        return false;
    }

    std::uint32_t usageFor(std::uint32_t requested, TextureFormat format) const
    {
        std::uint32_t usage = requested;
        if (!isStorageFormat(format, false)) usage &= ~kTextureStorage;
        if (isCompressedFormat(format)) usage &= ~kTextureRenderTarget;
        return usage;
    }

    bool supportedFormat(const TextureDesc& desc) const
    {
        const FormatFamily family = formatFamily(desc.format);
        if (family == FormatFamily::Plain) return toDxgi(desc.format) != DXGI_FORMAT_UNKNOWN;
        if ((desc.usage & kTextureRenderTarget) || desc.type == TextureType::Texture3D)
            return false;
        if (family == FormatFamily::BC) return caps_.textureBC;
        if (family == FormatFamily::ETC2) return caps_.textureETC2;
        return caps_.textureASTC;
    }

    bool buildTexture(const TextureDesc& desc, D3D12Texture* texture)
    {
        const std::uint32_t largest = desc.width > desc.height ? desc.width : desc.height;
        if (desc.format == TextureFormat::None || desc.width == 0 || desc.height == 0 ||
                desc.depth == 0 || !textureFits(desc, caps_) ||
                (isCube(desc.type) && desc.width != desc.height) ||
                (desc.type == TextureType::TextureCubeArray && !caps_.cubeArrays))
        {
            log("d3d12: createTexture: invalid format or size, or cube map arrays are not "
                "supported");
            return false;
        }
        if (!supportedFormat(desc))
        {
            log("d3d12: createTexture: format not supported, or a compressed format used as a "
                "render target or as a 3D texture");
            return false;
        }
        if (!validSamples(desc))
        {
            log("d3d12: createTexture: a multisampled texture must be a 2D render target, "
                "with one mip, no storage use, no data and a supported sample count");
            return false;
        }
        if (!validTransient(desc))
        {
            log("d3d12: createTexture: a transient texture is a render target only, with one mip "
                "and no data");
            return false;
        }
        if (!viewFormatMask(desc, &texture->viewFormats) ||
                (desc.viewFormatCount && (desc.usage & kTextureTransient)))
        {
            log("d3d12: createTexture: too many view formats, or one that cannot view this "
                "format");
            return false;
        }
        const DXGI_FORMAT plain = toDxgi(desc.format);
        for (std::uint32_t i = 0; i < desc.viewFormatCount; ++i)
        {
            if (toTypeless(toDxgi(desc.viewFormats[i])) != toTypeless(plain))
            {
                log("d3d12: createTexture: a view format of another format family cannot be used "
                    "on this device");
                return false;
            }
        }
        if (desc.alias.valid())
        {
            const D3D12Texture* source = textures_.get(handleCast<TextureSlot>(desc.alias));
            const D3D12Image* sourceImage = source ? images_.get(source->image) : nullptr;
            if (!source || !validAlias(desc, source->requestedUsage) || sourceImage->owners != 1)
            {
                log("d3d12: createTexture: alias must be a render target or storage texture "
                    "without views, and the texture a render target or storage texture without "
                    "data, mipmap generation or view formats");
                return false;
            }
        }

        const bool depth = isDepthFormat(desc.format);
        const bool volume = desc.type == TextureType::Texture3D;
        const bool target = (desc.usage & kTextureRenderTarget) != 0;
        texture->type = desc.type;
        texture->width = desc.width;
        texture->height = desc.height;
        texture->depth =
                desc.type == TextureType::Texture2D || desc.type == TextureType::TextureCube
                        ? 1
                        : desc.depth;
        texture->format = desc.format;
        texture->usage = usageFor(desc.usage, desc.format);
        texture->requestedUsage = desc.usage;
        texture->samples = desc.samples;
        const std::uint32_t deepest = volume ? texture->depth : 1;
        const std::uint32_t fullChain = fullMipCount(largest > deepest ? largest : deepest);
        texture->mipLevels = desc.mipLevels == 0 ? fullChain : desc.mipLevels;
        if (texture->mipLevels > fullChain) texture->mipLevels = fullChain;
        const std::uint32_t layers = imageLayers(*texture);

        bool storage = false;
        if (desc.usage & kTextureStorage)
        {
            if (!caps_.compute || desc.samples != 1 || !anyStorageFormat(texture->viewFormats))
            {
                log("d3d12: createTexture: this format cannot be used as a storage texture");
                return false;
            }
            storage = true;
        }
        const bool mips = texture->mipLevels > 1 && canGenerateMipmaps(desc.format, true) &&
                          desc.samples == 1 && !(desc.usage & kTextureTransient) &&
                          uavStoreSupported(uavFormat(plain));

        DXGI_FORMAT resourceFormat = plain;
        if (depth || desc.viewFormatCount > 0 || desc.format == TextureFormat::RGBA8Srgb)
            resourceFormat = toTypeless(plain);
        texture->plainFormat = plain;
        texture->srvFormat = depth ? depthShaderFormat(desc.format) : plain;

        if (desc.samples > 1)
        {
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels = {};
            levels.Format = plain;
            levels.SampleCount = desc.samples;
            if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS,
                        &levels, sizeof(levels))) ||
                    levels.NumQualityLevels == 0)
            {
                log("d3d12: createTexture: sample count not supported for this format");
                return false;
            }
        }

        D3D12_RESOURCE_DESC resource = {};
        resource.Dimension =
                volume ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        resource.Width = desc.width;
        resource.Height = desc.height;
        resource.DepthOrArraySize = static_cast<UINT16>(volume ? texture->depth : layers);
        resource.MipLevels = static_cast<UINT16>(texture->mipLevels);
        resource.Format = resourceFormat;
        resource.SampleDesc.Count = desc.samples;
        resource.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        if (target)
            resource.Flags |= depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL
                                    : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        if ((storage || mips) && !depth)
            resource.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        D3D12_CLEAR_VALUE clear = {};
        clear.Format = plain;
        clear.Color[3] = 1.0f;
        clear.DepthStencil.Depth = 1.0f;
        const bool useClear = target && !isUIntFormat(desc.format);
        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = 1;
        heap.VisibleNodeMask = 1;
        D3D12Image image;
        const HRESULT result = device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                &resource, D3D12_RESOURCE_STATE_COMMON, useClear ? &clear : nullptr,
                IID_ID3D12Resource, image.resource.put());
        if (FAILED(result))
        {
            logResult("createTexture: CreateCommittedResource", result);
            return false;
        }
        image.bytes = device_->GetResourceAllocationInfo(0, 1, &resource).SizeInBytes;
        memoryOwn_ += image.bytes;
        image.mipLevels = texture->mipLevels;
        image.arraySize = volume ? 1 : layers;
        image.planes = desc.format == TextureFormat::Depth24Stencil8 ? 2 : 1;
        image.states.resize(
                static_cast<std::size_t>(image.mipLevels) * image.arraySize * image.planes);
        for (std::size_t i = 0; i < image.states.size(); ++i)
            image.states[i] = D3D12_RESOURCE_STATE_COMMON;
        texture->image = images_.insert(image);
        images_.get(texture->image)->self = texture->image;

        texture->srv = srvAllocator_.allocate();
        createSrv(*texture, images_.get(texture->image)->resource.get(), 0, texture->mipLevels,
                texture->srv);
        return true;
    }

    void createSrv(const D3D12Texture& texture, ID3D12Resource* resource, std::uint32_t firstMip,
            std::uint32_t mips, D3D12_CPU_DESCRIPTOR_HANDLE handle)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Format = texture.srvFormat;
        const std::uint32_t layers = imageLayers(texture);
        switch (texture.type)
        {
            case TextureType::Texture2D:
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Texture2D.MostDetailedMip = firstMip;
                srv.Texture2D.MipLevels = mips;
                break;
            case TextureType::Texture2DArray:
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                srv.Texture2DArray.MostDetailedMip = firstMip;
                srv.Texture2DArray.MipLevels = mips;
                srv.Texture2DArray.ArraySize = layers;
                break;
            case TextureType::TextureCube:
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                srv.TextureCube.MostDetailedMip = firstMip;
                srv.TextureCube.MipLevels = mips;
                break;
            case TextureType::TextureCubeArray:
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
                srv.TextureCubeArray.MostDetailedMip = firstMip;
                srv.TextureCubeArray.MipLevels = mips;
                srv.TextureCubeArray.NumCubes = texture.depth;
                break;
            case TextureType::Texture3D:
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                srv.Texture3D.MostDetailedMip = firstMip;
                srv.Texture3D.MipLevels = mips;
                break;
        }
        if (texture.samples > 1)
        {
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
        }
        device_->CreateShaderResourceView(resource, &srv, handle);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE mipSrv(D3D12Texture* texture, std::uint32_t mip)
    {
        SharedLock guard(createMutex_, listsOpen_);
        if (!texture->mipSrv[mip].ptr)
        {
            texture->mipSrv[mip] = srvAllocator_.allocate();
            createSrv(*texture, images_.get(texture->image)->resource.get(), mip, 1,
                    texture->mipSrv[mip]);
        }
        return texture->mipSrv[mip];
    }

    D3D12_CPU_DESCRIPTOR_HANDLE targetView(D3D12Texture* texture, std::uint32_t mip,
            std::uint32_t layer, bool depth)
    {
        SharedLock guard(createMutex_, listsOpen_);
        for (std::size_t i = 0; i < texture->targetViews.size(); ++i)
            if (texture->targetViews[i].mip == mip && texture->targetViews[i].layer == layer)
                return texture->targetViews[i].handle;
        TargetView view;
        view.mip = mip;
        view.layer = layer;
        ID3D12Resource* resource = images_.get(texture->image)->resource.get();
        const bool array =
                imageLayers(*texture) > 1 || texture->type == TextureType::Texture2DArray;
        if (depth)
        {
            view.handle = dsvAllocator_.allocate();
            D3D12_DEPTH_STENCIL_VIEW_DESC dsv = {};
            dsv.Format = texture->plainFormat;
            if (texture->samples > 1) dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
            else if (array)
            {
                dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                dsv.Texture2DArray.MipSlice = mip;
                dsv.Texture2DArray.FirstArraySlice = layer;
                dsv.Texture2DArray.ArraySize = 1;
            }
            else
            {
                dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
                dsv.Texture2D.MipSlice = mip;
            }
            device_->CreateDepthStencilView(resource, &dsv, view.handle);
        }
        else
        {
            view.handle = rtvAllocator_.allocate();
            D3D12_RENDER_TARGET_VIEW_DESC rtv = {};
            rtv.Format = texture->plainFormat;
            if (texture->type == TextureType::Texture3D)
            {
                rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
                rtv.Texture3D.MipSlice = mip;
                rtv.Texture3D.FirstWSlice = layer;
                rtv.Texture3D.WSize = 1;
            }
            else if (texture->samples > 1)
                rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
            else if (array)
            {
                rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
                rtv.Texture2DArray.MipSlice = mip;
                rtv.Texture2DArray.FirstArraySlice = layer;
                rtv.Texture2DArray.ArraySize = 1;
            }
            else
            {
                rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                rtv.Texture2D.MipSlice = mip;
            }
            device_->CreateRenderTargetView(resource, &rtv, view.handle);
        }
        texture->targetViews.push_back(view);
        return view.handle;
    }

    void releaseTextureViews(D3D12Texture* texture)
    {
        srvAllocator_.release(texture->srv);
        for (std::uint32_t i = 0; i < kMaxMipViews; ++i) srvAllocator_.release(texture->mipSrv[i]);
        const bool depth = isDepthFormat(texture->format);
        for (std::size_t i = 0; i < texture->targetViews.size(); ++i)
        {
            if (depth) dsvAllocator_.release(texture->targetViews[i].handle);
            else
                rtvAllocator_.release(texture->targetViews[i].handle);
        }
        texture->targetViews.clear();
    }

    void transitionRange(ID3D12GraphicsCommandList* list, D3D12Image* image, std::uint32_t firstMip,
            std::uint32_t mips, std::uint32_t firstLayer, std::uint32_t layers,
            D3D12_RESOURCE_STATES next)
    {
        Recording& rec = r();
        next = fitState(rec, next);
        const bool promote =
                listsOpen_ && promotable(next, false) &&
                !(image->resource->GetDesc().Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        rec.barriers_.clear();
        for (std::uint32_t plane = 0; plane < image->planes; ++plane)
        {
            for (std::uint32_t layer = firstLayer; layer < firstLayer + layers; ++layer)
            {
                for (std::uint32_t mip = firstMip; mip < firstMip + mips; ++mip)
                {
                    const UINT index = subresourceIndex(*image, mip, layer, plane);
                    const StateRef ref = imageState(rec, image, index);
                    if (*ref.state == next) continue;
                    if (promote && *ref.state == D3D12_RESOURCE_STATE_COMMON)
                    {
                        *ref.state = next;
                        *ref.promoted = true;
                        continue;
                    }
                    D3D12_RESOURCE_BARRIER barrier = {};
                    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    barrier.Transition.pResource = image->resource.get();
                    barrier.Transition.StateBefore = *ref.state;
                    barrier.Transition.StateAfter = next;
                    barrier.Transition.Subresource = index;
                    rec.barriers_.push_back(barrier);
                    *ref.state = next;
                    if (ref.promoted) *ref.promoted = false;
                }
            }
        }
        if (!rec.barriers_.empty())
            list->ResourceBarrier(static_cast<UINT>(rec.barriers_.size()), rec.barriers_.data());
    }

    void beginOperation()
    {
        if (r().operationDepth_++ == 0)
        {
            r().operationImmediate_ = !frameOpen_;
            if (r().operationImmediate_)
            {
                immediateAllocator_->Reset();
                immediateList_->Reset(immediateAllocator_.get(), nullptr);
                immediateUsed_ = kNullUavViews;
            }
        }
    }

    ID3D12GraphicsCommandList* operationList()
    {
        return r().operationImmediate_ ? immediateList_.get() : commands();
    }

    void endOperation()
    {
        if (--r().operationDepth_ > 0) return;
        if (r().operationImmediate_)
        {
            immediateList_->Close();
            ID3D12CommandList* lists[] = { immediateList_.get() };
            queue_->ExecuteCommandLists(1, lists);
            waitIdle();
            resetTouchedBuffers();
            r().operationStaging_.clear();
        }
        else
        {
            for (std::size_t i = 0; i < r().operationStaging_.size(); ++i)
                retire(r().operationStaging_[i]);
            r().operationStaging_.clear();
        }
    }

    bool allocateStaging(std::uint64_t size, std::uint64_t alignment, ID3D12Resource** resource,
            unsigned char** mapped, std::uint64_t* offset)
    {
        if (!r().operationImmediate_)
        {
            Frame& frame = frames_[frameIndex_];
            SharedLock guard(uploadMutex_, listsOpen_);
            const std::uint64_t start = alignUp(frame.uploadUsed, alignment);
            if (start + size <= kUploadRingBytes)
            {
                frame.uploadUsed = start + size;
                *resource = frame.upload.get();
                *mapped = frame.uploadMapped + start;
                *offset = start;
                return true;
            }
        }
        ComPtr<ID3D12Resource> staging;
        if (!createResource(D3D12_HEAP_TYPE_UPLOAD, size, D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_GENERIC_READ, &staging))
        {
            log("d3d12: could not create an upload buffer");
            return false;
        }
        void* data = nullptr;
        D3D12_RANGE none = { 0, 0 };
        if (FAILED(staging->Map(0, &none, &data))) return false;
        *resource = staging.get();
        *mapped = static_cast<unsigned char*>(data);
        *offset = 0;
        r().operationStaging_.push_back(staging);
        return true;
    }

    void uploadRegion(TextureHandle handle, const TextureRegion& region, const void* data)
    {
        D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (!texture) return;
        D3D12Image* image = images_.get(texture->image);
        const bool volume = texture->type == TextureType::Texture3D;
        const FormatBlock block = formatBlock(texture->format);
        const UploadLayout layout = uploadLayout(texture->format, region);
        const std::uint32_t footWidth =
                static_cast<std::uint32_t>(alignUp(region.width, block.width));
        const std::uint32_t footHeight =
                static_cast<std::uint32_t>(alignUp(region.height, block.height));
        const std::uint32_t rowPitch = static_cast<std::uint32_t>(alignUp(
                levelBytes(texture->format, footWidth, 1), D3D12_TEXTURE_DATA_PITCH_ALIGNMENT));
        const std::uint64_t rawSlicePitch = static_cast<std::uint64_t>(rowPitch) * layout.rows;
        const std::uint64_t slicePitch =
                volume ? rawSlicePitch
                       : alignUp(rawSlicePitch, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        const std::uint32_t slices = region.depth;
        const std::uint64_t total = slicePitch * slices;

        ID3D12Resource* staging = nullptr;
        unsigned char* mapped = nullptr;
        std::uint64_t base = 0;
        if (!allocateStaging(total, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, &staging, &mapped,
                    &base))
            return;
        const unsigned char* source = static_cast<const unsigned char*>(data);
        for (std::uint32_t z = 0; z < slices; ++z)
            for (std::uint32_t row = 0; row < layout.rows; ++row)
                memcpy(mapped + z * slicePitch + static_cast<std::uint64_t>(row) * rowPitch,
                        source + z * layout.imagePitch + row * layout.rowPitch, layout.rowBytes);

        ID3D12GraphicsCommandList* list = operationList();
        transitionRange(list, image, region.mip, 1, volume ? 0 : region.layer, volume ? 1 : slices,
                D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_TEXTURE_COPY_LOCATION from = {};
        from.pResource = staging;
        from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint.Footprint.Format = texture->plainFormat;
        from.PlacedFootprint.Footprint.Width = footWidth;
        from.PlacedFootprint.Footprint.Height = footHeight;
        from.PlacedFootprint.Footprint.RowPitch = rowPitch;
        D3D12_TEXTURE_COPY_LOCATION to = {};
        to.pResource = image->resource.get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        if (volume)
        {
            from.PlacedFootprint.Offset = base;
            from.PlacedFootprint.Footprint.Depth = slices;
            to.SubresourceIndex = subresourceIndex(*image, region.mip, 0, 0);
            list->CopyTextureRegion(&to, region.x, region.y, region.layer, &from, nullptr);
        }
        else
        {
            from.PlacedFootprint.Footprint.Depth = 1;
            for (std::uint32_t z = 0; z < slices; ++z)
            {
                from.PlacedFootprint.Offset = base + z * slicePitch;
                to.SubresourceIndex = subresourceIndex(*image, region.mip, region.layer + z, 0);
                list->CopyTextureRegion(&to, region.x, region.y, 0, &from, nullptr);
            }
        }
    }

    bool allocateViews(std::uint32_t count, D3D12_CPU_DESCRIPTOR_HANDLE* cpu,
            D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
    {
        ID3D12DescriptorHeap* heap = nullptr;
        std::uint32_t* used = nullptr;
        std::uint32_t capacity = 0;
        if (r().operationImmediate_ || !frameOpen_)
        {
            heap = immediateHeap_.get();
            used = &immediateUsed_;
            capacity = kImmediateViews;
        }
        else
        {
            Frame& frame = frames_[frameIndex_];
            heap = frame.viewHeap.get();
            used = &frame.viewUsed;
            capacity = kViewDescriptors;
        }
        SharedLock guard(viewMutex_, listsOpen_);
        if (*used + count > capacity)
        {
            log("d3d12: the descriptor heap is full");
            return false;
        }
        *cpu = heap->GetCPUDescriptorHandleForHeapStart();
        *gpu = heap->GetGPUDescriptorHandleForHeapStart();
        cpu->ptr += static_cast<SIZE_T>(*used) * viewSize_;
        gpu->ptr += static_cast<UINT64>(*used) * viewSize_;
        *used += count;
        return true;
    }

    bool allocateFrameViews(std::uint32_t count, D3D12_CPU_DESCRIPTOR_HANDLE* cpu,
            D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
    {
        Frame& frame = frames_[frameIndex_];
        SharedLock guard(viewMutex_, listsOpen_);
        if (frame.viewUsed + count > kViewDescriptors)
        {
            log("d3d12: the descriptor heap of the frame is full");
            return false;
        }
        *cpu = frame.viewHeap->GetCPUDescriptorHandleForHeapStart();
        *gpu = frame.viewHeap->GetGPUDescriptorHandleForHeapStart();
        cpu->ptr += static_cast<SIZE_T>(frame.viewUsed) * viewSize_;
        gpu->ptr += static_cast<UINT64>(frame.viewUsed) * viewSize_;
        frame.viewUsed += count;
        return true;
    }

    bool samplerTable(const std::uint32_t ids[kTextureSlots], D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
    {
        SharedLock guard(samplerMutex_, listsOpen_);
        std::uint32_t chosen = kSamplerTables;
        for (std::uint32_t t = 0; t < samplerTables_.size(); ++t)
        {
            SamplerTable& table = samplerTables_[t];
            if (table.valid && memcmp(table.ids, ids, sizeof(table.ids)) == 0)
            {
                table.used = frameCounter_;
                *gpu = samplerGpu_;
                gpu->ptr += static_cast<UINT64>(table.slot) * kTextureSlots * samplerSize_;
                return true;
            }
        }
        if (samplerTables_.size() < kSamplerTables)
        {
            SamplerTable table;
            table.slot = static_cast<std::uint32_t>(samplerTables_.size());
            samplerTables_.push_back(table);
            chosen = table.slot;
        }
        else
        {
            for (std::uint32_t t = 0; t < kSamplerTables; ++t)
            {
                if (samplerTables_[t].used + kFrames <= frameCounter_)
                {
                    chosen = t;
                    break;
                }
            }
        }
        if (chosen == kSamplerTables)
        {
            log("d3d12: too many different sampler combinations in use");
            return false;
        }
        SamplerTable& table = samplerTables_[chosen];
        memcpy(table.ids, ids, sizeof(table.ids));
        table.valid = true;
        table.used = frameCounter_;
        D3D12_CPU_DESCRIPTOR_HANDLE destination = samplerCpu_;
        destination.ptr += static_cast<SIZE_T>(table.slot) * kTextureSlots * samplerSize_;
        for (std::uint32_t i = 0; i < kTextureSlots; ++i)
        {
            const D3D12_CPU_DESCRIPTOR_HANDLE source =
                    ids[i] == kNoSampler ? nullSampler_ : samplerHandles_[ids[i]];
            device_->CopyDescriptorsSimple(1, destination, source,
                    D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
            destination.ptr += samplerSize_;
        }
        *gpu = samplerGpu_;
        gpu->ptr += static_cast<UINT64>(table.slot) * kTextureSlots * samplerSize_;
        return true;
    }

    bool flushTextures(ID3D12GraphicsCommandList* list, const D3D12Pipeline* pipeline, bool compute)
    {
        D3D12Texture* textures[kTextureSlots] = {};
        std::uint32_t ids[kTextureSlots];
        for (std::uint32_t i = 0; i < kTextureSlots; ++i) ids[i] = kNoSampler;
        for (std::uint32_t i = 0; i < pipeline->textureCount; ++i)
        {
            const std::uint32_t slot = pipeline->textureSlots[i];
            D3D12Texture* texture =
                    textures_.get(handleCast<TextureSlot>(r().boundTextures_[slot].texture));
            const D3D12Sampler* sampler =
                    samplers_.get(handleCast<SamplerSlot>(r().boundTextures_[slot].sampler));
            if (!texture || !sampler)
            {
                log("d3d12: draw: a texture the pipeline needs is not bound");
                return false;
            }
            textures[i] = texture;
            ids[slot] = sampler->id;
            D3D12Image* image = images_.get(texture->image);
            const std::uint32_t mip = r().boundTextures_[slot].mip;
            transitionRange(list, image, mip == kAllMips ? 0 : mip,
                    mip == kAllMips ? texture->mipLevels : 1, 0, image->arraySize,
                    kShaderResourceState);
        }
        if (!r().textureDirty_ && r().texturesPipeline_ == r().pipeline_) return true;

        D3D12_CPU_DESCRIPTOR_HANDLE cpu;
        D3D12_GPU_DESCRIPTOR_HANDLE gpu;
        if (!allocateFrameViews(kTextureSlots, &cpu, &gpu)) return false;
        device_->CopyDescriptorsSimple(kTextureSlots, cpu, nullSrv_,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for (std::uint32_t i = 0; i < pipeline->textureCount; ++i)
        {
            const std::uint32_t slot = pipeline->textureSlots[i];
            const std::uint32_t mip = r().boundTextures_[slot].mip;
            D3D12_CPU_DESCRIPTOR_HANDLE target = cpu;
            target.ptr += static_cast<SIZE_T>(slot) * viewSize_;
            device_->CopyDescriptorsSimple(1, target,
                    mip == kAllMips ? textures[i]->srv : mipSrv(textures[i], mip),
                    D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        D3D12_GPU_DESCRIPTOR_HANDLE samplers = {};
        if (!samplerTable(ids, &samplers)) return false;
        if (compute)
        {
            list->SetComputeRootDescriptorTable(kRootSrvs, gpu);
            list->SetComputeRootDescriptorTable(kRootSamplers, samplers);
        }
        else
        {
            list->SetGraphicsRootDescriptorTable(kRootSrvs, gpu);
            list->SetGraphicsRootDescriptorTable(kRootSamplers, samplers);
        }
        r().textureDirty_ = false;
        r().texturesPipeline_ = r().pipeline_;
        return true;
    }

    bool createMipPipeline(std::uint32_t kind)
    {
        ct::Vector<unsigned char> code;
        ct::String error;
        ct::String source = kMipgenCommon;
        source += kind == 0 ? kMipgen2D : (kind == 1 ? kMipgenCube : kMipgen3D);
        if (!compiler_.compileHlsl(source.c_str(), source.size(), L"cs_6_0", true, &code, &error))
        {
            ct::String message = "d3d12: generateMipmaps: could not compile the shader: ";
            message += error;
            log(message.c_str());
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC state = {};
        state.pRootSignature = rootSignature_.get();
        state.CS.pShaderBytecode = code.data();
        state.CS.BytecodeLength = code.size();
        const HRESULT result = device_->CreateComputePipelineState(&state, IID_ID3D12PipelineState,
                mipPipelines_[kind].put());
        if (FAILED(result))
        {
            logResult("generateMipmaps: CreateComputePipelineState", result);
            return false;
        }
        return true;
    }

    void recordMipmaps(TextureHandle handle)
    {
        const D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(handle));
        if (!texture || texture->mipLevels < 2) return;
        if (r().queue == Queue::Transfer)
        {
            log("d3d12: generateMipmaps: a transfer list records copies only");
            return;
        }
        D3D12Image* image = images_.get(texture->image);
        const DXGI_FORMAT output = uavFormat(texture->plainFormat);
        if (!uavStoreSupported(output) ||
                !(image->resource->GetDesc().Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))
        {
            log("d3d12: generateMipmaps: the device cannot write this format from a shader, or "
                "the texture is a render target without kTextureStorage");
            return;
        }
        const bool volume = texture->type == TextureType::Texture3D;
        const bool cube = isCube(texture->type);
        const std::uint32_t kind = volume ? 2 : (cube ? 1 : 0);
        ID3D12GraphicsCommandList* list = operationList();
        ID3D12DescriptorHeap* heaps[] = { r().operationImmediate_
                                                  ? immediateHeap_.get()
                                                  : frames_[frameIndex_].viewHeap.get(),
            samplerHeap_.get() };
        list->SetDescriptorHeaps(2, heaps);
        list->SetComputeRootSignature(rootSignature_.get());
        bindNullUavTables(list, heaps[0], true);
        list->SetPipelineState(mipPipelines_[kind].get());
        std::uint32_t ids[kTextureSlots];
        for (std::uint32_t i = 0; i < kTextureSlots; ++i) ids[i] = kNoSampler;
        ids[0] = samplers_.get(handleCast<SamplerSlot>(mipSampler_))->id;
        D3D12_GPU_DESCRIPTOR_HANDLE samplerGpu = {};
        if (!samplerTable(ids, &samplerGpu)) return;
        const std::uint32_t cubes =
                cube ? (texture->type == TextureType::TextureCube ? 1 : texture->depth) : 1;
        const std::uint32_t layers = imageLayers(*texture);
        for (std::uint32_t mip = 1; mip < texture->mipLevels; ++mip)
        {
            transitionRange(list, image, mip - 1, 1, 0, image->arraySize, kShaderResourceState);
            transitionRange(list, image, mip, 1, 0, image->arraySize,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            const std::uint32_t width = mipSize(texture->width, mip);
            const std::uint32_t height = mipSize(texture->height, mip);
            const std::uint32_t depthSize = volume ? mipSize(texture->depth, mip) : 1;
            for (std::uint32_t c = 0; c < cubes; ++c)
            {
                D3D12_CPU_DESCRIPTOR_HANDLE srvCpu;
                D3D12_GPU_DESCRIPTOR_HANDLE srvGpu;
                D3D12_CPU_DESCRIPTOR_HANDLE uavCpu;
                D3D12_GPU_DESCRIPTOR_HANDLE uavGpu;
                if (!allocateViews(kTextureSlots, &srvCpu, &srvGpu) ||
                        !allocateViews(kStorageTextureSlots, &uavCpu, &uavGpu))
                    return;
                device_->CopyDescriptorsSimple(kTextureSlots, srvCpu, nullSrv_,
                        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                D3D12_CPU_DESCRIPTOR_HANDLE nullTextures = nullUav_;
                nullTextures.ptr += static_cast<SIZE_T>(kStorageBufferSlots) * viewSize_;
                device_->CopyDescriptorsSimple(kStorageTextureSlots, uavCpu, nullTextures,
                        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

                D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
                srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Format = texture->srvFormat;
                D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
                uav.Format = output;
                if (volume)
                {
                    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                    srv.Texture3D.MostDetailedMip = mip - 1;
                    srv.Texture3D.MipLevels = 1;
                    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
                    uav.Texture3D.MipSlice = mip;
                    uav.Texture3D.WSize = depthSize;
                }
                else
                {
                    if (cube)
                    {
                        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
                        srv.TextureCubeArray.MostDetailedMip = mip - 1;
                        srv.TextureCubeArray.MipLevels = 1;
                        srv.TextureCubeArray.NumCubes = cubes;
                    }
                    else
                    {
                        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                        srv.Texture2DArray.MostDetailedMip = mip - 1;
                        srv.Texture2DArray.MipLevels = 1;
                        srv.Texture2DArray.ArraySize = layers;
                    }
                    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
                    uav.Texture2DArray.MipSlice = mip;
                    uav.Texture2DArray.ArraySize = layers;
                }
                device_->CreateShaderResourceView(image->resource.get(), &srv, srvCpu);
                device_->CreateUnorderedAccessView(image->resource.get(), nullptr, &uav, uavCpu);

                std::uint32_t push[12] = {};
                push[0] = width;
                push[1] = height;
                push[2] = depthSize;
                push[3] = c;
                const float rcp[3] = { 1.0f / width, 1.0f / height, 1.0f / depthSize };
                memcpy(&push[4], rcp, sizeof(rcp));
                push[7] = texture->format == TextureFormat::RGBA8Srgb ? 2 : 0;
                list->SetComputeRoot32BitConstants(kRootPush, 12, push, 0);
                list->SetComputeRootDescriptorTable(kRootSrvs, srvGpu);
                list->SetComputeRootDescriptorTable(kRootSamplers, samplerGpu);
                list->SetComputeRootDescriptorTable(kRootUavTextures, uavGpu);
                const std::uint32_t block = volume ? 4 : 8;
                list->Dispatch((width + block - 1) / block, (height + block - 1) / block,
                        volume ? (depthSize + block - 1) / block : (cube ? 6 : layers));
            }
        }
        transitionRange(list, image, 0, texture->mipLevels, 0, image->arraySize,
                kShaderResourceState);
        if (!r().operationImmediate_)
        {
            ID3D12DescriptorHeap* restore[] = { frames_[frameIndex_].viewHeap.get(),
                samplerHeap_.get() };
            list->SetDescriptorHeaps(2, restore);
            r().boundPipeline_ = PipelineHandle();
            r().computeRootSet_ = false;
        }
    }

    bool setupTexturePass(const RenderPassDesc& desc)
    {
        if (desc.colorCount > RenderPassDesc::kMaxColorTargets)
        {
            log("d3d12: beginRenderPass: invalid or unsupported render targets");
            return false;
        }
        ID3D12GraphicsCommandList* list = commands();
        D3D12_CPU_DESCRIPTOR_HANDLE rtvs[RenderPassDesc::kMaxColorTargets] = {};
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = {};
        r().resolves_.clear();
        TargetFormats formats;
        formats.window = false;
        formats.colorCount = desc.colorCount;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t samples = 0;
        std::uint32_t targetCount = 0;
        bool stencil = false;
        for (std::uint32_t i = 0; i <= desc.colorCount; ++i)
        {
            const bool isDepth = i == desc.colorCount;
            const RenderTarget& target = isDepth ? desc.depth : desc.colors[i];
            if (isDepth && !target.texture.valid()) continue;
            D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(target.texture));
            if (!texture || !(texture->usage & kTextureRenderTarget) ||
                    isDepthFormat(texture->format) != isDepth || target.mip >= texture->mipLevels ||
                    target.layer >= layerCount(*texture, target.mip) ||
                    (targetCount > 0 && texture->samples != samples))
            {
                log("d3d12: beginRenderPass: invalid or unsupported render targets");
                return false;
            }
            samples = texture->samples;
            formats.samples = samples;
            if (isDepth) formats.depth = texture->format;
            else
                formats.colors[i] = texture->format;
            const std::uint32_t targetWidth = mipSize(texture->width, target.mip);
            const std::uint32_t targetHeight = mipSize(texture->height, target.mip);
            if (targetCount > 0 && (targetWidth != width || targetHeight != height))
            {
                log("d3d12: beginRenderPass: the render targets have different sizes");
                return false;
            }
            width = targetWidth;
            height = targetHeight;
            if (transientLoad(desc, texture->requestedUsage, isDepth))
            {
                log("d3d12: beginRenderPass: a transient render target cannot be loaded");
                return false;
            }
            ++targetCount;
            D3D12Image* image = images_.get(texture->image);
            const bool volume = texture->type == TextureType::Texture3D;
            transitionRange(list, image, target.mip, 1, volume ? 0 : target.layer, 1,
                    isDepth ? D3D12_RESOURCE_STATE_DEPTH_WRITE
                            : D3D12_RESOURCE_STATE_RENDER_TARGET);
            const D3D12_CPU_DESCRIPTOR_HANDLE view =
                    targetView(texture, target.mip, target.layer, isDepth);
            if (isDepth)
            {
                dsv = view;
                stencil = texture->format == TextureFormat::Depth24Stencil8;
            }
            else
                rtvs[i] = view;
        }
        for (std::uint32_t i = 0; i <= desc.colorCount; ++i)
        {
            const bool isDepth = i == desc.colorCount;
            const RenderTarget& target = isDepth ? desc.depthResolve : desc.resolves[i];
            if (!target.texture.valid()) continue;
            const RenderTarget& sourceTarget = isDepth ? desc.depth : desc.colors[i];
            const D3D12Texture* source =
                    textures_.get(handleCast<TextureSlot>(sourceTarget.texture));
            D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(target.texture));
            if (!source || !texture || !(texture->usage & kTextureRenderTarget) || samples < 2 ||
                    (texture->usage & kTextureTransient) || texture->samples != 1 ||
                    texture->format != source->format || target.mip >= texture->mipLevels ||
                    target.layer >= layerCount(*texture, target.mip) ||
                    mipSize(texture->width, target.mip) != width ||
                    mipSize(texture->height, target.mip) != height)
            {
                log("d3d12: beginRenderPass: invalid resolve targets");
                r().resolves_.clear();
                return false;
            }
            const D3D12Image* sourceImage = images_.get(source->image);
            const D3D12Image* destinationImage = images_.get(texture->image);
            ResolvePair pair;
            pair.source = source->image;
            pair.destination = texture->image;
            pair.sourceSubresource =
                    subresourceIndex(*sourceImage, sourceTarget.mip, sourceTarget.layer, 0);
            pair.destinationSubresource =
                    subresourceIndex(*destinationImage, target.mip, target.layer, 0);
            pair.sourceMip = sourceTarget.mip;
            pair.sourceLayer = sourceTarget.layer;
            pair.destinationMip = target.mip;
            pair.destinationLayer = target.layer;
            pair.format = isDepth ? depthShaderFormat(texture->format) : texture->plainFormat;
            pair.depth = isDepth;
            if (isDepth)
            {
                pair.depthFormat = texture->format;
                pair.destinationView = targetView(texture, target.mip, target.layer, true);
            }
            r().resolves_.push_back(pair);
        }
        list->OMSetRenderTargets(desc.colorCount, rtvs, FALSE, dsv.ptr ? &dsv : nullptr);
        if (desc.colorLoad == LoadOp::Clear)
            for (std::uint32_t i = 0; i < desc.colorCount; ++i)
                list->ClearRenderTargetView(rtvs[i], desc.clearColor, 0, nullptr);
        if (dsv.ptr)
        {
            UINT flags = 0;
            if (desc.depthLoad == LoadOp::Clear) flags |= D3D12_CLEAR_FLAG_DEPTH;
            if (stencil && desc.stencilLoad == LoadOp::Clear) flags |= D3D12_CLEAR_FLAG_STENCIL;
            if (flags)
                list->ClearDepthStencilView(dsv, static_cast<D3D12_CLEAR_FLAGS>(flags),
                        desc.clearDepth, static_cast<UINT8>(desc.clearStencil), 0, nullptr);
        }
        r().passWidth_ = width;
        r().passHeight_ = height;
        r().passFormats_ = formats;
        return true;
    }

    void resolvePass()
    {
        ID3D12GraphicsCommandList* list = commands();
        bool depthResolved = false;
        for (std::size_t i = 0; i < r().resolves_.size(); ++i)
        {
            const ResolvePair& pair = r().resolves_[i];
            D3D12Image* source = images_.get(pair.source);
            D3D12Image* destination = images_.get(pair.destination);
            if (!source || !destination) continue;
            if (pair.depth) continue;
            r().barriers_.clear();
            const D3D12_RESOURCE_STATES wanted[2] = { D3D12_RESOURCE_STATE_RESOLVE_SOURCE,
                D3D12_RESOURCE_STATE_RESOLVE_DEST };
            D3D12Image* images[2] = { source, destination };
            const UINT subs[2] = { pair.sourceSubresource, pair.destinationSubresource };
            for (int k = 0; k < 2; ++k)
            {
                const StateRef ref = imageState(r(), images[k], subs[k]);
                if (*ref.state == wanted[k]) continue;
                D3D12_RESOURCE_BARRIER barrier = {};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition.pResource = images[k]->resource.get();
                barrier.Transition.StateBefore = *ref.state;
                barrier.Transition.StateAfter = wanted[k];
                barrier.Transition.Subresource = subs[k];
                r().barriers_.push_back(barrier);
                *ref.state = wanted[k];
                if (ref.promoted) *ref.promoted = false;
            }
            if (!r().barriers_.empty())
                list->ResourceBarrier(static_cast<UINT>(r().barriers_.size()),
                        r().barriers_.data());
            list->ResolveSubresource(destination->resource.get(), pair.destinationSubresource,
                    source->resource.get(), pair.sourceSubresource, pair.format);
        }
        for (std::size_t i = 0; i < r().resolves_.size(); ++i)
        {
            const ResolvePair& pair = r().resolves_[i];
            if (pair.depth && resolveDepth(list, pair)) depthResolved = true;
        }
        if (depthResolved)
        {
            r().rootSet_ = false;
            r().boundPipeline_ = PipelineHandle();
            r().textureDirty_ = true;
            r().texturesPipeline_ = PipelineHandle();
        }
        r().resolves_.clear();
    }

    bool createDepthResolvePipeline(std::uint32_t kind)
    {
        const TextureFormat format =
                kind == 0 ? TextureFormat::Depth32F : TextureFormat::Depth24Stencil8;
        ct::Vector<unsigned char> vertexCode;
        ct::Vector<unsigned char> pixelCode;
        ct::String error;
        if (!compiler_.compileHlsl(kDepthResolveVS, strlen(kDepthResolveVS), L"vs_6_0", true,
                    &vertexCode, &error) ||
                !compiler_.compileHlsl(kDepthResolvePS, strlen(kDepthResolvePS), L"ps_6_0", true,
                        &pixelCode, &error))
        {
            ct::String message =
                    "d3d12: beginRenderPass: could not compile the depth resolve shader: ";
            message += error;
            log(message.c_str());
            return false;
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state = {};
        state.pRootSignature = rootSignature_.get();
        state.VS.pShaderBytecode = vertexCode.data();
        state.VS.BytecodeLength = vertexCode.size();
        state.PS.pShaderBytecode = pixelCode.data();
        state.PS.BytecodeLength = pixelCode.size();
        state.SampleMask = 0xFFFFFFFFu;
        state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable = TRUE;
        state.DepthStencilState.DepthEnable = TRUE;
        state.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        state.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        state.DepthStencilState.StencilEnable = FALSE;
        state.NumRenderTargets = 0;
        state.DSVFormat = toDxgi(format);
        state.SampleDesc.Count = 1;
        const HRESULT result = device_->CreateGraphicsPipelineState(&state, IID_ID3D12PipelineState,
                depthResolvePipelines_[kind].put());
        if (FAILED(result))
        {
            logResult("depth resolve: CreateGraphicsPipelineState", result);
            return false;
        }
        return true;
    }

    bool resolveDepth(ID3D12GraphicsCommandList* list, const ResolvePair& pair)
    {
        D3D12Image* source = images_.get(pair.source);
        D3D12Image* destination = images_.get(pair.destination);
        D3D12_CPU_DESCRIPTOR_HANDLE srvCpu;
        D3D12_GPU_DESCRIPTOR_HANDLE srvGpu;
        if (!allocateFrameViews(kTextureSlots, &srvCpu, &srvGpu)) return false;
        device_->CopyDescriptorsSimple(kTextureSlots, srvCpu, nullSrv_,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Format = pair.format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
        device_->CreateShaderResourceView(source->resource.get(), &srv, srvCpu);

        transitionRange(list, source, pair.sourceMip, 1, pair.sourceLayer, 1, kShaderResourceState);
        transitionRange(list, destination, pair.destinationMip, 1, pair.destinationLayer, 1,
                D3D12_RESOURCE_STATE_DEPTH_WRITE);

        list->OMSetRenderTargets(0, nullptr, FALSE, &pair.destinationView);
        D3D12_VIEWPORT viewport = {};
        viewport.Width = static_cast<float>(r().passWidth_);
        viewport.Height = static_cast<float>(r().passHeight_);
        viewport.MaxDepth = 1.0f;
        list->RSSetViewports(1, &viewport);
        D3D12_RECT scissor = { 0, 0, static_cast<LONG>(r().passWidth_),
            static_cast<LONG>(r().passHeight_) };
        list->RSSetScissorRects(1, &scissor);
        list->SetGraphicsRootSignature(rootSignature_.get());
        bindNullUavTables(list, frames_[frameIndex_].viewHeap.get(), false);
        list->SetPipelineState(
                depthResolvePipelines_[pair.depthFormat == TextureFormat::Depth32F ? 0 : 1].get());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->SetGraphicsRootDescriptorTable(kRootSrvs, srvGpu);
        list->DrawInstanced(3, 1, 0, 0);
        return true;
    }

    bool recordRead(const RenderTarget& source, const Rect& rect, ComPtr<ID3D12Resource>* readback,
            std::uint32_t* rowPitch)
    {
        if (r().passActive_ || rect.width == 0 || rect.height == 0 || rect.x < 0 || rect.y < 0)
        {
            log("d3d12: readPixels: invalid rectangle, or called inside a render pass");
            return false;
        }
        if (source.swapchain.valid())
        {
            notDone("readPixels of a swapchain");
            return false;
        }
        if (source.texture.valid()) return recordTextureRead(source, rect, readback, rowPitch);
        if (!frameOpen_ || !windowReady_ ||
                static_cast<std::uint64_t>(rect.x) + rect.width > window_.width ||
                static_cast<std::uint64_t>(rect.y) + rect.height > window_.height)
        {
            log("d3d12: readPixels: no frame in progress, or the rectangle is outside the window");
            return false;
        }
        *rowPitch = static_cast<std::uint32_t>(alignUp(rect.width * 4, 256));
        if (!createResource(D3D12_HEAP_TYPE_READBACK,
                    static_cast<std::uint64_t>(*rowPitch) * rect.height, D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_COPY_DEST, readback))
            return false;
        ID3D12GraphicsCommandList* list = commands();
        ID3D12Resource* color = window_.color[windowIndex_].get();
        transition(list, color, &window_.colorState[windowIndex_],
                D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION destination = {};
        destination.pResource = readback->get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        destination.PlacedFootprint.Footprint.Format = kWindowFormat;
        destination.PlacedFootprint.Footprint.Width = rect.width;
        destination.PlacedFootprint.Footprint.Height = rect.height;
        destination.PlacedFootprint.Footprint.Depth = 1;
        destination.PlacedFootprint.Footprint.RowPitch = *rowPitch;
        D3D12_TEXTURE_COPY_LOCATION origin = {};
        origin.pResource = color;
        origin.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        origin.SubresourceIndex = 0;
        D3D12_BOX box;
        box.left = static_cast<UINT>(rect.x);
        box.top = static_cast<UINT>(rect.y);
        box.front = 0;
        box.right = box.left + rect.width;
        box.bottom = box.top + rect.height;
        box.back = 1;
        list->CopyTextureRegion(&destination, 0, 0, 0, &origin, &box);
        return true;
    }

    bool recordTextureRead(const RenderTarget& source, const Rect& rect,
            ComPtr<ID3D12Resource>* readback, std::uint32_t* rowPitch)
    {
        const D3D12Texture* texture = textures_.get(handleCast<TextureSlot>(source.texture));
        if (!texture || texture->samples > 1 || (texture->usage & kTextureTransient) ||
                (texture->format != TextureFormat::RGBA8 &&
                        texture->format != TextureFormat::RGBA8Srgb) ||
                source.mip >= texture->mipLevels ||
                source.layer >= layerCount(*texture, source.mip))
        {
            log("d3d12: readPixels: the texture must be RGBA8 and the mip and layer must exist");
            return false;
        }
        if (static_cast<std::uint64_t>(rect.x) + rect.width > mipSize(texture->width, source.mip) ||
                static_cast<std::uint64_t>(rect.y) + rect.height >
                        mipSize(texture->height, source.mip))
        {
            log("d3d12: readPixels: the rectangle is outside the source");
            return false;
        }
        *rowPitch = static_cast<std::uint32_t>(alignUp(rect.width * 4, 256));
        ComPtr<ID3D12Resource> buffer;
        if (!createResource(D3D12_HEAP_TYPE_READBACK,
                    static_cast<std::uint64_t>(*rowPitch) * rect.height, D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_COPY_DEST, &buffer))
            return false;
        D3D12Image* image = images_.get(texture->image);
        const bool volume = texture->type == TextureType::Texture3D;
        ID3D12GraphicsCommandList* list = operationList();
        transitionRange(list, image, source.mip, 1, volume ? 0 : source.layer, 1,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION to = {};
        to.pResource = buffer.get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint.Footprint.Format =
                texture->plainFormat == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                        ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                        : DXGI_FORMAT_R8G8B8A8_UNORM;
        to.PlacedFootprint.Footprint.Width = rect.width;
        to.PlacedFootprint.Footprint.Height = rect.height;
        to.PlacedFootprint.Footprint.Depth = 1;
        to.PlacedFootprint.Footprint.RowPitch = *rowPitch;
        D3D12_TEXTURE_COPY_LOCATION from = {};
        from.pResource = image->resource.get();
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        from.SubresourceIndex = subresourceIndex(*image, source.mip, volume ? 0 : source.layer, 0);
        D3D12_BOX box;
        box.left = static_cast<UINT>(rect.x);
        box.top = static_cast<UINT>(rect.y);
        box.front = volume ? source.layer : 0;
        box.right = box.left + rect.width;
        box.bottom = box.top + rect.height;
        box.back = box.front + 1;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
        *readback = buffer;
        return true;
    }

    void log(const char* message) const
    {
        if (log_) log_(message);
    }

    void checkDevice()
    {
        if (lost_ || !device_) return;
        const HRESULT reason = device_->GetDeviceRemovedReason();
        if (SUCCEEDED(reason)) return;
        lost_ = true;
        logResult("the device was removed", reason);
    }

    void logResult(const char* what, HRESULT result) const
    {
        char text[160];
        snprintf(text, sizeof(text), "d3d12: %s failed (0x%08x)", what,
                static_cast<unsigned>(result));
        log(text);
    }

    void notDone(const char* name) const
    {
        char text[160];
        snprintf(text, sizeof(text), "d3d12: %s not done yet", name);
        log(text);
    }

    bool flippedBytecode(D3D12Shader* shader, D3D12_SHADER_BYTECODE* out)
    {
        if (shader->flippedCode.empty())
        {
            ShaderDesc desc;
            desc.stage = shader->stage;
            desc.spirv = shader->spirv.data();
            desc.spirvSize = static_cast<std::uint32_t>(shader->spirv.size() * 4);
            ct::String hlsl;
            ct::String error;
            ShaderReflection reflection;
            HlslOptions options;
            options.flipY = true;
            if (!compiler_.compile(desc, options, &reflection, &shader->flippedCode, &hlsl, &error))
            {
                ct::String message =
                        "d3d12: createPipeline: could not build the shader for texture "
                        "targets: ";
                message += error;
                log(message.c_str());
                return false;
            }
        }
        out->pShaderBytecode = shader->flippedCode.data();
        out->BytecodeLength = shader->flippedCode.size();
        return true;
    }

    static bool isTessellation(ShaderStage stage)
    {
        return stage == ShaderStage::TessControl || stage == ShaderStage::TessEval;
    }

    bool variantBytecode(D3D12Shader* shader, bool flip, const D3D12Shader* partner,
            std::uint32_t patchControlPoints, D3D12_SHADER_BYTECODE* out)
    {
        ct::Vector<std::uint32_t> key;
        key.push_back(flip ? 1u : 0u);
        key.push_back(patchControlPoints);
        key.push_back(partner->reflection.tessellationVertices);
        for (std::size_t i = 0; i < partner->reflection.tessellationModes.size(); ++i)
            key.push_back(partner->reflection.tessellationModes[i]);
        D3D12ShaderVariant* variant = nullptr;
        for (std::size_t v = 0; v < shader->variants.size() && !variant; ++v)
        {
            const ct::Vector<std::uint32_t>& known = shader->variants[v].key;
            bool same = known.size() == key.size();
            for (std::size_t i = 0; same && i < key.size(); ++i) same = known[i] == key[i];
            if (same) variant = &shader->variants[v];
        }
        if (!variant)
        {
            ShaderDesc desc;
            desc.stage = shader->stage;
            desc.spirv = shader->spirv.data();
            desc.spirvSize = static_cast<std::uint32_t>(shader->spirv.size() * 4);
            HlslOptions options;
            options.flipY = flip;
            options.tessellationPartner = &partner->reflection;
            options.patchControlPoints = patchControlPoints;
            D3D12ShaderVariant made;
            made.key = key;
            ct::String hlsl;
            ct::String error;
            ShaderReflection reflection;
            if (!compiler_.compile(desc, options, &reflection, &made.code, &hlsl, &error))
            {
                ct::String message = "d3d12: createPipeline: could not build the tessellation "
                                     "shader: ";
                message += error;
                log(message.c_str());
                return false;
            }
            shader->variants.push_back(made);
            variant = &shader->variants[shader->variants.size() - 1];
        }
        out->pShaderBytecode = variant->code.data();
        out->BytecodeLength = variant->code.size();
        return true;
    }

    bool stageCode(const D3D12Shader* shader, bool flip, const SpecializationConstant* constants,
            std::uint32_t count, ct::Vector<unsigned char>* storage, D3D12_SHADER_BYTECODE* out,
            const ct::Vector<std::uint32_t>* readInputs = nullptr,
            const D3D12Shader* partner = nullptr, std::uint32_t patchControlPoints = 0)
    {
        if (shader->native)
        {
            *out = bytecode(shader);
            return true;
        }
        bool used = false;
        for (std::uint32_t c = 0; c < count && !used; ++c)
            for (std::size_t i = 0; i < shader->reflection.constantIds.size() && !used; ++i)
                used = shader->reflection.constantIds[i] == constants[c].id;
        if (readInputs && interfaceRead(shader->reflection.outputs, *readInputs))
            readInputs = nullptr;
        if (!used && !readInputs)
        {
            if (partner)
                return variantBytecode(const_cast<D3D12Shader*>(shader), flip, partner,
                        patchControlPoints, out);
            if (flip) return flippedBytecode(const_cast<D3D12Shader*>(shader), out);
            *out = bytecode(shader);
            return true;
        }
        ShaderDesc desc;
        desc.stage = shader->stage;
        desc.spirv = shader->spirv.data();
        desc.spirvSize = static_cast<std::uint32_t>(shader->spirv.size() * 4);
        HlslOptions options;
        options.flipY = flip;
        options.constants = constants;
        options.constantCount = count;
        options.readInputs = readInputs;
        options.tessellationPartner = partner ? &partner->reflection : nullptr;
        options.patchControlPoints = patchControlPoints;
        ct::String hlsl;
        ct::String error;
        ShaderReflection reflection;
        if (!compiler_.compile(desc, options, &reflection, storage, &hlsl, &error))
        {
            ct::String message = "d3d12: could not build a shader variant for the pipeline: ";
            message += error;
            log(message.c_str());
            return false;
        }
        out->pShaderBytecode = storage->data();
        out->BytecodeLength = storage->size();
        return true;
    }

    static D3D12_SHADER_BYTECODE bytecode(const D3D12Shader* shader)
    {
        D3D12_SHADER_BYTECODE code;
        code.pShaderBytecode = shader->code.data();
        code.BytecodeLength = shader->code.size();
        return code;
    }

    bool loadLibrary()
    {
        const char* path = getenv("PRISMA_D3D12_LIBRARY");
        if (!path || !*path)
        {
#ifdef _WIN32
            path = "d3d12.dll";
#else
            path = "libvkd3d-proton-d3d12.so";
#endif
        }
#ifdef _WIN32
        module_ = reinterpret_cast<void*>(LoadLibraryA(path));
#else
        module_ = dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
        if (!module_)
        {
            char text[640];
#ifdef _WIN32
            snprintf(text, sizeof(text), "d3d12: could not load %s (error %lu)", path,
                    static_cast<unsigned long>(GetLastError()));
#else
            const char* reason = dlerror();
            snprintf(text, sizeof(text), "d3d12: could not load %s: %s", path,
                    reason ? reason : "unknown error");
#endif
            log(text);
            return false;
        }
#ifdef _WIN32
        createDevice_ = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(reinterpret_cast<void*>(
                GetProcAddress(static_cast<HMODULE>(module_), "D3D12CreateDevice")));
        serialize_ = reinterpret_cast<PFN_D3D12_SERIALIZE_ROOT_SIGNATURE>(reinterpret_cast<void*>(
                GetProcAddress(static_cast<HMODULE>(module_), "D3D12SerializeRootSignature")));
#else
        createDevice_ =
                reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(dlsym(module_, "D3D12CreateDevice"));
        serialize_ = reinterpret_cast<PFN_D3D12_SERIALIZE_ROOT_SIGNATURE>(
                dlsym(module_, "D3D12SerializeRootSignature"));
#endif
        if (!createDevice_ || !serialize_)
        {
            log("d3d12: D3D12CreateDevice or D3D12SerializeRootSignature not found");
            return false;
        }
        return true;
    }

    bool createDevice()
    {
        HRESULT result =
                createDevice_(nullptr, D3D_FEATURE_LEVEL_12_0, IID_ID3D12Device, device_.put());
        if (FAILED(result))
        {
            logResult("D3D12CreateDevice", result);
            return false;
        }

#ifdef _WIN32
        createAdapter();
#endif
        D3D12_COMMAND_QUEUE_DESC queueDesc = {};
        queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        result = device_->CreateCommandQueue(&queueDesc, IID_ID3D12CommandQueue, queue_.put());
        if (FAILED(result))
        {
            logResult("CreateCommandQueue", result);
            return false;
        }
        result = device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, fence_.put());
        if (FAILED(result))
        {
            logResult("CreateFence", result);
            return false;
        }

        for (int i = 0; asyncQueues_ && i < 2; ++i)
        {
            D3D12_COMMAND_QUEUE_DESC asyncDesc = {};
            asyncDesc.Type =
                    i == 0 ? D3D12_COMMAND_LIST_TYPE_COMPUTE : D3D12_COMMAND_LIST_TYPE_COPY;
            asyncDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
            if (FAILED(device_->CreateCommandQueue(&asyncDesc, IID_ID3D12CommandQueue,
                        asyncQueue_[i].put())) ||
                    FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence,
                            asyncFences_[i].put())))
            {
                log("d3d12: could not create a compute or copy queue; those lists run on the "
                    "graphics queue");
                asyncQueue_[i].reset();
                asyncFences_[i].reset();
            }
        }

        rtvSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        viewSize_ =
                device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        for (std::uint32_t i = 0; i < kFrames; ++i)
        {
            Frame& frame = frames_[i];
            result = device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                    IID_ID3D12CommandAllocator, frame.allocator.put());
            if (FAILED(result))
            {
                logResult("CreateCommandAllocator", result);
                return false;
            }

            D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
            heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            heapDesc.NumDescriptors = kViewDescriptors;
            heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            result = device_->CreateDescriptorHeap(&heapDesc, IID_ID3D12DescriptorHeap,
                    frame.viewHeap.put());
            if (FAILED(result))
            {
                logResult("CreateDescriptorHeap", result);
                return false;
            }
            if (!createResource(D3D12_HEAP_TYPE_UPLOAD, kUploadRingBytes, D3D12_RESOURCE_FLAG_NONE,
                        D3D12_RESOURCE_STATE_GENERIC_READ, &frame.upload))
                return false;
            D3D12_RANGE none = { 0, 0 };
            void* mapped = nullptr;
            if (FAILED(frame.upload->Map(0, &none, &mapped))) return false;
            frame.uploadMapped = static_cast<unsigned char*>(mapped);
        }
        if (!createList(D3D12_COMMAND_LIST_TYPE_DIRECT, &immediateAllocator_, &immediateList_))
            return false;
        immediateList_->Close();

        const std::uint32_t nullCount =
                kUniformSlots + kTextureSlots + kStorageBufferSlots + kStorageTextureSlots;
        D3D12_DESCRIPTOR_HEAP_DESC nullDesc = {};
        nullDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        nullDesc.NumDescriptors = nullCount;
        result =
                device_->CreateDescriptorHeap(&nullDesc, IID_ID3D12DescriptorHeap, nullHeap_.put());
        if (FAILED(result))
        {
            logResult("CreateDescriptorHeap(null)", result);
            return false;
        }
        createNullDescriptors();
        for (std::uint32_t i = 0; i < kFrames; ++i)
            device_->CopyDescriptorsSimple(kNullUavViews,
                    frames_[i].viewHeap->GetCPUDescriptorHandleForHeapStart(), nullUav_,
                    D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
        if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options,
                    sizeof(options))) &&
                options.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_2)
            log("d3d12: the device has resource binding tier 1; the root signature has 24 UAV "
                "descriptors, more than tier 1 allows, and the driver is untested on it");
        D3D12_FEATURE_DATA_SHADER_MODEL shaderModel = {};
        shaderModel.HighestShaderModel = D3D_SHADER_MODEL_6_0;
        for (int model = 0x68; model >= 0x60; --model)
        {
            D3D12_FEATURE_DATA_SHADER_MODEL query = {};
            query.HighestShaderModel = static_cast<D3D_SHADER_MODEL>(model);
            if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &query,
                        sizeof(query))))
            {
                shaderModel = query;
                break;
            }
        }
        FeatureOptions14 options14 = {};
        compiler_.setShaderModel67(shaderModel.HighestShaderModel >= kShaderModel67 &&
                                   SUCCEEDED(device_->CheckFeatureSupport(kFeatureOptions14,
                                           &options14, sizeof(options14))) &&
                                   options14.AdvancedTextureOpsSupported);
        shaderModel68_ = shaderModel.HighestShaderModel >= static_cast<D3D_SHADER_MODEL>(0x68);
        compiler_.setShaderModel68(shaderModel68_);
        const std::uint32_t highest = static_cast<std::uint32_t>(shaderModel.HighestShaderModel);
        compiler_.setHighestShaderModel((highest >> 4) * 10 + (highest & 0xF));

        if (!createRootSignature() || !createCommandSignatures()) return false;

        srvAllocator_.init(device_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        rtvAllocator_.init(device_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        dsvAllocator_.init(device_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        samplerAllocator_.init(device_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        samplerSize_ =
                device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

        D3D12_DESCRIPTOR_HEAP_DESC samplerDesc = {};
        samplerDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        samplerDesc.NumDescriptors = kSamplerHeapSize;
        samplerDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        result = device_->CreateDescriptorHeap(&samplerDesc, IID_ID3D12DescriptorHeap,
                samplerHeap_.put());
        if (FAILED(result))
        {
            logResult("CreateDescriptorHeap(sampler)", result);
            return false;
        }
        samplerCpu_ = samplerHeap_->GetCPUDescriptorHandleForHeapStart();
        samplerGpu_ = samplerHeap_->GetGPUDescriptorHandleForHeapStart();

        D3D12_DESCRIPTOR_HEAP_DESC immediateDesc = {};
        immediateDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        immediateDesc.NumDescriptors = kImmediateViews;
        immediateDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        result = device_->CreateDescriptorHeap(&immediateDesc, IID_ID3D12DescriptorHeap,
                immediateHeap_.put());
        if (FAILED(result))
        {
            logResult("CreateDescriptorHeap(immediate)", result);
            return false;
        }
        device_->CopyDescriptorsSimple(kNullUavViews,
                immediateHeap_->GetCPUDescriptorHandleForHeapStart(), nullUav_,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        nullSampler_ = samplerAllocator_.allocate();
        D3D12_SAMPLER_DESC nullDescSampler = {};
        nullDescSampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        nullDescSampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        nullDescSampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        nullDescSampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        nullDescSampler.MaxLOD = D3D12_FLOAT32_MAX;
        nullDescSampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        device_->CreateSampler(&nullDescSampler, nullSampler_);

        caps_.windowFragCoordFromTop = true;
        caps_.sampleQueries = true;
        caps_.versionMajor = 12;
        caps_.versionMinor = 0;
        caps_.compute = true;
        caps_.indirectDraw = true;
        caps_.indirectCount = true;
        caps_.storageBuffersInGraphics = true;
        caps_.storageWritesInGraphics = true;
        caps_.storageWritesInVertexStages = true;
        caps_.storageBufferOffsetAlignment = 256;
        caps_.maxComputeStorageBuffers = ComputePipelineDesc::kMaxStorageBuffers;
        caps_.maxComputeStorageTextures = ComputePipelineDesc::kMaxStorageTextures;
        caps_.maxComputeInvocations = D3D12_CS_THREAD_GROUP_MAX_THREADS_PER_GROUP;
        caps_.maxComputeOutputResources =
                ComputePipelineDesc::kMaxStorageBuffers + ComputePipelineDesc::kMaxStorageTextures;
        caps_.geometryShaders = true;
        caps_.tessellation = true;
        caps_.maxPatchControlPoints = kMaxPatchControlPoints;
        caps_.baseVertex = true;
        caps_.baseInstance = true;
        caps_.pipelineCache = true;
        caps_.dualSourceBlend = true;
        caps_.commandLists = true;
        caps_.asyncCompute = asyncQueue_[0].get() != nullptr;
        caps_.asyncTransfer = asyncQueue_[1].get() != nullptr;
        caps_.wireframe = true;
        caps_.independentBlend = true;
        caps_.depthClamp = true;
        caps_.depthBiasClamp = true;
        caps_.maxUniformBindings = kUniformSlots;
        caps_.maxStageUniformBlocks = kUniformSlots;
        caps_.maxUniformBlockSize = 65536;
        caps_.maxVertexStride = 2048;
        caps_.maxColorTargets = TargetFormats::kMaxColors;
        caps_.maxSamples = 1;
        caps_.uniformBufferOffsetAlignment = 256;
        caps_.maxTextureSize = 16384;
        caps_.maxCubeTextureSize = 16384;
        caps_.max3DTextureSize = 2048;
        caps_.maxArrayLayers = 2048;
        caps_.maxTextureBindings = kTextureSlots;
        caps_.maxStageTextures = kTextureSlots;
        caps_.cubeArrays = true;
        caps_.sampledMultisample = true;
        caps_.textureBC = true;
        caps_.compressedTextureCopy = true;
        caps_.floatColorTargets = true;
        caps_.halfFloatColorTargets = true;
        caps_.textureViews = true;
        caps_.maxAnisotropy = 16.0f;
        D3D12_FEATURE_DATA_FORMAT_SUPPORT floatSupport = {};
        floatSupport.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        caps_.floatLinearFiltering =
                SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &floatSupport,
                        sizeof(floatSupport))) &&
                (floatSupport.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE);
        const std::uint32_t sampleCounts[3] = { 8, 4, 2 };
        for (int i = 0; i < 3 && caps_.maxSamples == 1; ++i)
        {
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels = {};
            levels.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            levels.SampleCount = sampleCounts[i];
            if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS,
                        &levels, sizeof(levels))) &&
                    levels.NumQualityLevels > 0)
                caps_.maxSamples = sampleCounts[i];
        }

        if (!createQueryObjects()) return false;

        SamplerDesc mipDesc;
        mipDesc.minFilter = Filter::Linear;
        mipDesc.magFilter = Filter::Linear;
        mipDesc.mipFilter = MipFilter::None;
        mipDesc.addressU = AddressMode::ClampToEdge;
        mipDesc.addressV = AddressMode::ClampToEdge;
        mipDesc.addressW = AddressMode::ClampToEdge;
        mipSampler_ = createSampler(mipDesc);
        if (!mipSampler_.valid()) return false;
        for (std::uint32_t kind = 0; kind < 3; ++kind)
            if (!createMipPipeline(kind)) return false;
        for (std::uint32_t kind = 0; kind < 2; ++kind)
            if (!createDepthResolvePipeline(kind)) return false;
        return true;
    }

#ifdef _WIN32
    void createAdapter()
    {
        dxgiModule_ = LoadLibraryA("dxgi.dll");
        if (!dxgiModule_)
        {
            log("d3d12: could not load dxgi.dll");
            return;
        }
        typedef HRESULT(WINAPI * CreateFactory)(UINT, REFIID, void**);
        CreateFactory create = reinterpret_cast<CreateFactory>(
                reinterpret_cast<void*>(GetProcAddress(dxgiModule_, "CreateDXGIFactory2")));
        if (!create || FAILED(create(0, IID_IDXGIFactory4, factory_.put())))
        {
            log("d3d12: CreateDXGIFactory2 failed");
            return;
        }
        {
            BOOL allowTearing = FALSE;
            ComPtr<IDXGIFactory5> factory5;
            HRESULT supported = factory_->QueryInterface(IID_IDXGIFactory5, factory5.put());
            if (SUCCEEDED(supported))
                supported = factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                        &allowTearing, sizeof(allowTearing));
            tearing_ = SUCCEEDED(supported) && allowTearing;
        }
        if (FAILED(factory_->EnumAdapterByLuid(device_->GetAdapterLuid(), IID_IDXGIAdapter3,
                    adapter_.put())))
            return;
        DXGI_ADAPTER_DESC adapterDesc = {};
        D3D12_FEATURE_DATA_ARCHITECTURE architecture = {};
        if (SUCCEEDED(adapter_->GetDesc(&adapterDesc)))
        {
            const bool unified = SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE,
                                         &architecture, sizeof(architecture))) &&
                                 architecture.UMA;
            memoryCapacity_ = adapterDesc.DedicatedVideoMemory;
            WideCharToMultiByte(CP_UTF8, 0, adapterDesc.Description, -1, caps_.deviceName,
                    sizeof(caps_.deviceName) - 1, nullptr, nullptr);
            snprintf(caps_.deviceVendor, sizeof(caps_.deviceVendor), "%s",
                    adapterDesc.VendorId == 0x10DE   ? "NVIDIA"
                    : adapterDesc.VendorId == 0x1002 ? "AMD"
                    : adapterDesc.VendorId == 0x8086 ? "Intel"
                    : adapterDesc.VendorId == 0x5143 ? "Qualcomm"
                    : adapterDesc.VendorId == 0x1414 ? "Microsoft"
                                                     : "");
            // The Microsoft Basic Render Driver.
            caps_.softwareDevice = adapterDesc.VendorId == 0x1414 && adapterDesc.DeviceId == 0x8C;
            if (unified) memoryCapacity_ += adapterDesc.SharedSystemMemory;
        }
        caps_.memoryBudget = true;
    }
#endif

    bool createQueryHeap(D3D12_QUERY_HEAP_TYPE type, ComPtr<ID3D12QueryHeap>* heap,
            ComPtr<ID3D12Resource>* data, const unsigned char** mapped)
    {
        D3D12_QUERY_HEAP_DESC desc = {};
        desc.Type = type;
        desc.Count = kPoolQueries;
        if (FAILED(device_->CreateQueryHeap(&desc, IID_ID3D12QueryHeap, heap->put()))) return false;
        if (!createResource(D3D12_HEAP_TYPE_READBACK, kPoolQueries * 8ull, D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_COPY_DEST, data))
            return false;
        void* pointer = nullptr;
        D3D12_RANGE range = { 0, kPoolQueries * 8ull };
        if (FAILED((*data)->Map(0, &range, &pointer))) return false;
        *mapped = static_cast<const unsigned char*>(pointer);
        return true;
    }

    bool createQueryObjects()
    {
        caps_.occlusionQueries = createQueryHeap(D3D12_QUERY_HEAP_TYPE_OCCLUSION, &occlusionHeap_,
                &occlusionData_, &occlusionMapped_);
        UINT64 frequency = 0;
        if (SUCCEEDED(queue_->GetTimestampFrequency(&frequency)) && frequency != 0)
        {
            timestampFrequency_ = frequency;
            caps_.timerQueries = createQueryHeap(D3D12_QUERY_HEAP_TYPE_TIMESTAMP, &timeHeap_,
                    &timeData_, &timeMapped_);
        }
        return true;
    }

    bool createList(D3D12_COMMAND_LIST_TYPE type, ComPtr<ID3D12CommandAllocator>* allocator,
            ComPtr<ID3D12GraphicsCommandList>* list)
    {
        HRESULT result = S_OK;
        if (!*allocator)
        {
            result = device_->CreateCommandAllocator(type, IID_ID3D12CommandAllocator,
                    allocator->put());
            if (FAILED(result))
            {
                logResult("CreateCommandAllocator", result);
                return false;
            }
        }
        result = device_->CreateCommandList(0, type, allocator->get(), nullptr,
                IID_ID3D12GraphicsCommandList, list->put());
        if (FAILED(result))
        {
            logResult("CreateCommandList", result);
            return false;
        }
        return true;
    }

    void createNullDescriptors()
    {
        nullCbv_ = nullHeap_->GetCPUDescriptorHandleForHeapStart();
        for (std::uint32_t i = 0; i < kUniformSlots; ++i)
        {
            D3D12_CONSTANT_BUFFER_VIEW_DESC cbv = {};
            D3D12_CPU_DESCRIPTOR_HANDLE handle = nullCbv_;
            handle.ptr += static_cast<SIZE_T>(i) * viewSize_;
            device_->CreateConstantBufferView(&cbv, handle);
        }
        nullSrv_ = nullCbv_;
        nullSrv_.ptr += static_cast<SIZE_T>(kUniformSlots) * viewSize_;
        for (std::uint32_t i = 0; i < kTextureSlots; ++i)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Format = DXGI_FORMAT_R32_UINT;
            srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            D3D12_CPU_DESCRIPTOR_HANDLE handle = nullSrv_;
            handle.ptr += static_cast<SIZE_T>(i) * viewSize_;
            device_->CreateShaderResourceView(nullptr, &srv, handle);
        }
        nullUav_ = nullSrv_;
        nullUav_.ptr += static_cast<SIZE_T>(kTextureSlots) * viewSize_;
        for (std::uint32_t i = 0; i < kStorageBufferSlots + kStorageTextureSlots; ++i)
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
            uav.Format = DXGI_FORMAT_R32_UINT;
            uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            D3D12_CPU_DESCRIPTOR_HANDLE handle = nullUav_;
            handle.ptr += static_cast<SIZE_T>(i) * viewSize_;
            device_->CreateUnorderedAccessView(nullptr, nullptr, &uav, handle);
        }
    }

    bool createRootSignature()
    {
        D3D12_DESCRIPTOR_RANGE ranges[5] = {};
        const D3D12_DESCRIPTOR_RANGE_TYPE types[5] = { D3D12_DESCRIPTOR_RANGE_TYPE_CBV,
            D3D12_DESCRIPTOR_RANGE_TYPE_SRV, D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,
            D3D12_DESCRIPTOR_RANGE_TYPE_UAV, D3D12_DESCRIPTOR_RANGE_TYPE_UAV };
        const std::uint32_t counts[5] = { kUniformSlots, kTextureSlots, kTextureSlots,
            kStorageBufferSlots, kStorageTextureSlots };
        const std::uint32_t spaces[5] = { 0, 1, 1, 2, 3 };
        D3D12_ROOT_PARAMETER parameters[7] = {};
        const UINT parameterCount = shaderModel68_ ? kRootBase : kRootBase + 1;
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants.ShaderRegister = 0;
        parameters[0].Constants.RegisterSpace = kPushSpace;
        parameters[0].Constants.Num32BitValues = kPushDwords;
        parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        for (std::uint32_t i = 0; i < 5; ++i)
        {
            ranges[i].RangeType = types[i];
            ranges[i].NumDescriptors = counts[i];
            ranges[i].BaseShaderRegister = 0;
            ranges[i].RegisterSpace = spaces[i];
            ranges[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
            parameters[i + 1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[i + 1].DescriptorTable.NumDescriptorRanges = 1;
            parameters[i + 1].DescriptorTable.pDescriptorRanges = &ranges[i];
            parameters[i + 1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        }
        if (!shaderModel68_)
        {
            parameters[kRootBase].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            parameters[kRootBase].Constants.ShaderRegister = kBaseRegister;
            parameters[kRootBase].Constants.RegisterSpace = kPushSpace;
            parameters[kRootBase].Constants.Num32BitValues = 2;
            parameters[kRootBase].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        }
        D3D12_ROOT_SIGNATURE_DESC desc = {};
        desc.NumParameters = parameterCount;
        desc.pParameters = parameters;
        desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        ComPtr<ID3DBlob> blob;
        ComPtr<ID3DBlob> errors;
        HRESULT result = serialize_(&desc, D3D_ROOT_SIGNATURE_VERSION_1,
                reinterpret_cast<ID3DBlob**>(blob.put()),
                reinterpret_cast<ID3DBlob**>(errors.put()));
        if (FAILED(result))
        {
            logResult("D3D12SerializeRootSignature", result);
            if (errors) log(static_cast<const char*>(errors->GetBufferPointer()));
            return false;
        }
        result = device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                IID_ID3D12RootSignature, rootSignature_.put());
        if (FAILED(result))
        {
            logResult("CreateRootSignature", result);
            return false;
        }
        return true;
    }

    bool createResource(D3D12_HEAP_TYPE heapType, std::uint64_t size, D3D12_RESOURCE_FLAGS flags,
            D3D12_RESOURCE_STATES state, ComPtr<ID3D12Resource>* out)
    {
        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = heapType;
        heap.CreationNodeMask = 1;
        heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = size;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags = flags;
        const HRESULT result = device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                state, nullptr, IID_ID3D12Resource, out->put());
        if (FAILED(result))
        {
            logResult("CreateCommittedResource", result);
            return false;
        }
        return true;
    }

    bool createImage(DXGI_FORMAT format, std::uint32_t width, std::uint32_t height,
            D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, ComPtr<ID3D12Resource>* out)
    {
        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = 1;
        heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags = flags;
        D3D12_CLEAR_VALUE clear = {};
        clear.Format = format;
        const RenderPassDesc defaults;
        for (int i = 0; i < 4; ++i) clear.Color[i] = defaults.clearColor[i];
        clear.DepthStencil.Depth = defaults.clearDepth;
        clear.DepthStencil.Stencil = static_cast<UINT8>(defaults.clearStencil);
        const bool optimized = (flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                                D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) != 0;
        const HRESULT result = device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                state, optimized ? &clear : nullptr, IID_ID3D12Resource, out->put());
        if (FAILED(result))
        {
            logResult("CreateCommittedResource(image)", result);
            return false;
        }
        return true;
    }

#ifdef _WIN32
    bool createSwapchain(Window* window, std::uint32_t width, std::uint32_t height)
    {
        if (!factory_)
        {
            log("d3d12: no DXGI factory, the window cannot get a swapchain");
            return false;
        }
        UINT flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
        if (tearing_) flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        if (!window->swapChain)
        {
            DXGI_SWAP_CHAIN_DESC1 swapChainDesc = {};
            swapChainDesc.Width = width;
            swapChainDesc.Height = height;
            swapChainDesc.Format = kWindowFormat;
            swapChainDesc.Stereo = FALSE;
            swapChainDesc.SampleDesc.Count = 1;
            swapChainDesc.SampleDesc.Quality = 0;
            swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_SHADER_INPUT;
            swapChainDesc.BufferCount = kFrames;
            swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            swapChainDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            swapChainDesc.Flags = flags;
            swapChainDesc.Scaling = DXGI_SCALING_STRETCH;
            DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullscreenDesc = {};
            fullscreenDesc.Windowed = TRUE;
            ComPtr<IDXGISwapChain1> created;
            HRESULT result = factory_->CreateSwapChainForHwnd(queue_.get(),
                    static_cast<HWND>(platform_.window), &swapChainDesc, &fullscreenDesc, nullptr,
                    reinterpret_cast<IDXGISwapChain1**>(created.put()));
            if (FAILED(result))
            {
                logResult("CreateSwapChainForHwnd", result);
                return false;
            }
            factory_->MakeWindowAssociation(static_cast<HWND>(platform_.window),
                    DXGI_MWA_NO_ALT_ENTER);
            result = created->QueryInterface(IID_IDXGISwapChain3, window->swapChain.put());
            if (FAILED(result))
            {
                logResult("IDXGISwapChain3", result);
                return false;
            }
        }
        else
        {
            const HRESULT result =
                    window->swapChain->ResizeBuffers(kFrames, width, height, kWindowFormat, flags);
            if (FAILED(result))
            {
                logResult("ResizeBuffers", result);
                return false;
            }
        }
        const DXGI_COLOR_SPACE_TYPE colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        UINT colorSpaceSupport = 0;
        if (SUCCEEDED(window->swapChain->CheckColorSpaceSupport(colorSpace, &colorSpaceSupport)) &&
                (colorSpaceSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))
            window->swapChain->SetColorSpace1(colorSpace);
        for (std::uint32_t i = 0; i < kFrames; ++i)
        {
            const HRESULT result =
                    window->swapChain->GetBuffer(i, IID_ID3D12Resource, window->color[i].put());
            if (FAILED(result))
            {
                logResult("IDXGISwapChain::GetBuffer", result);
                return false;
            }
        }
        return true;
    }

    void presentWindow()
    {
        if (!window_.swapChain || !windowReady_) return;
        UINT flags = 0;
        if (!vsync_ && !mailbox_ && tearing_) flags = DXGI_PRESENT_ALLOW_TEARING;
        const HRESULT result = window_.swapChain->Present(vsync_ ? 1 : 0, flags);
        if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET)
        {
            lost_ = true;
            logResult("Present", result);
            if (device_) logResult("the device was removed", device_->GetDeviceRemovedReason());
        }
        else if (FAILED(result))
            logResult("Present", result);
    }
#endif

    bool rebuildWindow(std::uint32_t width, std::uint32_t height)
    {
        waitIdle();
        Window window;
        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = kFrames;
        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc = {};
        dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvDesc.NumDescriptors = 1;
        if (FAILED(device_->CreateDescriptorHeap(&rtvDesc, IID_ID3D12DescriptorHeap,
                    window.rtvHeap.put())) ||
                FAILED(device_->CreateDescriptorHeap(&dsvDesc, IID_ID3D12DescriptorHeap,
                        window.dsvHeap.put())))
        {
            log("d3d12: could not create the descriptor heaps of the window");
            return false;
        }
        window.rtv = window.rtvHeap->GetCPUDescriptorHandleForHeapStart();
        window.dsv = window.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        bool swapchain = false;
#ifdef _WIN32
        if (platform_.window)
        {
            swapchain = true;
            window.swapChain = window_.swapChain;
            for (std::uint32_t i = 0; i < kFrames; ++i) window_.color[i].reset();
            if (!createSwapchain(&window, width, height)) return false;
        }
#endif
        for (std::uint32_t i = 0; i < kFrames; ++i)
        {
            if (!swapchain && !createImage(kWindowFormat, width, height,
                                      D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                      D3D12_RESOURCE_STATE_COMMON, &window.color[i]))
            {
                log("d3d12: could not create the off-screen image");
                return false;
            }
            D3D12_CPU_DESCRIPTOR_HANDLE handle = window.rtv;
            handle.ptr += static_cast<SIZE_T>(i) * rtvSize_;
            device_->CreateRenderTargetView(window.color[i].get(), nullptr, handle);
        }
        if (!createImage(kDepthStencilFormat, width, height,
                    D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, D3D12_RESOURCE_STATE_COMMON,
                    &window.depth))
        {
            log("d3d12: could not create the depth buffer of the window");
            return false;
        }
        device_->CreateDepthStencilView(window.depth.get(), nullptr, window.dsv);
        window.width = width;
        window.height = height;
        window_ = window;
        windowIndex_ = 0;
        return true;
    }

    void bindNullUavTables(ID3D12GraphicsCommandList* list, ID3D12DescriptorHeap* heap,
            bool compute)
    {
        D3D12_GPU_DESCRIPTOR_HANDLE buffers = heap->GetGPUDescriptorHandleForHeapStart();
        D3D12_GPU_DESCRIPTOR_HANDLE images = buffers;
        images.ptr += static_cast<UINT64>(kStorageBufferSlots) * viewSize_;
        if (compute)
        {
            list->SetComputeRootDescriptorTable(kRootUavBuffers, buffers);
            list->SetComputeRootDescriptorTable(kRootUavTextures, images);
        }
        else
        {
            list->SetGraphicsRootDescriptorTable(kRootUavBuffers, buffers);
            list->SetGraphicsRootDescriptorTable(kRootUavTextures, images);
        }
    }

    Recording& r()
    {
        Recording* current = tlsRecording;
        return current && current->owner == this ? *current : main_;
    }

    static std::uint32_t queueIndex(Queue queue) { return static_cast<std::uint32_t>(queue); }

    Queue runQueue(Queue queue) const
    {
        if (queue == Queue::Compute && asyncQueue_[0]) return Queue::Compute;
        if (queue == Queue::Transfer && asyncQueue_[1]) return Queue::Transfer;
        return Queue::Graphics;
    }

    static D3D12_COMMAND_LIST_TYPE listType(Queue queue)
    {
        if (queue == Queue::Compute) return D3D12_COMMAND_LIST_TYPE_COMPUTE;
        if (queue == Queue::Transfer) return D3D12_COMMAND_LIST_TYPE_COPY;
        return D3D12_COMMAND_LIST_TYPE_DIRECT;
    }

    ID3D12CommandQueue* queueFor(Queue queue)
    {
        if (queue == Queue::Graphics) return queue_.get();
        return asyncQueue_[queueIndex(queue) - 1].get();
    }

    ID3D12Fence* fenceFor(Queue queue)
    {
        if (queue == Queue::Graphics) return fence_.get();
        return asyncFences_[queueIndex(queue) - 1].get();
    }

    std::uint64_t& valueFor(Queue queue)
    {
        if (queue == Queue::Graphics) return fenceValue_;
        return asyncValues_[queueIndex(queue) - 1];
    }

    ID3D12GraphicsCommandList* cmd(Recording& rec)
    {
        if (rec.commands_ || !rec.implicit) return rec.commands_;
        return openMainSegment();
    }

    ID3D12GraphicsCommandList* commands() { return cmd(r()); }

    bool onFrameThread() const { return frameThread_ == &tlsThreadMark; }

    bool onList(const char* message)
    {
        if (r().implicit) return false;
        log(message);
        return true;
    }

    static void resetBound(RecordingState& state)
    {
        state.textureDirty_ = true;
        state.texturesPipeline_ = PipelineHandle();
        state.rootSet_ = false;
        state.pushDirty_ = true;
        state.baseDirty_ = true;
        state.uniformDirty_ = true;
        state.vertexDirty_ = true;
        state.indexDirty_ = true;
        state.boundPipeline_ = PipelineHandle();
        state.computeRootSet_ = false;
        state.storageDirty_ = true;
        state.imageDirty_ = true;
        state.storageTablePipeline_ = PipelineHandle();
        state.imageTablePipeline_ = PipelineHandle();
    }

    Segment* pushSegment()
    {
        if (segmentCount_ >= kMaxSegments)
        {
            log("d3d12: too many command lists in this frame");
            return nullptr;
        }
        Segment& segment = segments_[segmentCount_++];
        segment = Segment();
        return &segment;
    }

    void openList(Recording& rec, ID3D12GraphicsCommandList* list,
            ID3D12CommandAllocator* allocator)
    {
        list->Reset(allocator, nullptr);
        if (rec.type != D3D12_COMMAND_LIST_TYPE_COPY)
        {
            ID3D12DescriptorHeap* heaps[] = { frames_[frameIndex_].viewHeap.get(),
                samplerHeap_.get() };
            list->SetDescriptorHeaps(2, heaps);
        }
        resetBound(rec);
    }

    ID3D12GraphicsCommandList* openMainSegment()
    {
        if (!frameOpen_) return nullptr;
        Frame& frame = frames_[frameIndex_];
        if (frame.usedMain == frame.mainLists.size())
        {
            ComPtr<ID3D12GraphicsCommandList> fresh;
            if (!createList(D3D12_COMMAND_LIST_TYPE_DIRECT, &frame.allocator, &fresh))
                return nullptr;
            fresh->Close();
            frame.mainLists.push_back(fresh);
        }
        Segment* segment = pushSegment();
        if (!segment) return nullptr;
        ID3D12GraphicsCommandList* list = frame.mainLists[frame.usedMain++].get();
        openList(main_, list, frame.allocator.get());
        segment->commands = list;
        segment->waitCount = mainWaitCount_;
        for (std::uint32_t i = 0; i < mainWaitCount_; ++i) segment->waits[i] = mainWaits_[i];
        mainWaitCount_ = 0;
        main_.commands_ = list;
        main_.segment = segmentCount_ - 1;
        lastMainSegment_ = main_.segment;
        return list;
    }

    void closeMainSegment()
    {
        if (!main_.commands_) return;
        settleRecording(main_);
        main_.commands_->Close();
        segments_[main_.segment].closed = true;
        main_.commands_ = nullptr;
    }

    static std::uint64_t trackKey(const ID3D12Resource* resource, UINT subresource)
    {
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(resource)) |
               (static_cast<std::uint64_t>(subresource) << 47);
    }

    StateRef trackedState(Recording& rec, ID3D12Resource* resource, UINT subresource, bool buffer)
    {
        TrackedState& entry = rec.tracked_[trackKey(resource, subresource)];
        if (!entry.resource)
        {
            entry.resource = resource;
            entry.subresource = subresource;
            entry.buffer = buffer;
        }
        StateRef ref;
        ref.state = &entry.state;
        ref.promoted = &entry.promoted;
        return ref;
    }

    StateRef imageState(Recording& rec, D3D12Image* image, UINT subresource)
    {
        if (!listsOpen_)
        {
            if (!image->touched)
            {
                image->touched = true;
                touchedImages_.push_back(image->self);
            }
            StateRef ref;
            ref.state = &image->states[subresource];
            return ref;
        }
        return trackedState(rec, image->resource.get(), subresource, false);
    }

    StateRef bufferState(Recording& rec, D3D12Buffer* buffer, bool global)
    {
        if (global || !listsOpen_)
        {
            StateRef ref;
            ref.state = &buffer->state;
            return ref;
        }
        return trackedState(rec, buffer->resource.get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                true);
    }

    static bool promotable(D3D12_RESOURCE_STATES next, bool buffer)
    {
        if (next == D3D12_RESOURCE_STATE_COPY_DEST) return true;
        const UINT reads = buffer ? kPromotedBufferReads : kPromotedTextureReads;
        const UINT bits = static_cast<UINT>(next);
        return bits != 0 && (bits & ~reads) == 0;
    }

    static bool decaysAtEnd(const Recording& rec, const TrackedState& tracked)
    {
        if (!tracked.promoted) return false;
        if (rec.type == D3D12_COMMAND_LIST_TYPE_COPY || tracked.buffer) return true;
        return (static_cast<UINT>(tracked.state) & ~kPromotedBufferReads) == 0;
    }

    static D3D12_RESOURCE_STATES fitState(const Recording& rec, D3D12_RESOURCE_STATES next)
    {
        if (rec.type == D3D12_COMMAND_LIST_TYPE_COMPUTE)
        {
            const UINT bits = static_cast<UINT>(next) &
                              ~static_cast<UINT>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            return bits ? static_cast<D3D12_RESOURCE_STATES>(bits)
                        : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        }
        if (rec.type == D3D12_COMMAND_LIST_TYPE_COPY && next != D3D12_RESOURCE_STATE_COPY_SOURCE &&
                next != D3D12_RESOURCE_STATE_COPY_DEST)
            return D3D12_RESOURCE_STATE_COMMON;
        return next;
    }

    void settleRecording(Recording& rec)
    {
        ID3D12GraphicsCommandList* list = rec.commands_;
        if (!list) return;
        if (!rec.computeWrites_.empty() && rec.type != D3D12_COMMAND_LIST_TYPE_COPY)
            uavBarrier(list);
        rec.computeWrites_.clear();
        rec.computeReads_.clear();
        rec.barriers_.clear();
        bool decays = false;
        for (auto entry = rec.tracked_.begin(); entry != rec.tracked_.end(); ++entry)
        {
            const TrackedState& tracked = entry->value;
            if (tracked.state == D3D12_RESOURCE_STATE_COMMON) continue;
            if (decaysAtEnd(rec, tracked))
            {
                decays = true;
                continue;
            }
            D3D12_RESOURCE_BARRIER barrier = {};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = tracked.resource;
            barrier.Transition.StateBefore = tracked.state;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
            barrier.Transition.Subresource = tracked.subresource;
            rec.barriers_.push_back(barrier);
        }
        rec.tracked_.clear();
        if (!rec.barriers_.empty())
            list->ResourceBarrier(static_cast<UINT>(rec.barriers_.size()), rec.barriers_.data());
        if (decays) segments_[rec.segment].decays = true;
    }

    void settleGlobals(ID3D12GraphicsCommandList* list)
    {
        ct::Vector<D3D12_RESOURCE_BARRIER>& barriers = main_.barriers_;
        barriers.clear();
        for (std::size_t k = 0; k < touchedImages_.size(); ++k)
        {
            D3D12Image* image = images_.get(touchedImages_[k]);
            if (!image) continue;
            image->touched = false;
            for (std::size_t i = 0; i < image->states.size(); ++i)
            {
                if (image->states[i] == D3D12_RESOURCE_STATE_COMMON) continue;
                D3D12_RESOURCE_BARRIER barrier = {};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition.pResource = image->resource.get();
                barrier.Transition.StateBefore = image->states[i];
                barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                barrier.Transition.Subresource = static_cast<UINT>(i);
                barriers.push_back(barrier);
                image->states[i] = D3D12_RESOURCE_STATE_COMMON;
            }
        }
        touchedImages_.clear();
        for (std::size_t k = 0; k < touchedBuffers_.size(); ++k)
        {
            D3D12Buffer* buffer = buffers_.get(touchedBuffers_[k]);
            if (!buffer || buffer->state == D3D12_RESOURCE_STATE_COMMON) continue;
            D3D12_RESOURCE_BARRIER barrier = {};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = buffer->resource.get();
            barrier.Transition.StateBefore = buffer->state;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barriers.push_back(barrier);
            buffer->state = D3D12_RESOURCE_STATE_COMMON;
        }
        if (!barriers.empty())
            list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
        resetTouchedBuffers();
    }

    Recording* takeList(Queue queue)
    {
        Frame& frame = frames_[frameIndex_];
        for (std::size_t i = frame.usedLists; i < frame.lists.size(); ++i)
        {
            if (frame.lists[i]->queue != queue) continue;
            Recording* found = frame.lists[i];
            frame.lists[i] = frame.lists[frame.usedLists];
            frame.lists[frame.usedLists++] = found;
            return found;
        }
        Recording* list = new Recording();
        list->owner = this;
        list->queue = queue;
        list->type = listType(runQueue(queue));
        if (!createList(list->type, &list->allocator, &list->list))
        {
            delete list;
            return nullptr;
        }
        list->list->Close();
        frame.lists.push_back(list);
        const std::size_t last = frame.lists.size() - 1;
        frame.lists[last] = frame.lists[frame.usedLists];
        frame.lists[frame.usedLists++] = list;
        return list;
    }

    void resetLists(Frame& frame)
    {
        for (std::size_t i = 0; i < frame.usedLists; ++i)
        {
            Recording& list = *frame.lists[i];
            list.allocator->Reset();
            list.clearState();
            list.commands_ = nullptr;
            list.users.store(0);
            list.epoch = 0;
        }
        frame.usedLists = 0;
    }

    void destroyLists(Frame& frame)
    {
        for (std::size_t i = 0; i < frame.lists.size(); ++i) delete frame.lists[i];
        frame.lists.clear();
        frame.usedLists = 0;
    }

    CommandListHandle createCommandList(Queue queue) override
    {
        if (!caps_.commandLists || !frameOpen_ || main_.passActive_ || main_.computeActive_ ||
                !onFrameThread())
        {
            log("d3d12: createCommandList: not supported, no frame in progress, not the thread "
                "of beginFrame, or a pass of the frame's list is open");
            return CommandListHandle();
        }
        if (segmentCount_ + 2 > kMaxSegments)
        {
            log("d3d12: createCommandList: too many command lists in this frame");
            return CommandListHandle();
        }
        if (!listsOpen_)
        {
            ID3D12GraphicsCommandList* first = cmd(main_);
            if (!first)
            {
                log("d3d12: createCommandList: could not open the frame list");
                return CommandListHandle();
            }
            settleGlobals(first);
            listsOpen_ = true;
        }
        Recording* list = takeList(queue);
        if (!list) return CommandListHandle();
        closeMainSegment();
        Segment* segment = pushSegment();
        if (!segment) return CommandListHandle();
        segment->list = list;
        segment->queue = runQueue(queue);
        if (segment->queue != Queue::Graphics && lastMainSegment_ < segmentCount_ - 1)
            segment->waits[segment->waitCount++] = lastMainSegment_;
        list->segment = segmentCount_ - 1;
        list->epoch = listEpoch_;
        openList(*list, list->list.get(), list->allocator.get());
        list->commands_ = list->list.get();
        CommandListHandle handle;
        handle.id = ((listEpoch_ & 0xFFFFFFu) << 8) | segmentCount_;
        return handle;
    }

    Recording* listOf(CommandListHandle handle)
    {
        const std::uint32_t index = (handle.id & 0xFFu) - 1;
        if (!handle.valid() || (handle.id >> 8) != (listEpoch_ & 0xFFFFFFu) ||
                index >= segmentCount_ || !segments_[index].list)
            return nullptr;
        return segments_[index].list;
    }

    void setCommandList(CommandListHandle handle) override
    {
        Recording* list = handle.valid() ? listOf(handle) : nullptr;
        if (handle.valid() && !list)
        {
            log("d3d12: setCommandList: not a list of this frame");
            return;
        }
        if (list == tlsRecording && list) return;
        releaseList();
        if (!list) return;
        if (list->users.fetch_add(1) != 0)
        {
            list->users.fetch_sub(1);
            log("d3d12: setCommandList: another thread is recording into this list");
            return;
        }
        tlsRecording = list;
        tlsEpoch = list->epoch;
    }

    void releaseList()
    {
        Recording* const list = tlsRecording;
        tlsRecording = nullptr;
        if (list && list->owner == this && list->epoch == tlsEpoch) list->users.fetch_sub(1);
    }

    void waitCommandList(CommandListHandle other) override
    {
        Recording* target = listOf(other);
        Recording& rec = r();
        const std::uint32_t before = rec.implicit ? segmentCount_ : rec.segment;
        std::uint32_t* count = rec.implicit ? &mainWaitCount_ : &segments_[rec.segment].waitCount;
        if (!target || target->segment >= before || *count >= kMaxListWaits ||
                (rec.implicit && (rec.passActive_ || rec.computeActive_ ||
                                         segmentCount_ + 2 > kMaxSegments)))
        {
            log("d3d12: waitCommandList: not a list created before this one, too many waits, or "
                "a pass is open");
            return;
        }
        if (rec.implicit && !onFrameThread())
        {
            log("d3d12: waitCommandList: a thread without a list must be the thread of "
                "beginFrame");
            return;
        }
        if (rec.implicit)
        {
            closeMainSegment();
            mainWaits_[mainWaitCount_++] = target->segment;
        }
        else
            segments_[rec.segment].waits[(*count)++] = target->segment;
    }

    void submitSegments()
    {
        Recording* const previous = tlsRecording;
        for (std::uint32_t i = 0; i < segmentCount_; ++i)
        {
            Segment& segment = segments_[i];
            if (segment.list)
            {
                Recording& rec = *segment.list;
                if (rec.users.load() != 0)
                    log("d3d12: endFrame: a thread still records into a command list; call "
                        "setCommandList(CommandListHandle()) when it is done");
                tlsRecording = &rec;
                if (rec.passActive_ || rec.computeActive_)
                {
                    log("d3d12: endFrame: a pass of a command list is still open");
                    endRenderPass();
                    endComputePass();
                }
                settleRecording(rec);
                segment.commands = rec.list.get();
                rec.commands_ = nullptr;
            }
            if (!segment.closed) segment.commands->Close();
        }
        tlsRecording = previous;
        main_.commands_ = nullptr;

        bool asyncUsed[2] = {};
        for (std::uint32_t start = 0; start < segmentCount_;)
        {
            const Queue queue = segments_[start].queue;
            std::uint32_t end = start + 1;
            while (end < segmentCount_ && !segments_[end - 1].decays &&
                    segments_[end].queue == queue && segments_[end].waitCount == 0)
                ++end;
            const bool lastBatch = end == segmentCount_;
            ID3D12CommandQueue* target = queueFor(queue);
            const Segment& first = segments_[start];
            for (std::uint32_t w = 0; w < first.waitCount; ++w)
            {
                const Segment& waited = segments_[first.waits[w]];
                if (waited.queue == queue) continue;
                target->Wait(fenceFor(waited.queue), waited.value);
            }
            if (lastBatch)
                for (int a = 0; a < 2; ++a)
                    if (asyncUsed[a] && queue != static_cast<Queue>(a + 1))
                        target->Wait(asyncFences_[a].get(), asyncValues_[a]);
            ID3D12CommandList* lists[kMaxSegments];
            std::uint32_t listCount = 0;
            for (std::uint32_t i = start; i < end; ++i) lists[listCount++] = segments_[i].commands;
            target->ExecuteCommandLists(listCount, lists);
            const std::uint64_t value = ++valueFor(queue);
            target->Signal(fenceFor(queue), value);
            for (std::uint32_t i = start; i < end; ++i) segments_[i].value = value;
            if (queue != Queue::Graphics) asyncUsed[queueIndex(queue) - 1] = true;
            start = end;
        }
        frames_[frameIndex_].fenceValue = fenceValue_;
        segmentCount_ = 0;
        listsOpen_ = false;
        ++listEpoch_;
        checkDevice();
    }

    void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
            D3D12_RESOURCE_STATES* state, D3D12_RESOURCE_STATES next)
    {
        if (*state == next) return;
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        barrier.Transition.pResource = resource;
        barrier.Transition.StateBefore = *state;
        barrier.Transition.StateAfter = next;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        list->ResourceBarrier(1, &barrier);
        *state = next;
    }

    void transitionBuffer(ID3D12GraphicsCommandList* list, D3D12Buffer* buffer,
            D3D12_RESOURCE_STATES next, bool global = false)
    {
        Recording& rec = r();
        next = fitState(rec, next);
        const StateRef ref = bufferState(rec, buffer, global);
        if (*ref.state == next) return;
        if (*ref.state == D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER ||
                *ref.state == D3D12_RESOURCE_STATE_INDEX_BUFFER)
        {
            rec.vertexDirty_ = true;
            rec.indexDirty_ = true;
            rec.uniformDirty_ = true;
        }
        if (ref.promoted && *ref.state == D3D12_RESOURCE_STATE_COMMON && promotable(next, true))
        {
            *ref.state = next;
            *ref.promoted = true;
        }
        else
        {
            transition(list, buffer->resource.get(), ref.state, next);
            if (ref.promoted) *ref.promoted = false;
        }
        if ((global || !listsOpen_) && !buffer->touched)
        {
            buffer->touched = true;
            touchedBuffers_.push_back(buffer->self);
        }
    }

    void resetTouchedBuffers()
    {
        for (std::size_t i = 0; i < touchedBuffers_.size(); ++i)
        {
            D3D12Buffer* buffer = buffers_.get(touchedBuffers_[i]);
            if (!buffer) continue;
            buffer->state = D3D12_RESOURCE_STATE_COMMON;
            buffer->touched = false;
        }
        touchedBuffers_.clear();
    }

    void waitFence(std::uint64_t value)
    {
        if (value == 0 || fence_->GetCompletedValue() >= value) return;
        fence_->SetEventOnCompletion(value, nullptr);
    }

    void waitIdle()
    {
        queue_->Signal(fence_.get(), ++fenceValue_);
        waitFence(fenceValue_);
    }

    template<typename T>
    void retire(const ComPtr<T>& object)
    {
        Retired entry;
        entry.object = ComPtr<IUnknown>(static_cast<IUnknown*>(object.get()));
        entry.fenceValue = frameOpen_ ? kPendingFence : fenceValue_ + 1;
        SharedLock guard(retireMutex_, listsOpen_);
        retired_.push_back(entry);
    }

    void stampPending()
    {
        for (std::size_t i = 0; i < retired_.size(); ++i)
            if (retired_[i].fenceValue == kPendingFence) retired_[i].fenceValue = fenceValue_;
        for (std::uint32_t i = 0; i < pendingReadbacks_.size(); ++i)
        {
            D3D12Readback* readback = readbacks_.get(pendingReadbacks_[i]);
            if (readback) readback->fenceValue = fenceValue_;
        }
        pendingReadbacks_.clear();
        for (std::size_t i = 0; i < queryResolves_.size(); ++i)
        {
            D3D12Query* query = queries_.get(queryResolves_[i].query);
            if (query && query->fence[queryResolves_[i].slot] == kPendingFence)
                query->fence[queryResolves_[i].slot] = fenceValue_;
        }
        queryResolves_.clear();
    }

    void collectRetired()
    {
        const std::uint64_t completed = fence_->GetCompletedValue();
        std::size_t kept = 0;
        for (std::size_t i = 0; i < retired_.size(); ++i)
        {
            if (retired_[i].fenceValue > completed)
            {
                if (kept != i) retired_[kept] = retired_[i];
                ++kept;
            }
        }
        while (retired_.size() > kept) retired_.pop_back();
    }

    ID3D12GraphicsCommandList* beginImmediate()
    {
        if (frameOpen_) return commands();
        immediateAllocator_->Reset();
        immediateList_->Reset(immediateAllocator_.get(), nullptr);
        return immediateList_.get();
    }

    bool endImmediate()
    {
        if (frameOpen_) return flushFrame();
        immediateList_->Close();
        ID3D12CommandList* lists[] = { immediateList_.get() };
        queue_->ExecuteCommandLists(1, lists);
        waitIdle();
        resetTouchedBuffers();
        return true;
    }

    bool flushFrame()
    {
        Frame& frame = frames_[frameIndex_];
        Recording* const current = tlsRecording;
        tlsRecording = nullptr;
        ID3D12GraphicsCommandList* list = cmd(main_);
        if (list) recordQueryResolves(list);
        if (listsOpen_) settleRecording(main_);
        tlsRecording = current;
        submitSegments();
        waitIdle();
        frame.fenceValue = fenceValue_;
        stampPending();
        resetTouchedBuffers();
        frame.allocator->Reset();
        resetLists(frame);
        frame.usedMain = 0;
        segmentCount_ = 0;
        mainWaitCount_ = 0;
        lastMainSegment_ = kMaxSegments;
        listsOpen_ = false;
        resetBound(main_);
        tlsRecording = nullptr;
        return true;
    }

    bool uploadNow(D3D12Buffer* buffer, std::uint32_t offset, const void* data, std::uint32_t size)
    {
        ComPtr<ID3D12Resource> staging;
        if (!createResource(D3D12_HEAP_TYPE_UPLOAD, size, D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_GENERIC_READ, &staging))
            return false;
        void* mapped = nullptr;
        D3D12_RANGE none = { 0, 0 };
        if (FAILED(staging->Map(0, &none, &mapped))) return false;
        memcpy(mapped, data, size);
        staging->Unmap(0, nullptr);

        immediateAllocator_->Reset();
        immediateList_->Reset(immediateAllocator_.get(), nullptr);
        transitionBuffer(immediateList_.get(), buffer, D3D12_RESOURCE_STATE_COPY_DEST, true);
        immediateList_->CopyBufferRegion(buffer->resource.get(), offset, staging.get(), 0, size);
        immediateList_->Close();
        ID3D12CommandList* lists[] = { immediateList_.get() };
        queue_->ExecuteCommandLists(1, lists);
        waitIdle();
        if (frameOpen_) buffer->state = D3D12_RESOURCE_STATE_COMMON;
        else
            resetTouchedBuffers();
        return true;
    }

    void* allocateUpload(std::uint32_t size, std::uint64_t* ringOffset)
    {
        Frame& frame = frames_[frameIndex_];
        SharedLock guard(uploadMutex_, listsOpen_);
        const std::uint64_t start = alignUp(frame.uploadUsed, 16);
        if (start + size > kUploadRingBytes) return nullptr;
        frame.uploadUsed = start + size;
        *ringOffset = start;
        return frame.uploadMapped + start;
    }

    void writeBuffer(D3D12Buffer* buffer, std::uint32_t offset, const void* data,
            std::uint32_t size)
    {
        if (!frameOpen_)
        {
            if (!uploadNow(buffer, offset, data, size)) log("d3d12: updateBuffer failed");
            return;
        }
        std::uint64_t ringOffset = 0;
        void* destination = allocateUpload(size, &ringOffset);
        if (destination)
        {
            memcpy(destination, data, size);
            recordUpload(buffer, offset, size, ringOffset);
            return;
        }
        beginOperation();
        ID3D12Resource* staging = nullptr;
        unsigned char* mapped = nullptr;
        std::uint64_t stagingOffset = 0;
        if (allocateStaging(size, 16, &staging, &mapped, &stagingOffset))
        {
            memcpy(mapped, data, size);
            ID3D12GraphicsCommandList* list = operationList();
            transitionBuffer(list, buffer, D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyBufferRegion(buffer->resource.get(), offset, staging, stagingOffset, size);
        }
        endOperation();
    }

    void recordUpload(D3D12Buffer* buffer, std::uint32_t offset, std::uint32_t size,
            std::uint64_t ringOffset)
    {
        ID3D12GraphicsCommandList* list = commands();
        transitionBuffer(list, buffer, D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyBufferRegion(buffer->resource.get(), offset, frames_[frameIndex_].upload.get(),
                ringOffset, size);
    }

    static bool sameTargets(const TargetFormats& a, const TargetFormats& b)
    {
        if (a.window != b.window) return false;
        if (a.window) return true;
        if (a.colorCount != b.colorCount || a.depth != b.depth || a.samples != b.samples)
            return false;
        for (std::uint32_t i = 0; i < a.colorCount; ++i)
            if (a.colors[i] != b.colors[i]) return false;
        return true;
    }

    bool prepareDraw(bool indexed, std::uint64_t vertexEnd, std::uint32_t instanceCount,
            std::int32_t baseVertex, std::uint32_t firstInstance)
    {
        const D3D12Pipeline* pipeline = pipelines_.get(handleCast<PipelineSlot>(r().pipeline_));
        if (r().passSkipped_) return false;
        if (!r().passActive_ || !pipeline || pipeline->compute || instanceCount == 0)
        {
            log("d3d12: draw: no active render pass, no pipeline bound in this pass or no "
                "instances");
            return false;
        }
        if (!sameTargets(pipeline->targets, r().passFormats_))
        {
            log("d3d12: draw: the pipeline was created for different render targets than this "
                "pass");
            return false;
        }
        for (std::uint32_t i = 0; i < pipeline->vertexBufferCount; ++i)
        {
            const D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(r().vertexBuffers_[i]));
            if (!buffer ||
                    (buffer->usage != BufferUsage::Vertex && buffer->usage != BufferUsage::Storage))
            {
                log("d3d12: draw: a vertex buffer the pipeline needs is not bound");
                return false;
            }
            const std::uint64_t count =
                    pipeline->steps[i] == VertexStep::Instance
                            ? static_cast<std::uint64_t>(firstInstance) + instanceCount
                            : vertexEnd;
            if (r().vertexOffsets_[i] + count * pipeline->strides[i] > buffer->size)
            {
                log("d3d12: draw: vertex or instance range is outside the vertex buffer");
                return false;
            }
        }
        ID3D12GraphicsCommandList* list = commands();
        if (!r().rootSet_)
        {
            list->SetGraphicsRootSignature(rootSignature_.get());
            bindNullUavTables(list, frames_[frameIndex_].viewHeap.get(), false);
            r().rootSet_ = true;
            r().pushDirty_ = true;
            r().baseDirty_ = true;
            r().uniformDirty_ = true;
            r().textureDirty_ = true;
            r().storageDirty_ = true;
        }
        if (r().boundPipeline_ != r().pipeline_)
        {
            list->SetPipelineState(pipeline->state.get());
            list->IASetPrimitiveTopology(pipeline->topology);
            r().boundPipeline_ = r().pipeline_;
        }
        if (r().vertexDirty_ && pipeline->vertexBufferCount > 0)
        {
            D3D12_VERTEX_BUFFER_VIEW views[PipelineDesc::kMaxVertexBuffers] = {};
            for (std::uint32_t i = 0; i < pipeline->vertexBufferCount; ++i)
            {
                D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(r().vertexBuffers_[i]));
                transitionBuffer(list, buffer, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
                views[i].BufferLocation = buffer->address + r().vertexOffsets_[i];
                views[i].SizeInBytes = buffer->size - r().vertexOffsets_[i];
                views[i].StrideInBytes = pipeline->strides[i];
            }
            list->IASetVertexBuffers(0, pipeline->vertexBufferCount, views);
            r().vertexDirty_ = false;
        }
        if (indexed && r().indexDirty_)
        {
            D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(r().indexBuffer_));
            if (!buffer)
            {
                log("d3d12: drawIndexed without an index buffer");
                return false;
            }
            transitionBuffer(list, buffer, D3D12_RESOURCE_STATE_INDEX_BUFFER);
            D3D12_INDEX_BUFFER_VIEW view = {};
            view.BufferLocation = buffer->address;
            view.SizeInBytes = buffer->size;
            view.Format = buffer->indexFormat == IndexFormat::UInt32 ? DXGI_FORMAT_R32_UINT
                                                                     : DXGI_FORMAT_R16_UINT;
            list->IASetIndexBuffer(&view);
            r().indexDirty_ = false;
        }
        if (r().pushDirty_)
        {
            list->SetGraphicsRoot32BitConstants(kRootPush, kPushDwords, r().push_, 0);
            r().pushDirty_ = false;
        }
        if (!shaderModel68_ && (r().baseDirty_ || r().baseVertex_ != baseVertex ||
                                       r().baseInstance_ != firstInstance))
        {
            const std::uint32_t values[2] = { static_cast<std::uint32_t>(baseVertex),
                firstInstance };
            list->SetGraphicsRoot32BitConstants(kRootBase, 2, values, 0);
            r().baseVertex_ = baseVertex;
            r().baseInstance_ = firstInstance;
            r().baseDirty_ = false;
        }
        if (r().uniformDirty_ && !flushUniforms(list, false)) return false;
        if (pipeline->textureCount > 0 && !flushTextures(list, pipeline, false)) return false;
        for (std::uint32_t i = 0; i < pipeline->storageCount; ++i)
            if (!(pipeline->storageReadOnly & (1u << pipeline->storageSlots[i])))
                r().storageUsedInPass_ = true;
        if (pipeline->storageCount > 0 && !flushStorage(list, pipeline, false)) return false;
        return true;
    }

    bool flushUniforms(ID3D12GraphicsCommandList* list, bool compute)
    {
        D3D12_CPU_DESCRIPTOR_HANDLE cpu;
        D3D12_GPU_DESCRIPTOR_HANDLE gpu;
        if (!allocateFrameViews(kUniformSlots, &cpu, &gpu)) return false;
        device_->CopyDescriptorsSimple(kUniformSlots, cpu, nullCbv_,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for (std::uint32_t i = 0; i < kUniformSlots; ++i)
        {
            D3D12Buffer* buffer = buffers_.get(handleCast<BufferSlot>(r().uniforms_[i].buffer));
            if (!buffer) continue;
            transitionBuffer(list, buffer, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
            D3D12_CONSTANT_BUFFER_VIEW_DESC view = {};
            view.BufferLocation = buffer->address + r().uniforms_[i].offset;
            view.SizeInBytes = static_cast<UINT>(alignUp(r().uniforms_[i].size, 256));
            D3D12_CPU_DESCRIPTOR_HANDLE target = cpu;
            target.ptr += static_cast<SIZE_T>(i) * viewSize_;
            device_->CreateConstantBufferView(&view, target);
        }
        if (compute) list->SetComputeRootDescriptorTable(kRootUniforms, gpu);
        else
            list->SetGraphicsRootDescriptorTable(kRootUniforms, gpu);
        r().uniformDirty_ = false;
        return true;
    }

    void (*log_)(const char*) = nullptr;
    D3D12Platform platform_;
    bool havePlatform_ = false;
    Caps caps_;
    bool asyncQueues_ = false;

    void* module_ = nullptr;
    PFN_D3D12_CREATE_DEVICE createDevice_ = nullptr;
    PFN_D3D12_SERIALIZE_ROOT_SIGNATURE serialize_ = nullptr;
    ShaderCompiler compiler_;
    BlobCache blobs_;

    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12Fence> fence_;
    std::uint64_t fenceValue_ = 0;
    ComPtr<ID3D12CommandQueue> asyncQueue_[2];
    ComPtr<ID3D12Fence> asyncFences_[2];
    std::uint64_t asyncValues_[2] = {};
    ComPtr<ID3D12RootSignature> rootSignature_;
    ComPtr<ID3D12DescriptorHeap> nullHeap_;
    D3D12_CPU_DESCRIPTOR_HANDLE nullCbv_ = {};
    D3D12_CPU_DESCRIPTOR_HANDLE nullSrv_ = {};
    D3D12_CPU_DESCRIPTOR_HANDLE nullUav_ = {};
    UINT rtvSize_ = 0;
    UINT viewSize_ = 0;

    Frame frames_[kFrames];
    std::uint32_t frameIndex_ = 0;
    bool frameOpen_ = false;
    bool framePending_ = false;
    ComPtr<ID3D12CommandAllocator> immediateAllocator_;
    ComPtr<ID3D12GraphicsCommandList> immediateList_;
    ct::Vector<Retired> retired_;
    ct::Vector<BufferSlot> touchedBuffers_;
    ct::Vector<ct::Handle32<D3D12Image>> touchedImages_;

    Recording main_;
    Segment segments_[kMaxSegments];
    std::uint32_t segmentCount_ = 0;
    std::uint32_t mainWaits_[kMaxListWaits] = {};
    std::uint32_t mainWaitCount_ = 0;
    std::uint32_t lastMainSegment_ = kMaxSegments;
    std::uint32_t listEpoch_ = 1;
    bool listsOpen_ = false;
    const char* frameThread_ = nullptr;
    ct::Mutex viewMutex_;
    ct::Mutex uploadMutex_;
    ct::Mutex samplerMutex_;
    ct::Mutex createMutex_;
    ct::Mutex retireMutex_;
    std::uint64_t memoryOwn_ = 0;
    bool lost_ = false;
#ifdef _WIN32
    ComPtr<IDXGIFactory4> factory_;
    ComPtr<IDXGIAdapter3> adapter_;
    HMODULE dxgiModule_ = nullptr;
    std::uint64_t memoryCapacity_ = 0;
    bool tearing_ = false;
    bool vsync_ = true;
    bool mailbox_ = false;
#endif

    Window window_;
    std::uint32_t windowIndex_ = 0;

    ct::SlotMap32<D3D12Buffer> buffers_;
    ct::SlotMap32<D3D12Shader> shaders_;
    ct::SlotMap32<D3D12Pipeline> pipelines_;
    ct::SlotMap32<D3D12Image> images_;
    ct::SlotMap32<D3D12Texture> textures_;
    ct::SlotMap32<D3D12Sampler> samplers_;
    ct::SlotMap32<D3D12Readback> readbacks_;
    ct::Vector<ReadbackSlot> pendingReadbacks_;

    DescriptorAllocator srvAllocator_;
    DescriptorAllocator rtvAllocator_;
    DescriptorAllocator dsvAllocator_;
    DescriptorAllocator samplerAllocator_;
    ct::Vector<D3D12_CPU_DESCRIPTOR_HANDLE> samplerHandles_;
    ct::Vector<std::uint32_t> freeSamplerIds_;
    ComPtr<ID3D12DescriptorHeap> samplerHeap_;
    D3D12_CPU_DESCRIPTOR_HANDLE samplerCpu_ = {};
    D3D12_GPU_DESCRIPTOR_HANDLE samplerGpu_ = {};
    UINT samplerSize_ = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE nullSampler_ = {};
    ct::Vector<SamplerTable> samplerTables_;
    std::uint64_t frameCounter_ = 0;
    SamplerHandle mipSampler_;
    ComPtr<ID3D12PipelineState> mipPipelines_[3];
    ComPtr<ID3D12PipelineState> depthResolvePipelines_[2];
    ComPtr<ID3D12CommandSignature> dispatchSignature_;
    ct::Vector<DrawSignature> drawSignatures_;

    ct::SlotMap32<D3D12Query> queries_;
    ComPtr<ID3D12QueryHeap> occlusionHeap_;
    ComPtr<ID3D12QueryHeap> timeHeap_;
    ComPtr<ID3D12Resource> occlusionData_;
    ComPtr<ID3D12Resource> timeData_;
    const unsigned char* occlusionMapped_ = nullptr;
    const unsigned char* timeMapped_ = nullptr;
    ct::Vector<std::uint32_t> freeOcclusion_;
    ct::Vector<std::uint32_t> freeTime_;
    std::uint32_t occlusionTop_ = 0;
    std::uint32_t timeTop_ = 0;
    std::uint64_t querySequence_ = 0;
    std::uint64_t timestampFrequency_ = 1;
    ct::Vector<QueryResolve> queryResolves_;

    ComPtr<ID3D12DescriptorHeap> immediateHeap_;
    std::uint32_t immediateUsed_ = kNullUavViews;
    bool windowReady_ = false;
    std::uint32_t failedWidth_ = 0;
    std::uint32_t failedHeight_ = 0;
    bool shaderModel68_ = false;
};

} // namespace

Driver* createD3D12Driver(const DriverDesc& desc, DriverError* error)
{
    D3D12Driver* driver = new D3D12Driver(desc);
    DriverError result = DriverError::None;
    if (!driver->init(&result))
    {
        delete driver;
        if (error) *error = result;
        return nullptr;
    }
    if (error) *error = DriverError::None;
    return driver;
}

} // namespace prisma
