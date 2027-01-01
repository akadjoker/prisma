#pragma once

#include "prisma/rhi/Caps.h"
#include "prisma/rhi/Types.h"

namespace prisma
{

class Driver
{
public:
    virtual ~Driver() = default;

    virtual DriverType type() const = 0;
    virtual const Caps& caps() const = 0;

    virtual BufferHandle createBuffer(const BufferDesc& desc) = 0;
    virtual ShaderHandle createShader(const ShaderDesc& desc) = 0;
    virtual PipelineHandle createPipeline(const PipelineDesc& desc) = 0;
    // Like createPipeline, but may return while the pipeline is still being built: bind it only
    // once pipelineStatus says Ready. The names in desc must stay valid until then.
    virtual PipelineHandle createPipelineDeferred(const PipelineDesc& desc)
    {
        return createPipeline(desc);
    }
    virtual PipelineStatus pipelineStatus(PipelineHandle handle)
    {
        return handle.valid() ? PipelineStatus::Ready : PipelineStatus::Failed;
    }
    virtual PipelineHandle createComputePipeline(const ComputePipelineDesc& desc) = 0;
    // The compute form of createPipelineDeferred.
    virtual PipelineHandle createComputePipelineDeferred(const ComputePipelineDesc& desc)
    {
        return createComputePipeline(desc);
    }
    virtual TextureHandle createTexture(const TextureDesc& desc) = 0;
    // Another texture over the same contents, read and written as format, one of the source's
    // TextureDesc::viewFormats (Caps::textureViews). It has the source's type, size, mips, layers
    // and usage; usages its format cannot do (storage, render target) are refused on the view.
    // The contents live until the source and every view of it are destroyed.
    virtual TextureHandle createTextureView(TextureHandle source, TextureFormat format,
            const char* debugName = nullptr) = 0;
    // May be called from any thread, before the createTexture that follows it with the same
    // type, format, size, mip levels, samples and usage: the image and its memory are allocated
    // here, so that createTexture only takes them. Does nothing where the backend has no such
    // step. What createTexture does not take within thirty seconds is freed.
    virtual void prepareTexture(const TextureDesc& desc) { (void) desc; }
    virtual SamplerHandle createSampler(const SamplerDesc& desc) = 0;
    virtual void updateBuffer(BufferHandle handle, std::uint32_t offset, const void* data,
            std::uint32_t size) = 0;
    // Replaces the contents from offset 0: the bytes past size are undefined afterwards. Until
    // the next replaceBuffer, or an updateBuffer or mapBuffer of the whole buffer, an
    // updateBuffer or mapBuffer of a part of it is an error that changes nothing. Draws recorded
    // before keep their data. Not inside a render pass. Direct3D 12 and Null take it as an
    // updateBuffer and do not check what follows.
    virtual void replaceBuffer(BufferHandle handle, const void* data, std::uint32_t size)
    {
        updateBuffer(handle, 0, data, size);
    }
    // updateBuffer in two steps, without a copy of the data: returns where to write the size
    // bytes at offset, whose previous contents are lost. Write all of them, then unmapBuffer in
    // the same frame before any other call that uses the buffer. Not inside a render pass;
    // nullptr on error.
    virtual void* mapBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size) = 0;
    virtual void unmapBuffer(BufferHandle handle) = 0;
    virtual void updateTexture(TextureHandle handle, std::uint32_t mip, std::uint32_t layer,
            const void* data) = 0;
    virtual void updateTextureRegion(TextureHandle handle, const TextureRegion& region,
            const void* data) = 0;
    // Where a shader finds the texture or the sampler in the bindless set (Caps::bindless). The
    // index stays the same until the texture or sampler is destroyed; 0 holds a black 2D texture
    // and a linear sampler, and is what comes back without Caps::bindless. A texture is read
    // this way only outside the passes that write it.
    virtual std::uint32_t bindlessIndex(TextureHandle handle) const
    {
        (void) handle;
        return 0;
    }
    virtual std::uint32_t bindlessIndex(SamplerHandle handle) const
    {
        (void) handle;
        return 0;
    }
    // The GPU address of the buffer's contents that the commands recorded next will see
    // (Caps::bufferAddress), 0 without the cap. Dynamic and Stream buffers move to another
    // address when updated, replaced or mapped, so take it again after each of those. A buffer the
    // GPU may have written stays where it is: a draw or dispatch with a shader that writes through
    // addresses counts as writing every buffer whose address was taken before it was recorded.
    // Inside a compute pass, a dispatch whose shader uses addresses waits for every earlier
    // dispatch of the pass. Threads recording command lists may call it.
    virtual std::uint64_t bufferAddress(BufferHandle handle) const
    {
        (void) handle;
        return 0;
    }
    virtual void generateMipmaps(TextureHandle handle) = 0;
    virtual void copyTexture(const TextureCopy& copy) = 0;
    virtual void copyBuffer(BufferHandle source, std::uint32_t sourceOffset,
            BufferHandle destination, std::uint32_t destinationOffset, std::uint32_t size) = 0;
    // Writes value into every 32-bit word of the range. Offset and size are multiples of four
    // and the call is not allowed inside a render pass; the filled data is visible to the shader
    // reads and writes that follow.
    virtual void fillBuffer(BufferHandle handle, std::uint32_t offset, std::uint32_t size,
            std::uint32_t value) = 0;
    // Clears the first mip of every layer of a depth render target, outside a render pass. On some
    // OpenGL drivers (radeonsi) only a clear of all the layers at once lets the shaders read the
    // depth without decompressing the whole texture after each pass that draws to it.
    virtual void clearDepth(TextureHandle handle, float depth) = 0;
    virtual void destroy(BufferHandle handle) = 0;
    virtual void destroy(ShaderHandle handle) = 0;
    virtual void destroy(PipelineHandle handle) = 0;
    virtual void destroy(TextureHandle handle) = 0;
    virtual void destroy(SamplerHandle handle) = 0;

    virtual QueryHandle createQuery(QueryType type) = 0;
    virtual void destroy(QueryHandle handle) = 0;

    // Caps::rayQuery; outside render passes and on the frame's own list.
    virtual AccelerationStructureHandle createAccelerationStructure(
            const AccelerationStructureDesc& desc) = 0;
    virtual void destroy(AccelerationStructureHandle handle) = 0;
    // Rebuilds a top level from count instances; commands recorded after it see the new one.
    virtual void buildTopLevel(AccelerationStructureHandle top, const RayInstance* instances,
            std::uint32_t count) = 0;
    // Updates a bottom level made with allowUpdate from the current contents of its buffers:
    // same triangles, moved vertices. Top levels holding it need buildTopLevel again.
    virtual void refitBottomLevel(AccelerationStructureHandle bottom) = 0;
    // `layout(set = 5, binding = slot) uniform accelerationStructureEXT`, for draws and
    // dispatches; slot below kMaxAccelerationStructures.
    virtual void bindAccelerationStructure(std::uint32_t slot, AccelerationStructureHandle top) = 0;

    virtual SwapchainHandle createSwapchain(const SwapchainDesc& desc) = 0;
    virtual void destroy(SwapchainHandle handle) = 0;

    virtual ReadbackHandle requestReadback(const RenderTarget& source, const Rect& rect) = 0;
    virtual bool readbackResult(ReadbackHandle handle, void* data) = 0;
    virtual ReadbackHandle requestBufferReadback(BufferHandle source, std::uint32_t offset,
            std::uint32_t size) = 0;
    virtual bool readBuffer(BufferHandle source, std::uint32_t offset, std::uint32_t size,
            void* data) = 0;
    virtual void destroy(ReadbackHandle handle) = 0;
    virtual void beginQuery(QueryHandle handle) = 0;
    virtual void endQuery(QueryHandle handle) = 0;
    virtual bool queryResult(QueryHandle handle, std::uint64_t* result, bool wait = false) = 0;

    // mailbox: with vsync off, prefer a presentation that never tears and never waits for the
    // display (Vulkan mailbox) over an immediate one.
    virtual void setVSync(bool enabled, bool mailbox = false)
    {
        (void) enabled;
        (void) mailbox;
    }

    // The GPU was reset or removed: nothing draws any more and every resource must be created
    // again on a new driver.
    virtual bool deviceLost() const { return false; }

    // The window is going away (Android pause): its surface is released now and created again
    // by the first beginFrame that finds the window back.
    virtual void releaseSurface() {}

    // Hands what was compiled since the last save to DriverDesc::blobCache now. The driver also
    // does it after a while without new pipelines and when it is destroyed.
    virtual void savePipelineCache() {}

    // Video memory: the budget for this application and what it uses (Caps::memoryBudget). On
    // a GPU sharing system memory the numbers are of that memory. Cheap enough to call every
    // frame, to decide what to stream in or drop.
    virtual MemoryUsage memoryUsage() const { return MemoryUsage(); }

    // The colour space of every window, fixed when the driver is created; what the fragment
    // shaders that draw to a window must write.
    virtual ColorSpace windowColorSpace() const { return ColorSpace::SRGB; }

    // Command lists (Caps::commandLists). Inside a frame, on the thread that called beginFrame:
    // reserves the next place in the order the frame's commands reach the GPU, after everything
    // recorded so far; what that thread records later without a list goes after it. A Compute
    // list records compute passes, copies, fills and uploads; a Transfer list only copies, fills
    // and uploads. Lists do not draw to windows, and queries and readbacks stay on the frame's
    // own list. Bindings start empty in each list. A list sees everything recorded before it
    // was created; what comes after it sees its work only through waitCommandList.
    virtual CommandListHandle createCommandList(Queue queue = Queue::Graphics)
    {
        (void) queue;
        return CommandListHandle();
    }
    // The calling thread records into list from now on, until it sets another; one thread per
    // list at a time, and every list's passes closed by endFrame, which the threads must have
    // finished before. An invalid handle sends the thread back to the frame's own list. Creating
    // resources, destroying them and updating buffers still happen on the frame's thread, while
    // no other thread records. A readback or readPixels inside the frame submits every list so
    // far; they cannot be recorded after. The table of lists is not locked: the frame's thread
    // creates the lists a worker uses before that worker calls setCommandList or waitCommandList,
    // and creates no list while a worker is inside either call.
    virtual void setCommandList(CommandListHandle list) { (void) list; }
    // The calling thread's list starts its work only after every command of other, a list
    // created before it (on another queue this is what orders the two).
    virtual void waitCommandList(CommandListHandle other) { (void) other; }

    virtual void beginFrame() = 0;
    // A pass starts with no pipeline, vertex or index buffer bound; uniform buffers, textures,
    // storage buffers and storage textures stay bound from earlier passes.
    virtual void beginRenderPass(const RenderPassDesc& desc) = 0;
    virtual void setViewport(const Viewport& viewport) = 0;
    virtual void setScissor(const Rect& rect) = 0;
    virtual void setStencilReference(std::uint32_t reference) = 0;
    // The colour of BlendFactor::ConstantColor, inside a pass; each pass starts with 0.
    virtual void setBlendConstants(const float color[4]) = 0;
    virtual void bindPipeline(PipelineHandle handle) = 0;
    virtual void bindVertexBuffer(std::uint32_t slot, BufferHandle handle,
            std::uint32_t offset) = 0;
    virtual void bindIndexBuffer(BufferHandle handle) = 0;
    virtual void bindUniformBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) = 0;
    virtual void bindTexture(std::uint32_t slot, TextureHandle texture, SamplerHandle sampler) = 0;
    // Push constants are float, int, uint or bool scalars of the shaders' push_constant blocks,
    // one range shared by every stage. Stages that declare different members give their blocks
    // different names, as OpenGL links them as plain uniforms. offset and size are multiples of 4,
    // at most kMaxPushConstantSize. The values stay until they are set again, across pipelines,
    // passes and frames.
    virtual void setPushConstants(std::uint32_t offset, const void* data, std::uint32_t size) = 0;
    // Binds one mip level of a texture as a texture of that single level: the shader reads it as
    // level 0, so a compute pass can write another level of the same texture.
    virtual void bindTextureMip(std::uint32_t slot, TextureHandle texture, std::uint32_t mip,
            SamplerHandle sampler) = 0;
    // A nonzero baseVertex needs Caps::baseVertex and a nonzero firstInstance Caps::baseInstance.
    virtual void draw(std::uint32_t vertexCount, std::uint32_t firstVertex,
            std::uint32_t instanceCount = 1, std::uint32_t firstInstance = 0) = 0;
    virtual void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex,
            std::uint32_t instanceCount = 1, std::int32_t baseVertex = 0,
            std::uint32_t firstInstance = 0) = 0;
    virtual void drawIndirect(BufferHandle arguments, std::uint32_t offset, std::uint32_t drawCount,
            std::uint32_t stride = 0) = 0;
    virtual void drawIndexedIndirect(BufferHandle arguments, std::uint32_t offset,
            std::uint32_t drawCount, std::uint32_t stride = 0) = 0;
    // Like drawIndirect, with the number of draws read by the GPU from the uint32 at countOffset
    // (a multiple of 4) of count, and never more than maxDrawCount (Caps::indirectCount).
    virtual void drawIndirectCount(BufferHandle arguments, std::uint32_t offset, BufferHandle count,
            std::uint32_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride = 0) = 0;
    virtual void drawIndexedIndirectCount(BufferHandle arguments, std::uint32_t offset,
            BufferHandle count, std::uint32_t countOffset, std::uint32_t maxDrawCount,
            std::uint32_t stride = 0) = 0;
    // With a mesh pipeline bound: x * y * z task groups, or mesh groups when it has no task shader.
    virtual void drawMesh(std::uint32_t x, std::uint32_t y, std::uint32_t z) = 0;
    // drawCount DispatchIndirectCommand records, stride apart, each one drawMesh.
    virtual void drawMeshIndirect(BufferHandle arguments, std::uint32_t offset,
            std::uint32_t drawCount, std::uint32_t stride = 0) = 0;
    virtual void endRenderPass() = 0;
    // Outside any pass: runs the bound feedback pipeline over vertexCount points without
    // rasterizing and captures its feedback varyings, interleaved, into output.
    virtual void drawFeedback(BufferHandle output, std::uint32_t offset, std::uint32_t size,
            std::uint32_t vertexCount) = 0;

    virtual void beginComputePass() = 0;
    virtual void bindStorageBuffer(std::uint32_t slot, BufferHandle handle, std::uint32_t offset,
            std::uint32_t size) = 0;
    virtual void bindStorageTexture(std::uint32_t slot, TextureHandle texture, std::uint32_t mip,
            StorageAccess access) = 0;
    virtual void dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) = 0;
    virtual void dispatchIndirect(BufferHandle arguments, std::uint32_t offset) = 0;
    virtual void endComputePass() = 0;
    // Names the commands up to the matching pop for GPU debuggers such as RenderDoc; groups nest,
    // and outside a frame (or without a debugger) they cost nothing.
    virtual void pushDebugGroup(const char*) {}
    virtual void popDebugGroup() {}
    virtual void endFrame() = 0;
    virtual void present() = 0;

    // RGBA8 rows of rect; for the window rect counts from the top-left and the first row is the
    // top one, on every backend.
    virtual bool readPixels(const RenderTarget& source, const Rect& rect, void* rgba) = 0;
};

bool isDriverSupported(DriverType type);
Driver* createDriver(const DriverDesc& desc, DriverError* error = nullptr);
void destroyDriver(Driver* driver);
const char* driverErrorText(DriverError error);

} // namespace prisma
