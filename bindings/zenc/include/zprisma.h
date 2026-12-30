#ifndef ZPRISMA_H
#define ZPRISMA_H

#ifdef __cplusplus
extern "C"
{
#else
#include <stdbool.h>
#endif

#ifndef ZPAPI
#define ZPAPI
#endif

    typedef enum
    {
        ZP_DRIVER_NULL,
        ZP_DRIVER_OPENGL,
        ZP_DRIVER_VULKAN,
        ZP_DRIVER_D3D12
    } ZpDriverType;

    typedef enum
    {
        ZP_BUFFER_VERTEX,
        ZP_BUFFER_INDEX,
        ZP_BUFFER_UNIFORM,
        ZP_BUFFER_STORAGE,
        ZP_BUFFER_INDIRECT
    } ZpBufferUsage;

    typedef enum
    {
        ZP_INDEX_U16,
        ZP_INDEX_U32
    } ZpIndexFormat;

    typedef enum
    {
        ZP_UPDATE_STATIC,
        ZP_UPDATE_DYNAMIC,
        ZP_UPDATE_STREAM
    } ZpBufferUpdate;

    typedef enum
    {
        ZP_FORMAT_NONE,
        ZP_FORMAT_R8,
        ZP_FORMAT_RG8,
        ZP_FORMAT_RGBA8,
        ZP_FORMAT_RGBA8_SRGB,
        ZP_FORMAT_RGB10A2,
        ZP_FORMAT_RGBA16F,
        ZP_FORMAT_R11G11B10F,
        ZP_FORMAT_R16F,
        ZP_FORMAT_RG16F,
        ZP_FORMAT_R32F,
        ZP_FORMAT_RG32F,
        ZP_FORMAT_RGBA32F,
        ZP_FORMAT_R32UI,
        ZP_FORMAT_DEPTH32F,
        ZP_FORMAT_DEPTH24_STENCIL8,
        ZP_FORMAT_BC1,
        ZP_FORMAT_BC1_SRGB,
        ZP_FORMAT_BC2,
        ZP_FORMAT_BC2_SRGB,
        ZP_FORMAT_BC3,
        ZP_FORMAT_BC3_SRGB,
        ZP_FORMAT_BC4,
        ZP_FORMAT_BC5,
        ZP_FORMAT_BC6H,
        ZP_FORMAT_BC7,
        ZP_FORMAT_BC7_SRGB,
        ZP_FORMAT_ETC2_RGB8,
        ZP_FORMAT_ETC2_RGB8_SRGB,
        ZP_FORMAT_ETC2_RGBA8,
        ZP_FORMAT_ETC2_RGBA8_SRGB,
        ZP_FORMAT_EAC_R11,
        ZP_FORMAT_EAC_RG11,
        ZP_FORMAT_ASTC4X4,
        ZP_FORMAT_ASTC4X4_SRGB,
        ZP_FORMAT_ASTC6X6,
        ZP_FORMAT_ASTC6X6_SRGB,
        ZP_FORMAT_ASTC8X8,
        ZP_FORMAT_ASTC8X8_SRGB,
        ZP_FORMAT_RGBA32UI
    } ZpTextureFormat;

    typedef enum
    {
        ZP_TEXTURE_SAMPLED = 1,
        ZP_TEXTURE_RENDER_TARGET = 2,
        ZP_TEXTURE_STORAGE = 4,
        ZP_TEXTURE_TRANSIENT = 8,
        ZP_TEXTURE_ALIASABLE = 16
    } ZpTextureUsage;

    typedef enum
    {
        ZP_TEXTURE_2D,
        ZP_TEXTURE_2D_ARRAY,
        ZP_TEXTURE_CUBE,
        ZP_TEXTURE_3D,
        ZP_TEXTURE_CUBE_ARRAY
    } ZpTextureType;

    typedef enum
    {
        ZP_COMPARE_NEVER,
        ZP_COMPARE_LESS,
        ZP_COMPARE_EQUAL,
        ZP_COMPARE_LESS_EQUAL,
        ZP_COMPARE_GREATER,
        ZP_COMPARE_NOT_EQUAL,
        ZP_COMPARE_GREATER_EQUAL,
        ZP_COMPARE_ALWAYS
    } ZpCompare;

    typedef enum
    {
        ZP_FILTER_NEAREST,
        ZP_FILTER_LINEAR
    } ZpFilter;

    typedef enum
    {
        ZP_MIP_NONE,
        ZP_MIP_NEAREST,
        ZP_MIP_LINEAR
    } ZpMipFilter;

    typedef enum
    {
        ZP_ADDRESS_REPEAT,
        ZP_ADDRESS_MIRRORED_REPEAT,
        ZP_ADDRESS_CLAMP
    } ZpAddress;

    typedef enum
    {
        ZP_VERTEX_FLOAT1,
        ZP_VERTEX_FLOAT2,
        ZP_VERTEX_FLOAT3,
        ZP_VERTEX_FLOAT4,
        ZP_VERTEX_HALF2,
        ZP_VERTEX_HALF4,
        ZP_VERTEX_UBYTE4_NORM,
        ZP_VERTEX_BYTE4_NORM,
        ZP_VERTEX_USHORT2_NORM,
        ZP_VERTEX_USHORT4_NORM,
        ZP_VERTEX_SHORT2_NORM,
        ZP_VERTEX_SHORT4_NORM,
        ZP_VERTEX_INT1010102_NORM,
        ZP_VERTEX_UBYTE4,
        ZP_VERTEX_USHORT4,
        ZP_VERTEX_UINT1,
        ZP_VERTEX_UINT2,
        ZP_VERTEX_UINT3,
        ZP_VERTEX_UINT4
    } ZpVertexFormat;

    typedef enum
    {
        ZP_STEP_VERTEX,
        ZP_STEP_INSTANCE
    } ZpVertexStep;

    typedef enum
    {
        ZP_TOPOLOGY_TRIANGLES,
        ZP_TOPOLOGY_TRIANGLE_STRIP,
        ZP_TOPOLOGY_LINES,
        ZP_TOPOLOGY_LINE_STRIP,
        ZP_TOPOLOGY_POINTS,
        ZP_TOPOLOGY_LINES_ADJACENCY,
        ZP_TOPOLOGY_LINE_STRIP_ADJACENCY,
        ZP_TOPOLOGY_TRIANGLES_ADJACENCY,
        ZP_TOPOLOGY_TRIANGLE_STRIP_ADJACENCY,
        ZP_TOPOLOGY_PATCHES
    } ZpTopology;

    typedef enum
    {
        ZP_CULL_NONE,
        ZP_CULL_FRONT,
        ZP_CULL_BACK
    } ZpCull;

    typedef enum
    {
        ZP_FRONT_CCW,
        ZP_FRONT_CW
    } ZpFrontFace;

    typedef enum
    {
        ZP_BLEND_ZERO,
        ZP_BLEND_ONE,
        ZP_BLEND_SRC_COLOR,
        ZP_BLEND_ONE_MINUS_SRC_COLOR,
        ZP_BLEND_SRC_ALPHA,
        ZP_BLEND_ONE_MINUS_SRC_ALPHA,
        ZP_BLEND_DST_COLOR,
        ZP_BLEND_ONE_MINUS_DST_COLOR,
        ZP_BLEND_DST_ALPHA,
        ZP_BLEND_ONE_MINUS_DST_ALPHA,
        ZP_BLEND_CONSTANT_COLOR,
        ZP_BLEND_ONE_MINUS_CONSTANT_COLOR,
        ZP_BLEND_SRC_ALPHA_SATURATE,
        ZP_BLEND_SRC1_COLOR,
        ZP_BLEND_ONE_MINUS_SRC1_COLOR,
        ZP_BLEND_SRC1_ALPHA,
        ZP_BLEND_ONE_MINUS_SRC1_ALPHA
    } ZpBlendFactor;

    typedef enum
    {
        ZP_BLEND_OP_ADD,
        ZP_BLEND_OP_SUBTRACT,
        ZP_BLEND_OP_REVERSE_SUBTRACT,
        ZP_BLEND_OP_MIN,
        ZP_BLEND_OP_MAX
    } ZpBlendOp;

    typedef enum
    {
        ZP_STENCIL_KEEP,
        ZP_STENCIL_ZERO,
        ZP_STENCIL_REPLACE,
        ZP_STENCIL_INCREMENT_CLAMP,
        ZP_STENCIL_DECREMENT_CLAMP,
        ZP_STENCIL_INVERT,
        ZP_STENCIL_INCREMENT_WRAP,
        ZP_STENCIL_DECREMENT_WRAP
    } ZpStencilOp;

    typedef enum
    {
        ZP_COLOR_RED = 1,
        ZP_COLOR_GREEN = 2,
        ZP_COLOR_BLUE = 4,
        ZP_COLOR_ALPHA = 8,
        ZP_COLOR_ALL = 15
    } ZpColorMask;

    typedef enum
    {
        ZP_LOAD_LOAD,
        ZP_LOAD_CLEAR,
        ZP_LOAD_DONT_CARE
    } ZpLoadOp;

    typedef enum
    {
        ZP_STORE_STORE,
        ZP_STORE_DISCARD
    } ZpStoreOp;

    typedef enum
    {
        ZP_ACCESS_READ,
        ZP_ACCESS_WRITE,
        ZP_ACCESS_READ_WRITE
    } ZpStorageAccess;

    typedef enum
    {
        ZP_QUEUE_GRAPHICS,
        ZP_QUEUE_COMPUTE,
        ZP_QUEUE_TRANSFER
    } ZpQueue;

    typedef enum
    {
        ZP_QUERY_OCCLUSION,
        ZP_QUERY_TIME
    } ZpQueryType;

    typedef enum
    {
        ZP_PIPELINE_READY,
        ZP_PIPELINE_PENDING,
        ZP_PIPELINE_FAILED
    } ZpPipelineStatus;

    typedef enum
    {
        ZP_COLOR_SPACE_SRGB,
        ZP_COLOR_SPACE_HDR10,
        ZP_COLOR_SPACE_HDR_LINEAR
    } ZpColorSpace;

    /* ---- how the driver is opened (call before zp_open) ---- */
    /* No window and no display: the OpenGL context is an EGL pbuffer, Vulkan a headless surface,
     * Direct3D 12 an off-screen image. */
    ZPAPI void zp_set_headless(bool headless);
    /* DriverDesc::asyncQueues: Vulkan opens the compute and transfer queues for command lists of
     * those queues. */
    ZPAPI void zp_set_async_queues(bool enabled);
    /* DriverDesc::webProfile: limits the capabilities to what WebGL 2 offers. */
    ZPAPI void zp_set_web_profile(bool enabled);
    /* DriverDesc::windowColorSpace: a ZpColorSpace asked for the windows. */
    ZPAPI void zp_set_window_color_space(int colorSpace);
    /* DriverDesc::blobCache: compiled pipelines are kept in files of this folder (it has to exist)
     * between runs. */
    ZPAPI void zp_set_pipeline_cache_folder(const char* path);

    /* ---- driver ---- */
    /* isDriverSupported: whether the driver type is built in. */
    ZPAPI bool zp_is_driver_supported(int driverType);
    ZPAPI bool zp_open(int driverType, const char* title, int width, int height, bool debug);
    ZPAPI void zp_close(void);
    /* the last error, as UTF-8 bytes copied into text (at most capacity); the result is its full
     * length */
    ZPAPI int zp_error(unsigned char* text, int capacity);
    /* Driver::type */
    ZPAPI int zp_driver_type(void);
    ZPAPI bool zp_should_close(void);
    ZPAPI void zp_set_should_close(bool close);
    ZPAPI int zp_width(void);
    ZPAPI int zp_height(void);
    ZPAPI double zp_time(void);
    /* Driver::setVSync; mailbox: with vsync off, prefer a presentation that never tears and never
     * waits for the display. */
    ZPAPI void zp_set_vsync(bool enabled, bool mailbox);
    /* Driver::deviceLost: the GPU was reset or removed and every resource must be created again on
     * a new driver. */
    ZPAPI bool zp_device_lost(void);
    /* Driver::releaseSurface: the window is going away (Android pause); its surface is made again
     * by the next zp_frame_begin. */
    ZPAPI void zp_release_surface(void);
    /* Driver::savePipelineCache: hands what was compiled since the last save to the pipeline cache
     * folder now. */
    ZPAPI void zp_save_pipeline_cache(void);
    /* Driver::windowColorSpace: a ZpColorSpace, what the windows got. */
    ZPAPI int zp_window_color_space(void);
    /* Driver::memoryUsage: the video memory budget for this application and what it uses, in bytes
     * (0 when the driver cannot say). */
    ZPAPI double zp_memory_budget(void);
    ZPAPI double zp_memory_usage(void);

    /* ---- capabilities (prisma::Caps, one function a field) ---- */
    ZPAPI bool zp_caps_gles(void);
    ZPAPI int zp_caps_version_major(void);
    ZPAPI int zp_caps_version_minor(void);
    ZPAPI bool zp_caps_compute(void);
    ZPAPI bool zp_caps_geometry_shaders(void);
    ZPAPI bool zp_caps_tessellation(void);
    ZPAPI bool zp_caps_multiple_windows(void);
    ZPAPI bool zp_caps_indirect_draw(void);
    ZPAPI bool zp_caps_indirect_count(void);
    ZPAPI bool zp_caps_base_vertex(void);
    ZPAPI bool zp_caps_base_instance(void);
    ZPAPI bool zp_caps_transform_feedback(void);
    ZPAPI bool zp_caps_storage_buffers_in_graphics(void);
    ZPAPI bool zp_caps_storage_writes_in_graphics(void);
    ZPAPI bool zp_caps_storage_writes_in_vertex_stages(void);
    ZPAPI bool zp_caps_debug_output(void);
    ZPAPI bool zp_caps_float_color_targets(void);
    ZPAPI bool zp_caps_half_float_color_targets(void);
    ZPAPI bool zp_caps_float_linear_filtering(void);
    ZPAPI bool zp_caps_wireframe(void);
    ZPAPI bool zp_caps_independent_blend(void);
    ZPAPI bool zp_caps_texture_bc(void);
    ZPAPI bool zp_caps_texture_etc2(void);
    ZPAPI bool zp_caps_texture_astc(void);
    ZPAPI bool zp_caps_cube_arrays(void);
    ZPAPI bool zp_caps_compressed_texture_copy(void);
    ZPAPI bool zp_caps_occlusion_queries(void);
    ZPAPI bool zp_caps_timer_queries(void);
    ZPAPI bool zp_caps_pipeline_cache(void);
    ZPAPI bool zp_caps_bindless(void);
    ZPAPI int zp_caps_max_bindless_textures(void);
    ZPAPI int zp_caps_max_bindless_samplers(void);
    ZPAPI bool zp_caps_buffer_address(void);
    ZPAPI bool zp_caps_memoryless_targets(void);
    ZPAPI bool zp_caps_texture_views(void);
    ZPAPI bool zp_caps_command_lists(void);
    ZPAPI bool zp_caps_memory_budget(void);
    ZPAPI bool zp_caps_memory_aliasing(void);
    ZPAPI bool zp_caps_depth_clamp(void);
    ZPAPI bool zp_caps_depth_bias_clamp(void);
    ZPAPI bool zp_caps_sample_shading(void);
    ZPAPI bool zp_caps_dual_source_blend(void);
    ZPAPI bool zp_caps_mesh_shaders(void);
    ZPAPI int zp_caps_max_mesh_groups(void);
    ZPAPI bool zp_caps_ray_query(void);
    ZPAPI bool zp_caps_async_compute(void);
    ZPAPI bool zp_caps_async_transfer(void);
    ZPAPI int zp_caps_max_texture_size(void);
    ZPAPI int zp_caps_max_cube_texture_size(void);
    ZPAPI int zp_caps_max_3d_texture_size(void);
    ZPAPI int zp_caps_max_array_layers(void);
    ZPAPI int zp_caps_max_texture_bindings(void);
    ZPAPI int zp_caps_max_stage_textures(void);
    ZPAPI int zp_caps_max_uniform_bindings(void);
    ZPAPI int zp_caps_max_stage_uniform_blocks(void);
    ZPAPI int zp_caps_max_uniform_block_size(void);
    ZPAPI int zp_caps_max_vertex_stride(void);
    ZPAPI int zp_caps_max_color_targets(void);
    ZPAPI int zp_caps_max_samples(void);
    ZPAPI int zp_caps_max_patch_control_points(void);
    ZPAPI int zp_caps_uniform_buffer_offset_alignment(void);
    ZPAPI int zp_caps_storage_buffer_offset_alignment(void);
    ZPAPI int zp_caps_max_compute_storage_buffers(void);
    ZPAPI int zp_caps_max_compute_storage_textures(void);
    ZPAPI int zp_caps_max_compute_invocations(void);
    ZPAPI int zp_caps_max_compute_output_resources(void);
    ZPAPI float zp_caps_max_anisotropy(void);

    /* ---- buffers: offset and size in bytes, count in elements ---- */
    /* Driver::createBuffer */
    ZPAPI unsigned int zp_buffer_create(int usage, int update, int indexFormat, int size);
    /* Driver::updateBuffer */
    ZPAPI void zp_buffer_update_f32(unsigned int buffer, int offset, const float* data, int count);
    ZPAPI void zp_buffer_update_i32(unsigned int buffer, int offset, const int* data, int count);
    ZPAPI void zp_buffer_update_u16(unsigned int buffer, int offset, const unsigned short* data,
            int count);
    ZPAPI void zp_buffer_update_u8(unsigned int buffer, int offset, const unsigned char* data,
            int count);
    /* Driver::replaceBuffer: the data replaces the contents from offset 0 */
    ZPAPI void zp_buffer_replace_f32(unsigned int buffer, const float* data, int count);
    ZPAPI void zp_buffer_replace_i32(unsigned int buffer, const int* data, int count);
    ZPAPI void zp_buffer_replace_u16(unsigned int buffer, const unsigned short* data, int count);
    ZPAPI void zp_buffer_replace_u8(unsigned int buffer, const unsigned char* data, int count);
    /* Driver::mapBuffer: maps size bytes at offset, whose previous contents are lost (false on
       error); write all of them with the zp_buffer_map_write calls (offset in bytes from the start
       of the mapped range), then zp_buffer_unmap in the same frame. */
    ZPAPI bool zp_buffer_map(unsigned int buffer, int offset, int size);
    ZPAPI void zp_buffer_map_write_f32(int offset, const float* data, int count);
    ZPAPI void zp_buffer_map_write_i32(int offset, const int* data, int count);
    ZPAPI void zp_buffer_map_write_u16(int offset, const unsigned short* data, int count);
    ZPAPI void zp_buffer_map_write_u8(int offset, const unsigned char* data, int count);
    /* Driver::unmapBuffer */
    ZPAPI void zp_buffer_unmap(unsigned int buffer);
    /* Driver::copyBuffer */
    ZPAPI void zp_copy_buffer(unsigned int source, int sourceOffset, unsigned int destination,
            int destinationOffset, int size);
    /* Driver::fillBuffer: writes value into every 32-bit word of the range; offset and size are
     * multiples of four. */
    ZPAPI void zp_fill_buffer(unsigned int buffer, int offset, int size, int value);
    /* Driver::bufferAddress: the GPU address of the buffer's contents (Caps::bufferAddress), 0
     * without the cap. */
    ZPAPI long long zp_buffer_address(unsigned int buffer);
    ZPAPI void zp_buffer_destroy(unsigned int buffer);

    /* ---- textures and samplers: size is the byte count of data, checked against the level ---- */
    /* Driver::createTexture */
    ZPAPI unsigned int zp_texture_create(int type, int format, int width, int height,
            int depthOrLayers, int mipLevels, int samples, int usage);
    /* createTexture with TextureDesc::viewFormats (the ZpTextureFormat values createTextureView may
       use, Caps::textureViews) and TextureDesc::alias (a texture whose memory is shared, 0 for
       none; Caps::memoryAliasing). */
    ZPAPI unsigned int zp_texture_create_ex(int type, int format, int width, int height,
            int depthOrLayers, int mipLevels, int samples, int usage, unsigned int alias,
            const int* viewFormats, int viewFormatCount);
    /* Driver::prepareTexture: allocates the image and its memory ahead of the zp_texture_create
     * that follows with the same arguments. */
    ZPAPI void zp_texture_prepare(int type, int format, int width, int height, int depthOrLayers,
            int mipLevels, int samples, int usage);
    /* Driver::createTextureView: another texture over the same contents, read and written as format
     * (Caps::textureViews). */
    ZPAPI unsigned int zp_texture_view(unsigned int source, int format, const char* debugName);
    /* Driver::updateTexture */
    ZPAPI void zp_texture_update(unsigned int texture, int mip, int layer,
            const unsigned char* data, int size);
    /* Driver::updateTextureRegion */
    ZPAPI void zp_texture_update_region(unsigned int texture, int mip, int layer, int x, int y,
            int width, int height, const unsigned char* data, int size);
    /* updateTextureRegion with the rest of TextureRegion: depth is how many layers (or slices of a
       3D texture) from layer; rowLength (texels) and imageHeight (rows) describe the data, 0
       meaning as wide and as tall as the region. */
    ZPAPI void zp_texture_update_region_ex(unsigned int texture, int mip, int layer, int x, int y,
            int width, int height, int depth, int rowLength, int imageHeight,
            const unsigned char* data, int size);
    ZPAPI void zp_texture_update_f32(unsigned int texture, int mip, int layer, const float* data,
            int count);
    ZPAPI void zp_texture_update_region_f32(unsigned int texture, int mip, int layer, int x, int y,
            int width, int height, const float* data, int count);
    ZPAPI void zp_texture_update_region_i32(unsigned int texture, int mip, int layer, int x, int y,
            int width, int height, const int* data, int count);
    /* Driver::generateMipmaps */
    ZPAPI void zp_texture_generate_mipmaps(unsigned int texture);
    /* Driver::copyTexture: width x height texels of a level and layer into another texture. */
    ZPAPI void zp_copy_texture(unsigned int source, int sourceMip, int sourceLayer, int sourceX,
            int sourceY, unsigned int destination, int destinationMip, int destinationLayer,
            int destinationX, int destinationY, int width, int height);
    /* Driver::clearDepth: the first mip of every layer of a depth render target, outside a render
     * pass. */
    ZPAPI void zp_texture_clear_depth(unsigned int texture, float depth);
    /* Driver::bindlessIndex: where a shader finds the texture or the sampler in the bindless set
     * (Caps::bindless). */
    ZPAPI int zp_bindless_texture_index(unsigned int texture);
    ZPAPI int zp_bindless_sampler_index(unsigned int sampler);
    ZPAPI void zp_texture_destroy(unsigned int texture);
    /* Driver::createSampler; compare: a ZpCompare for a shadow sampler, or -1 for none */
    ZPAPI unsigned int zp_sampler_create(int minFilter, int magFilter, int mipFilter, int addressU,
            int addressV, int addressW, float anisotropy, int compare);
    ZPAPI void zp_sampler_destroy(unsigned int sampler);

    /* ---- queries ---- */
    /* Driver::createQuery: a ZpQueryType. */
    ZPAPI unsigned int zp_query_create(int type);
    ZPAPI void zp_query_destroy(unsigned int query);
    /* Driver::beginQuery, endQuery */
    ZPAPI void zp_query_begin(unsigned int query);
    ZPAPI void zp_query_end(unsigned int query);
    /* Driver::queryResult: the samples that passed (occlusion) or the nanoseconds between begin and
       end (time); -1 when there is no answer yet and wait is false. */
    ZPAPI double zp_query_result(unsigned int query, bool wait);

    /* ---- shaders: one stage packed by tools/shaderpack.py (SPIR-V, GLSL, GLSL ES and the
     * bindings) ---- */
    /* Driver::createShader */
    ZPAPI unsigned int zp_shader_load(const char* path);
    ZPAPI unsigned int zp_shader_load_memory(const unsigned char* data, int size);
    ZPAPI void zp_shader_destroy(unsigned int shader);

    /* ---- pipelines: zp_pipeline_begin, then the settings, then zp_pipeline_make ---- */
    ZPAPI void zp_pipeline_begin(unsigned int vertexShader, unsigned int fragmentShader);
    ZPAPI void zp_pipeline_geometry(unsigned int geometryShader);
    /* PipelineDesc::taskShader and meshShader (Caps::meshShaders): a mesh pipeline has no vertex
     * input; drawn with zp_draw_mesh. */
    ZPAPI void zp_pipeline_begin_mesh(unsigned int taskShader, unsigned int meshShader,
            unsigned int fragmentShader);
    ZPAPI void zp_pipeline_tessellation(unsigned int controlShader, unsigned int evaluationShader,
            int patchVertices);
    ZPAPI void zp_pipeline_vertex_buffer(int slot, int stride, int step);
    ZPAPI void zp_pipeline_attribute(int location, int format, int offset, int buffer);
    ZPAPI void zp_pipeline_topology(int topology);
    ZPAPI void zp_pipeline_raster(int cullMode, int frontFace, bool wireframe);
    ZPAPI void zp_pipeline_depth(bool test, bool write, int compare);
    ZPAPI void zp_pipeline_depth_bias(float constant, float slope);
    /* PipelineDesc::depthClamp: depth past the near and far planes is clamped instead of clipped
     * (Caps::depthClamp). */
    ZPAPI void zp_pipeline_depth_clamp(bool enabled);
    /* PipelineDesc::depthBiasClamp: the largest depth bias, 0 for none (Caps::depthBiasClamp). */
    ZPAPI void zp_pipeline_depth_bias_clamp(float biasClamp);
    /* PipelineDesc::minSampleShading: with multisampling, the fraction of the samples the fragment
     * shader runs for (Caps::sampleShading). */
    ZPAPI void zp_pipeline_min_sample_shading(float fraction);
    ZPAPI void zp_pipeline_alpha_to_coverage(bool enabled);
    /* stencilFront and stencilBack both */
    ZPAPI void zp_pipeline_stencil(bool enabled, int compare, int failOp, int depthFailOp,
            int passOp, int readMask, int writeMask);
    /* stencilBack alone, after zp_pipeline_stencil */
    ZPAPI void zp_pipeline_stencil_back(int compare, int failOp, int depthFailOp, int passOp);
    /* target 0 is the blend of every target; another target gets a blend of its own
     * (Caps::independentBlend) */
    ZPAPI void zp_pipeline_blend(int target, bool enabled, int srcColor, int dstColor, int colorOp,
            int srcAlpha, int dstAlpha, int alphaOp, int writeMask);
    ZPAPI void zp_pipeline_targets_window(void);
    ZPAPI void zp_pipeline_target_color(int index, int format);
    ZPAPI void zp_pipeline_target_depth(int format);
    ZPAPI void zp_pipeline_samples(int samples);
    /* PipelineDesc::feedbackVaryings: a vertex output a feedback pipeline captures, in the order
     * given (zp_draw_feedback). */
    ZPAPI void zp_pipeline_feedback_varying(const char* name);
    /* PipelineDesc::specializationConstants: the value of the constant_id constant id, a float, or
     * an int, uint or bool (0 or 1). */
    ZPAPI void zp_pipeline_specialization_float(int id, float value);
    ZPAPI void zp_pipeline_specialization_int(int id, int value);
    /* Driver::createPipeline */
    ZPAPI unsigned int zp_pipeline_make(const char* debugName);
    /* Driver::createPipelineDeferred: may return while the pipeline is still being built; bind it
     * once zp_pipeline_status says ready. */
    ZPAPI unsigned int zp_pipeline_make_deferred(const char* debugName);
    /* Driver::pipelineStatus: a ZpPipelineStatus. */
    ZPAPI int zp_pipeline_status(unsigned int pipeline);
    /* Driver::createComputePipeline: zp_compute_pipeline_begin, the specialization constants, then
     * zp_compute_pipeline_make */
    ZPAPI void zp_compute_pipeline_begin(unsigned int computeShader);
    ZPAPI void zp_compute_pipeline_specialization_float(int id, float value);
    ZPAPI void zp_compute_pipeline_specialization_int(int id, int value);
    ZPAPI unsigned int zp_compute_pipeline_make(const char* debugName);
    ZPAPI void zp_pipeline_destroy(unsigned int pipeline);

    /* ---- frames and passes: zp_pass_begin, the targets, then zp_pass_open ----
       The load, store and clear color of color 0 (or of the window) apply to every color, as in
       prisma. */
    /* Driver::beginFrame (and the events of the windows are taken in) */
    ZPAPI void zp_frame_begin(void);
    /* Driver::endFrame */
    ZPAPI void zp_frame_end(void);
    /* Driver::present */
    ZPAPI void zp_present(void);
    ZPAPI void zp_pass_begin(void);
    ZPAPI void zp_pass_color(int index, unsigned int texture, int mip, int layer, int load,
            int store, float r, float g, float b, float a);
    ZPAPI void zp_pass_resolve(int index, unsigned int texture);
    ZPAPI void zp_pass_depth(unsigned int texture, int mip, int layer, int load, int store,
            float clearDepth, int clearStencil);
    ZPAPI void zp_pass_depth_resolve(unsigned int texture);
    /* RenderPassDesc::stencilLoad, after zp_pass_depth (which sets depth and stencil alike) */
    ZPAPI void zp_pass_stencil_load(int load);
    /* RenderPassDesc::swapchain: the pass draws to that window (zp_swapchain_create) instead of the
     * main one. */
    ZPAPI void zp_pass_swapchain(unsigned int swapchain);
    /* the window (with its depth buffer), cleared to the color */
    ZPAPI void zp_pass_window(float r, float g, float b, float a, float clearDepth);
    /* Driver::beginRenderPass */
    ZPAPI void zp_pass_open(void);
    /* Driver::endRenderPass */
    ZPAPI void zp_pass_close(void);
    ZPAPI void zp_viewport(float x, float y, float width, float height, float minDepth,
            float maxDepth);
    ZPAPI void zp_scissor(int x, int y, int width, int height);
    ZPAPI void zp_set_stencil_reference(int reference);
    /* the color of ZP_BLEND_CONSTANT_COLOR, inside a pass */
    ZPAPI void zp_blend_constants(float r, float g, float b, float a);
    /* Driver::setPushConstants: float, int, uint or bool scalars of the shaders' push_constant
     * blocks; offset in bytes. */
    ZPAPI void zp_set_push_constants_f32(int offset, const float* data, int count);
    ZPAPI void zp_set_push_constants_i32(int offset, const int* data, int count);
    /* Driver::pushDebugGroup, popDebugGroup: name the commands in between for GPU debuggers. */
    ZPAPI void zp_push_debug_group(const char* name);
    ZPAPI void zp_pop_debug_group(void);

    /* ---- command lists (Caps::commandLists) ---- */
    /* Driver::createCommandList: a ZpQueue; 0 when there are none. */
    ZPAPI unsigned int zp_command_list_create(int queue);
    /* Driver::setCommandList: the thread records into the list from now on; 0 sends it back to the
     * frame's own list. */
    ZPAPI void zp_command_list_set(unsigned int list);
    /* Driver::waitCommandList: the thread's list starts after every command of other. */
    ZPAPI void zp_command_list_wait(unsigned int other);

    /* ---- extra windows ---- */
    /* Driver::createSwapchain: a window of its own drawn to by passes with zp_pass_swapchain
     * (Caps::multipleWindows); 0 on error. */
    ZPAPI unsigned int zp_swapchain_create(const char* title, int width, int height);
    ZPAPI void zp_swapchain_destroy(unsigned int swapchain);
    ZPAPI int zp_swapchain_width(unsigned int swapchain);
    ZPAPI int zp_swapchain_height(unsigned int swapchain);
    /* Driver::readPixels of an extra window */
    ZPAPI bool zp_swapchain_read_pixels(unsigned int swapchain, int x, int y, int width, int height,
            unsigned char* rgba, int capacity);

    /* ---- binding and drawing ---- */
    /* Driver::bindPipeline, bindVertexBuffer, bindIndexBuffer, bindUniformBuffer, bindTexture */
    ZPAPI void zp_bind_pipeline(unsigned int pipeline);
    ZPAPI void zp_bind_vertex_buffer(int slot, unsigned int buffer, int offset);
    ZPAPI void zp_bind_index_buffer(unsigned int buffer);
    ZPAPI void zp_bind_uniform_buffer(int slot, unsigned int buffer, int offset, int size);
    ZPAPI void zp_bind_texture(int slot, unsigned int texture, unsigned int sampler);
    /* Driver::bindTextureMip: one mip level as a texture of that level only (the shader reads it as
     * level 0). */
    ZPAPI void zp_bind_texture_mip(int slot, unsigned int texture, int mip, unsigned int sampler);
    /* Driver::draw (a nonzero firstInstance needs Caps::baseInstance) */
    ZPAPI void zp_draw(int vertexCount, int firstVertex, int instanceCount, int firstInstance);
    /* Driver::drawIndexed (a nonzero baseVertex needs Caps::baseVertex) */
    ZPAPI void zp_draw_indexed(int indexCount, int firstIndex, int instanceCount, int baseVertex,
            int firstInstance);
    ZPAPI void zp_draw_indirect(unsigned int arguments, int offset, int drawCount, int stride);
    ZPAPI void zp_draw_indexed_indirect(unsigned int arguments, int offset, int drawCount,
            int stride);
    /* Driver::drawIndirectCount, drawIndexedIndirectCount: the number of draws is read by the GPU
     * from the uint at countOffset of count, never more than maxDrawCount. */
    ZPAPI void zp_draw_indirect_count(unsigned int arguments, int offset, unsigned int count,
            int countOffset, int maxDrawCount, int stride);
    ZPAPI void zp_draw_indexed_indirect_count(unsigned int arguments, int offset,
            unsigned int count, int countOffset, int maxDrawCount, int stride);
    /* Driver::drawMesh: x * y * z task groups, or mesh groups when there is no task shader. */
    ZPAPI void zp_draw_mesh(int x, int y, int z);
    /* Driver::drawMeshIndirect: drawCount records of three uints x, y, z, stride bytes apart (0:
     * packed) */
    ZPAPI void zp_draw_mesh_indirect(unsigned int arguments, int offset, int drawCount, int stride);
    /* Driver::drawFeedback: outside any pass, runs the bound feedback pipeline over vertexCount
       points without rasterizing and captures its feedback varyings, interleaved, into output. */
    ZPAPI void zp_draw_feedback(unsigned int output, int offset, int size, int vertexCount);

    /* ---- compute ---- */
    /* Driver::beginComputePass */
    ZPAPI void zp_compute_begin(void);
    ZPAPI void zp_bind_storage_buffer(int slot, unsigned int buffer, int offset, int size);
    ZPAPI void zp_bind_storage_texture(int slot, unsigned int texture, int mip, int access);
    ZPAPI void zp_dispatch(int x, int y, int z);
    /* the group counts read by the GPU from a buffer at a byte offset: three uints x, y, z; the
     * offset is a multiple of 4 */
    ZPAPI void zp_dispatch_indirect(unsigned int buffer, int offset);
    /* Driver::endComputePass */
    ZPAPI void zp_compute_end(void);

    /* ---- ray queries (Caps::rayQuery), outside passes ----
       A bottom level holds the triangles of one vertex buffer: positions of 3 floats at
       vertexOffset, vertexStride apart (stride at least 12, stride and offset multiples of 4), and,
       when indexBuffer is not 0, the indices of that index buffer's own format from indexOffset;
       the corners come in threes. With allowUpdate, zp_accel_refit takes the moved vertices of the
       same buffers; the top levels that hold it are built again after. A top level holds up to
       maxInstances bottom levels, placed by zp_accel_build_top: per instance 12 floats in
       transforms (the rows of a 3x4 object-to-world matrix) and 4 ints in instances (the bottom
       level, an id of 24 bits, a mask of 8 bits, and 1 to draw both faces). Shaders read a top
       level as layout(set = 5, binding = slot) uniform accelerationStructureEXT, bound with
       zp_bind_accel (slot 0 to 3). */
    /* Driver::createAccelerationStructure */
    ZPAPI unsigned int zp_accel_bottom(unsigned int vertexBuffer, int vertexOffset,
            int vertexStride, int vertexCount, unsigned int indexBuffer, int indexOffset,
            int indexCount, bool opaque, bool allowUpdate);
    ZPAPI unsigned int zp_accel_top(int maxInstances);
    /* Driver::buildTopLevel */
    ZPAPI bool zp_accel_build_top(unsigned int top, const float* transforms, int transformCapacity,
            const int* instances, int instanceCapacity, int count);
    /* Driver::refitBottomLevel */
    ZPAPI void zp_accel_refit(unsigned int bottom);
    ZPAPI void zp_accel_destroy(unsigned int accel);
    /* Driver::bindAccelerationStructure */
    ZPAPI void zp_bind_accel(int slot, unsigned int top);

    /* ---- readback (tests and screenshots). Texture 0 is the window, read with the top row first.
       capacity is the length of the array, checked before anything is written. ---- */
    /* Driver::readPixels: RGBA8 rows of the rectangle */
    ZPAPI bool zp_read_pixels(unsigned int texture, int x, int y, int width, int height,
            unsigned char* rgba, int capacity);
    /* Driver::readBuffer: count values from the byte offset of a buffer */
    ZPAPI bool zp_read_buffer_f32(unsigned int buffer, int offset, float* data, int count,
            int capacity);
    ZPAPI bool zp_read_buffer_i32(unsigned int buffer, int offset, int* data, int count,
            int capacity);
    /* the window as a PNG file (RGB) */
    ZPAPI bool zp_screenshot(const char* path);
    /* Driver::requestReadback: asks, outside a pass, for the rectangle of an RGBA8 texture as it is
       now and answers with an id (0: it could not); zp_readback_get copies the pixels into rgba
       (width * height * 4 bytes) when the GPU has them and says so; it never waits, and false means
       try again in a later frame. The rows are the texture's, no flip. */
    ZPAPI unsigned int zp_readback_begin(unsigned int texture, int x, int y, int width, int height);
    /* Driver::requestBufferReadback: size bytes from the offset of a buffer, read with
     * zp_readback_get */
    ZPAPI unsigned int zp_buffer_readback_begin(unsigned int buffer, int offset, int size);
    /* Driver::readbackResult */
    ZPAPI bool zp_readback_get(unsigned int id, unsigned char* rgba, int capacity);
    /* Driver::destroy of a readback: gives the id back, taken or not */
    ZPAPI void zp_readback_free(unsigned int id);

    /* ---- input of the main window (zen_plataform; keys and buttons as in platform.h) ---- */
    ZPAPI bool zp_key_down(int key);
    ZPAPI bool zp_key_pressed(int key);
    ZPAPI bool zp_key_released(int key);
    ZPAPI bool zp_mouse_down(int button);
    ZPAPI bool zp_mouse_pressed(int button);
    ZPAPI float zp_mouse_x(void);
    ZPAPI float zp_mouse_y(void);
    ZPAPI float zp_mouse_dx(void);
    ZPAPI float zp_mouse_dy(void);
    ZPAPI float zp_mouse_wheel(void);

#ifdef __cplusplus
}
#endif

#endif
