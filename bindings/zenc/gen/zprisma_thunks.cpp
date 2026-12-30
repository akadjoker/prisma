#include <zprisma.h>

#include <native.hpp>

using zvm::Slot;
namespace n = zvm::nat;

namespace
{
inline int32_t clampCount(int32_t count, int32_t length) { return count < length ? count : length; }

void t_zp_set_headless(Slot* a) { zp_set_headless(a[0].u64 != 0); }

void t_zp_set_async_queues(Slot* a) { zp_set_async_queues(a[0].u64 != 0); }

void t_zp_set_web_profile(Slot* a) { zp_set_web_profile(a[0].u64 != 0); }

void t_zp_set_window_color_space(Slot* a) { zp_set_window_color_space(zc::cnum(a[0].i32)); }

void t_zp_set_pipeline_cache_folder(Slot* a) { zp_set_pipeline_cache_folder(n::cstr(a + 0)); }

void t_zp_is_driver_supported(Slot* a)
{
    n::setUnsigned(a[0], zp_is_driver_supported(zc::cnum(a[0].i32)));
}

void t_zp_open(Slot* a)
{
    n::setUnsigned(a[0], zp_open(zc::cnum(a[0].i32), n::cstr(a + 1), zc::cnum(a[3].i32),
                                 zc::cnum(a[4].i32), a[5].u64 != 0));
}

void t_zp_close(Slot*) { zp_close(); }

void t_zp_error(Slot* a)
{
    const int32_t c1 = clampCount(a[1].i32, n::arrLen<unsigned char>(a[0]));
    n::setInt(a[0], zp_error(n::arr<unsigned char>(a[0]), c1));
}

void t_zp_driver_type(Slot* a) { n::setInt(a[0], zp_driver_type()); }

void t_zp_should_close(Slot* a) { n::setUnsigned(a[0], zp_should_close()); }

void t_zp_set_should_close(Slot* a) { zp_set_should_close(a[0].u64 != 0); }

void t_zp_width(Slot* a) { n::setInt(a[0], zp_width()); }

void t_zp_height(Slot* a) { n::setInt(a[0], zp_height()); }

void t_zp_time(Slot* a) { n::setF64(a[0], zp_time()); }

void t_zp_set_vsync(Slot* a) { zp_set_vsync(a[0].u64 != 0, a[1].u64 != 0); }

void t_zp_device_lost(Slot* a) { n::setUnsigned(a[0], zp_device_lost()); }

void t_zp_release_surface(Slot*) { zp_release_surface(); }

void t_zp_save_pipeline_cache(Slot*) { zp_save_pipeline_cache(); }

void t_zp_window_color_space(Slot* a) { n::setInt(a[0], zp_window_color_space()); }

void t_zp_memory_budget(Slot* a) { n::setF64(a[0], zp_memory_budget()); }

void t_zp_memory_usage(Slot* a) { n::setF64(a[0], zp_memory_usage()); }

void t_zp_caps_gles(Slot* a) { n::setUnsigned(a[0], zp_caps_gles()); }

void t_zp_caps_version_major(Slot* a) { n::setInt(a[0], zp_caps_version_major()); }

void t_zp_caps_version_minor(Slot* a) { n::setInt(a[0], zp_caps_version_minor()); }

void t_zp_caps_compute(Slot* a) { n::setUnsigned(a[0], zp_caps_compute()); }

void t_zp_caps_geometry_shaders(Slot* a) { n::setUnsigned(a[0], zp_caps_geometry_shaders()); }

void t_zp_caps_tessellation(Slot* a) { n::setUnsigned(a[0], zp_caps_tessellation()); }

void t_zp_caps_multiple_windows(Slot* a) { n::setUnsigned(a[0], zp_caps_multiple_windows()); }

void t_zp_caps_indirect_draw(Slot* a) { n::setUnsigned(a[0], zp_caps_indirect_draw()); }

void t_zp_caps_indirect_count(Slot* a) { n::setUnsigned(a[0], zp_caps_indirect_count()); }

void t_zp_caps_base_vertex(Slot* a) { n::setUnsigned(a[0], zp_caps_base_vertex()); }

void t_zp_caps_base_instance(Slot* a) { n::setUnsigned(a[0], zp_caps_base_instance()); }

void t_zp_caps_transform_feedback(Slot* a) { n::setUnsigned(a[0], zp_caps_transform_feedback()); }

void t_zp_caps_storage_buffers_in_graphics(Slot* a)
{
    n::setUnsigned(a[0], zp_caps_storage_buffers_in_graphics());
}

void t_zp_caps_storage_writes_in_graphics(Slot* a)
{
    n::setUnsigned(a[0], zp_caps_storage_writes_in_graphics());
}

void t_zp_caps_storage_writes_in_vertex_stages(Slot* a)
{
    n::setUnsigned(a[0], zp_caps_storage_writes_in_vertex_stages());
}

void t_zp_caps_debug_output(Slot* a) { n::setUnsigned(a[0], zp_caps_debug_output()); }

void t_zp_caps_float_color_targets(Slot* a) { n::setUnsigned(a[0], zp_caps_float_color_targets()); }

void t_zp_caps_half_float_color_targets(Slot* a)
{
    n::setUnsigned(a[0], zp_caps_half_float_color_targets());
}

void t_zp_caps_float_linear_filtering(Slot* a)
{
    n::setUnsigned(a[0], zp_caps_float_linear_filtering());
}

void t_zp_caps_wireframe(Slot* a) { n::setUnsigned(a[0], zp_caps_wireframe()); }

void t_zp_caps_independent_blend(Slot* a) { n::setUnsigned(a[0], zp_caps_independent_blend()); }

void t_zp_caps_texture_bc(Slot* a) { n::setUnsigned(a[0], zp_caps_texture_bc()); }

void t_zp_caps_texture_etc2(Slot* a) { n::setUnsigned(a[0], zp_caps_texture_etc2()); }

void t_zp_caps_texture_astc(Slot* a) { n::setUnsigned(a[0], zp_caps_texture_astc()); }

void t_zp_caps_cube_arrays(Slot* a) { n::setUnsigned(a[0], zp_caps_cube_arrays()); }

void t_zp_caps_compressed_texture_copy(Slot* a)
{
    n::setUnsigned(a[0], zp_caps_compressed_texture_copy());
}

void t_zp_caps_occlusion_queries(Slot* a) { n::setUnsigned(a[0], zp_caps_occlusion_queries()); }

void t_zp_caps_timer_queries(Slot* a) { n::setUnsigned(a[0], zp_caps_timer_queries()); }

void t_zp_caps_pipeline_cache(Slot* a) { n::setUnsigned(a[0], zp_caps_pipeline_cache()); }

void t_zp_caps_bindless(Slot* a) { n::setUnsigned(a[0], zp_caps_bindless()); }

void t_zp_caps_max_bindless_textures(Slot* a) { n::setInt(a[0], zp_caps_max_bindless_textures()); }

void t_zp_caps_max_bindless_samplers(Slot* a) { n::setInt(a[0], zp_caps_max_bindless_samplers()); }

void t_zp_caps_buffer_address(Slot* a) { n::setUnsigned(a[0], zp_caps_buffer_address()); }

void t_zp_caps_memoryless_targets(Slot* a) { n::setUnsigned(a[0], zp_caps_memoryless_targets()); }

void t_zp_caps_texture_views(Slot* a) { n::setUnsigned(a[0], zp_caps_texture_views()); }

void t_zp_caps_command_lists(Slot* a) { n::setUnsigned(a[0], zp_caps_command_lists()); }

void t_zp_caps_memory_budget(Slot* a) { n::setUnsigned(a[0], zp_caps_memory_budget()); }

void t_zp_caps_memory_aliasing(Slot* a) { n::setUnsigned(a[0], zp_caps_memory_aliasing()); }

void t_zp_caps_depth_clamp(Slot* a) { n::setUnsigned(a[0], zp_caps_depth_clamp()); }

void t_zp_caps_depth_bias_clamp(Slot* a) { n::setUnsigned(a[0], zp_caps_depth_bias_clamp()); }

void t_zp_caps_sample_shading(Slot* a) { n::setUnsigned(a[0], zp_caps_sample_shading()); }

void t_zp_caps_dual_source_blend(Slot* a) { n::setUnsigned(a[0], zp_caps_dual_source_blend()); }

void t_zp_caps_mesh_shaders(Slot* a) { n::setUnsigned(a[0], zp_caps_mesh_shaders()); }

void t_zp_caps_max_mesh_groups(Slot* a) { n::setInt(a[0], zp_caps_max_mesh_groups()); }

void t_zp_caps_ray_query(Slot* a) { n::setUnsigned(a[0], zp_caps_ray_query()); }

void t_zp_caps_async_compute(Slot* a) { n::setUnsigned(a[0], zp_caps_async_compute()); }

void t_zp_caps_async_transfer(Slot* a) { n::setUnsigned(a[0], zp_caps_async_transfer()); }

void t_zp_caps_max_texture_size(Slot* a) { n::setInt(a[0], zp_caps_max_texture_size()); }

void t_zp_caps_max_cube_texture_size(Slot* a) { n::setInt(a[0], zp_caps_max_cube_texture_size()); }

void t_zp_caps_max_3d_texture_size(Slot* a) { n::setInt(a[0], zp_caps_max_3d_texture_size()); }

void t_zp_caps_max_array_layers(Slot* a) { n::setInt(a[0], zp_caps_max_array_layers()); }

void t_zp_caps_max_texture_bindings(Slot* a) { n::setInt(a[0], zp_caps_max_texture_bindings()); }

void t_zp_caps_max_stage_textures(Slot* a) { n::setInt(a[0], zp_caps_max_stage_textures()); }

void t_zp_caps_max_uniform_bindings(Slot* a) { n::setInt(a[0], zp_caps_max_uniform_bindings()); }

void t_zp_caps_max_stage_uniform_blocks(Slot* a)
{
    n::setInt(a[0], zp_caps_max_stage_uniform_blocks());
}

void t_zp_caps_max_uniform_block_size(Slot* a)
{
    n::setInt(a[0], zp_caps_max_uniform_block_size());
}

void t_zp_caps_max_vertex_stride(Slot* a) { n::setInt(a[0], zp_caps_max_vertex_stride()); }

void t_zp_caps_max_color_targets(Slot* a) { n::setInt(a[0], zp_caps_max_color_targets()); }

void t_zp_caps_max_samples(Slot* a) { n::setInt(a[0], zp_caps_max_samples()); }

void t_zp_caps_max_patch_control_points(Slot* a)
{
    n::setInt(a[0], zp_caps_max_patch_control_points());
}

void t_zp_caps_uniform_buffer_offset_alignment(Slot* a)
{
    n::setInt(a[0], zp_caps_uniform_buffer_offset_alignment());
}

void t_zp_caps_storage_buffer_offset_alignment(Slot* a)
{
    n::setInt(a[0], zp_caps_storage_buffer_offset_alignment());
}

void t_zp_caps_max_compute_storage_buffers(Slot* a)
{
    n::setInt(a[0], zp_caps_max_compute_storage_buffers());
}

void t_zp_caps_max_compute_storage_textures(Slot* a)
{
    n::setInt(a[0], zp_caps_max_compute_storage_textures());
}

void t_zp_caps_max_compute_invocations(Slot* a)
{
    n::setInt(a[0], zp_caps_max_compute_invocations());
}

void t_zp_caps_max_compute_output_resources(Slot* a)
{
    n::setInt(a[0], zp_caps_max_compute_output_resources());
}

void t_zp_caps_max_anisotropy(Slot* a) { n::setF32(a[0], zp_caps_max_anisotropy()); }

void t_zp_buffer_create(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_buffer_create(zc::cnum(a[0].i32), zc::cnum(a[1].i32),
                            zc::cnum(a[2].i32), zc::cnum(a[3].i32))));
}

void t_zp_buffer_update_f32(Slot* a)
{
    const int32_t c3 = clampCount(a[3].i32, n::arrLen<float>(a[2]));
    zp_buffer_update_f32(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            n::arr<float>(a[2]), c3);
}

void t_zp_buffer_update_i32(Slot* a)
{
    const int32_t c3 = clampCount(a[3].i32, n::arrLen<int>(a[2]));
    zp_buffer_update_i32(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32), n::arr<int>(a[2]),
            c3);
}

void t_zp_buffer_update_u16(Slot* a)
{
    const int32_t c3 = clampCount(a[3].i32, n::arrLen<unsigned short>(a[2]));
    zp_buffer_update_u16(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            n::arr<unsigned short>(a[2]), c3);
}

void t_zp_buffer_update_u8(Slot* a)
{
    const int32_t c3 = clampCount(a[3].i32, n::arrLen<unsigned char>(a[2]));
    zp_buffer_update_u8(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            n::arr<unsigned char>(a[2]), c3);
}

void t_zp_buffer_replace_f32(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<float>(a[1]));
    zp_buffer_replace_f32(static_cast<unsigned int>(a[0].i32), n::arr<float>(a[1]), c2);
}

void t_zp_buffer_replace_i32(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<int>(a[1]));
    zp_buffer_replace_i32(static_cast<unsigned int>(a[0].i32), n::arr<int>(a[1]), c2);
}

void t_zp_buffer_replace_u16(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<unsigned short>(a[1]));
    zp_buffer_replace_u16(static_cast<unsigned int>(a[0].i32), n::arr<unsigned short>(a[1]), c2);
}

void t_zp_buffer_replace_u8(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<unsigned char>(a[1]));
    zp_buffer_replace_u8(static_cast<unsigned int>(a[0].i32), n::arr<unsigned char>(a[1]), c2);
}

void t_zp_buffer_map(Slot* a)
{
    n::setUnsigned(a[0], zp_buffer_map(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
                                 zc::cnum(a[2].i32)));
}

void t_zp_buffer_map_write_f32(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<float>(a[1]));
    zp_buffer_map_write_f32(zc::cnum(a[0].i32), n::arr<float>(a[1]), c2);
}

void t_zp_buffer_map_write_i32(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<int>(a[1]));
    zp_buffer_map_write_i32(zc::cnum(a[0].i32), n::arr<int>(a[1]), c2);
}

void t_zp_buffer_map_write_u16(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<unsigned short>(a[1]));
    zp_buffer_map_write_u16(zc::cnum(a[0].i32), n::arr<unsigned short>(a[1]), c2);
}

void t_zp_buffer_map_write_u8(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<unsigned char>(a[1]));
    zp_buffer_map_write_u8(zc::cnum(a[0].i32), n::arr<unsigned char>(a[1]), c2);
}

void t_zp_buffer_unmap(Slot* a) { zp_buffer_unmap(static_cast<unsigned int>(a[0].i32)); }

void t_zp_copy_buffer(Slot* a)
{
    zp_copy_buffer(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            static_cast<unsigned int>(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32));
}

void t_zp_fill_buffer(Slot* a)
{
    zp_fill_buffer(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32));
}

void t_zp_buffer_address(Slot* a)
{
    n::setInt(a[0], zp_buffer_address(static_cast<unsigned int>(a[0].i32)));
}

void t_zp_buffer_destroy(Slot* a) { zp_buffer_destroy(static_cast<unsigned int>(a[0].i32)); }

void t_zp_texture_create(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_texture_create(zc::cnum(a[0].i32), zc::cnum(a[1].i32),
                            zc::cnum(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32),
                            zc::cnum(a[5].i32), zc::cnum(a[6].i32), zc::cnum(a[7].i32))));
}

void t_zp_texture_create_ex(Slot* a)
{
    const int32_t c10 = clampCount(a[10].i32, n::arrLen<int>(a[9]));
    n::setInt(a[0],
            static_cast<int32_t>(zp_texture_create_ex(zc::cnum(a[0].i32), zc::cnum(a[1].i32),
                    zc::cnum(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32), zc::cnum(a[5].i32),
                    zc::cnum(a[6].i32), zc::cnum(a[7].i32), static_cast<unsigned int>(a[8].i32),
                    n::arr<int>(a[9]), c10)));
}

void t_zp_texture_prepare(Slot* a)
{
    zp_texture_prepare(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32), zc::cnum(a[4].i32), zc::cnum(a[5].i32), zc::cnum(a[6].i32),
            zc::cnum(a[7].i32));
}

void t_zp_texture_view(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_texture_view(static_cast<unsigned int>(a[0].i32),
                            zc::cnum(a[1].i32), n::cstr(a + 2))));
}

void t_zp_texture_update(Slot* a)
{
    const int32_t c4 = clampCount(a[4].i32, n::arrLen<unsigned char>(a[3]));
    zp_texture_update(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            n::arr<unsigned char>(a[3]), c4);
}

void t_zp_texture_update_region(Slot* a)
{
    const int32_t c8 = clampCount(a[8].i32, n::arrLen<unsigned char>(a[7]));
    zp_texture_update_region(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32), zc::cnum(a[5].i32),
            zc::cnum(a[6].i32), n::arr<unsigned char>(a[7]), c8);
}

void t_zp_texture_update_region_ex(Slot* a)
{
    const int32_t c11 = clampCount(a[11].i32, n::arrLen<unsigned char>(a[10]));
    zp_texture_update_region_ex(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32), zc::cnum(a[5].i32),
            zc::cnum(a[6].i32), zc::cnum(a[7].i32), zc::cnum(a[8].i32), zc::cnum(a[9].i32),
            n::arr<unsigned char>(a[10]), c11);
}

void t_zp_texture_update_f32(Slot* a)
{
    const int32_t c4 = clampCount(a[4].i32, n::arrLen<float>(a[3]));
    zp_texture_update_f32(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            zc::cnum(a[2].i32), n::arr<float>(a[3]), c4);
}

void t_zp_texture_update_region_f32(Slot* a)
{
    const int32_t c8 = clampCount(a[8].i32, n::arrLen<float>(a[7]));
    zp_texture_update_region_f32(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32), zc::cnum(a[5].i32),
            zc::cnum(a[6].i32), n::arr<float>(a[7]), c8);
}

void t_zp_texture_update_region_i32(Slot* a)
{
    const int32_t c8 = clampCount(a[8].i32, n::arrLen<int>(a[7]));
    zp_texture_update_region_i32(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32), zc::cnum(a[5].i32),
            zc::cnum(a[6].i32), n::arr<int>(a[7]), c8);
}

void t_zp_texture_generate_mipmaps(Slot* a)
{
    zp_texture_generate_mipmaps(static_cast<unsigned int>(a[0].i32));
}

void t_zp_copy_texture(Slot* a)
{
    zp_copy_texture(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32), zc::cnum(a[4].i32), static_cast<unsigned int>(a[5].i32),
            zc::cnum(a[6].i32), zc::cnum(a[7].i32), zc::cnum(a[8].i32), zc::cnum(a[9].i32),
            zc::cnum(a[10].i32), zc::cnum(a[11].i32));
}

void t_zp_texture_clear_depth(Slot* a)
{
    zp_texture_clear_depth(static_cast<unsigned int>(a[0].i32), n::f32(a[1]));
}

void t_zp_bindless_texture_index(Slot* a)
{
    n::setInt(a[0], zp_bindless_texture_index(static_cast<unsigned int>(a[0].i32)));
}

void t_zp_bindless_sampler_index(Slot* a)
{
    n::setInt(a[0], zp_bindless_sampler_index(static_cast<unsigned int>(a[0].i32)));
}

void t_zp_texture_destroy(Slot* a) { zp_texture_destroy(static_cast<unsigned int>(a[0].i32)); }

void t_zp_sampler_create(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_sampler_create(zc::cnum(a[0].i32), zc::cnum(a[1].i32),
                            zc::cnum(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32),
                            zc::cnum(a[5].i32), n::f32(a[6]), zc::cnum(a[7].i32))));
}

void t_zp_sampler_destroy(Slot* a) { zp_sampler_destroy(static_cast<unsigned int>(a[0].i32)); }

void t_zp_query_create(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_query_create(zc::cnum(a[0].i32))));
}

void t_zp_query_destroy(Slot* a) { zp_query_destroy(static_cast<unsigned int>(a[0].i32)); }

void t_zp_query_begin(Slot* a) { zp_query_begin(static_cast<unsigned int>(a[0].i32)); }

void t_zp_query_end(Slot* a) { zp_query_end(static_cast<unsigned int>(a[0].i32)); }

void t_zp_query_result(Slot* a)
{
    n::setF64(a[0], zp_query_result(static_cast<unsigned int>(a[0].i32), a[1].u64 != 0));
}

void t_zp_shader_load(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_shader_load(n::cstr(a + 0))));
}

void t_zp_shader_load_memory(Slot* a)
{
    const int32_t c1 = clampCount(a[1].i32, n::arrLen<unsigned char>(a[0]));
    n::setInt(a[0], static_cast<int32_t>(zp_shader_load_memory(n::arr<unsigned char>(a[0]), c1)));
}

void t_zp_shader_destroy(Slot* a) { zp_shader_destroy(static_cast<unsigned int>(a[0].i32)); }

void t_zp_pipeline_begin(Slot* a)
{
    zp_pipeline_begin(static_cast<unsigned int>(a[0].i32), static_cast<unsigned int>(a[1].i32));
}

void t_zp_pipeline_geometry(Slot* a) { zp_pipeline_geometry(static_cast<unsigned int>(a[0].i32)); }

void t_zp_pipeline_begin_mesh(Slot* a)
{
    zp_pipeline_begin_mesh(static_cast<unsigned int>(a[0].i32), static_cast<unsigned int>(a[1].i32),
            static_cast<unsigned int>(a[2].i32));
}

void t_zp_pipeline_tessellation(Slot* a)
{
    zp_pipeline_tessellation(static_cast<unsigned int>(a[0].i32),
            static_cast<unsigned int>(a[1].i32), zc::cnum(a[2].i32));
}

void t_zp_pipeline_vertex_buffer(Slot* a)
{
    zp_pipeline_vertex_buffer(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32));
}

void t_zp_pipeline_attribute(Slot* a)
{
    zp_pipeline_attribute(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32));
}

void t_zp_pipeline_topology(Slot* a) { zp_pipeline_topology(zc::cnum(a[0].i32)); }

void t_zp_pipeline_raster(Slot* a)
{
    zp_pipeline_raster(zc::cnum(a[0].i32), zc::cnum(a[1].i32), a[2].u64 != 0);
}

void t_zp_pipeline_depth(Slot* a)
{
    zp_pipeline_depth(a[0].u64 != 0, a[1].u64 != 0, zc::cnum(a[2].i32));
}

void t_zp_pipeline_depth_bias(Slot* a) { zp_pipeline_depth_bias(n::f32(a[0]), n::f32(a[1])); }

void t_zp_pipeline_depth_clamp(Slot* a) { zp_pipeline_depth_clamp(a[0].u64 != 0); }

void t_zp_pipeline_depth_bias_clamp(Slot* a) { zp_pipeline_depth_bias_clamp(n::f32(a[0])); }

void t_zp_pipeline_min_sample_shading(Slot* a) { zp_pipeline_min_sample_shading(n::f32(a[0])); }

void t_zp_pipeline_alpha_to_coverage(Slot* a) { zp_pipeline_alpha_to_coverage(a[0].u64 != 0); }

void t_zp_pipeline_stencil(Slot* a)
{
    zp_pipeline_stencil(a[0].u64 != 0, zc::cnum(a[1].i32), zc::cnum(a[2].i32), zc::cnum(a[3].i32),
            zc::cnum(a[4].i32), zc::cnum(a[5].i32), zc::cnum(a[6].i32));
}

void t_zp_pipeline_stencil_back(Slot* a)
{
    zp_pipeline_stencil_back(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32));
}

void t_zp_pipeline_blend(Slot* a)
{
    zp_pipeline_blend(zc::cnum(a[0].i32), a[1].u64 != 0, zc::cnum(a[2].i32), zc::cnum(a[3].i32),
            zc::cnum(a[4].i32), zc::cnum(a[5].i32), zc::cnum(a[6].i32), zc::cnum(a[7].i32),
            zc::cnum(a[8].i32));
}

void t_zp_pipeline_targets_window(Slot*) { zp_pipeline_targets_window(); }

void t_zp_pipeline_target_color(Slot* a)
{
    zp_pipeline_target_color(zc::cnum(a[0].i32), zc::cnum(a[1].i32));
}

void t_zp_pipeline_target_depth(Slot* a) { zp_pipeline_target_depth(zc::cnum(a[0].i32)); }

void t_zp_pipeline_samples(Slot* a) { zp_pipeline_samples(zc::cnum(a[0].i32)); }

void t_zp_pipeline_feedback_varying(Slot* a) { zp_pipeline_feedback_varying(n::cstr(a + 0)); }

void t_zp_pipeline_specialization_float(Slot* a)
{
    zp_pipeline_specialization_float(zc::cnum(a[0].i32), n::f32(a[1]));
}

void t_zp_pipeline_specialization_int(Slot* a)
{
    zp_pipeline_specialization_int(zc::cnum(a[0].i32), zc::cnum(a[1].i32));
}

void t_zp_pipeline_make(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_pipeline_make(n::cstr(a + 0))));
}

void t_zp_pipeline_make_deferred(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_pipeline_make_deferred(n::cstr(a + 0))));
}

void t_zp_pipeline_status(Slot* a)
{
    n::setInt(a[0], zp_pipeline_status(static_cast<unsigned int>(a[0].i32)));
}

void t_zp_compute_pipeline_begin(Slot* a)
{
    zp_compute_pipeline_begin(static_cast<unsigned int>(a[0].i32));
}

void t_zp_compute_pipeline_specialization_float(Slot* a)
{
    zp_compute_pipeline_specialization_float(zc::cnum(a[0].i32), n::f32(a[1]));
}

void t_zp_compute_pipeline_specialization_int(Slot* a)
{
    zp_compute_pipeline_specialization_int(zc::cnum(a[0].i32), zc::cnum(a[1].i32));
}

void t_zp_compute_pipeline_make(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_compute_pipeline_make(n::cstr(a + 0))));
}

void t_zp_pipeline_destroy(Slot* a) { zp_pipeline_destroy(static_cast<unsigned int>(a[0].i32)); }

void t_zp_frame_begin(Slot*) { zp_frame_begin(); }

void t_zp_frame_end(Slot*) { zp_frame_end(); }

void t_zp_present(Slot*) { zp_present(); }

void t_zp_pass_begin(Slot*) { zp_pass_begin(); }

void t_zp_pass_color(Slot* a)
{
    zp_pass_color(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32), zc::cnum(a[4].i32), zc::cnum(a[5].i32), n::f32(a[6]), n::f32(a[7]),
            n::f32(a[8]), n::f32(a[9]));
}

void t_zp_pass_resolve(Slot* a)
{
    zp_pass_resolve(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32));
}

void t_zp_pass_depth(Slot* a)
{
    zp_pass_depth(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32), zc::cnum(a[4].i32), n::f32(a[5]), zc::cnum(a[6].i32));
}

void t_zp_pass_depth_resolve(Slot* a)
{
    zp_pass_depth_resolve(static_cast<unsigned int>(a[0].i32));
}

void t_zp_pass_stencil_load(Slot* a) { zp_pass_stencil_load(zc::cnum(a[0].i32)); }

void t_zp_pass_swapchain(Slot* a) { zp_pass_swapchain(static_cast<unsigned int>(a[0].i32)); }

void t_zp_pass_window(Slot* a)
{
    zp_pass_window(n::f32(a[0]), n::f32(a[1]), n::f32(a[2]), n::f32(a[3]), n::f32(a[4]));
}

void t_zp_pass_open(Slot*) { zp_pass_open(); }

void t_zp_pass_close(Slot*) { zp_pass_close(); }

void t_zp_viewport(Slot* a)
{
    zp_viewport(n::f32(a[0]), n::f32(a[1]), n::f32(a[2]), n::f32(a[3]), n::f32(a[4]), n::f32(a[5]));
}

void t_zp_scissor(Slot* a)
{
    zp_scissor(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32), zc::cnum(a[3].i32));
}

void t_zp_set_stencil_reference(Slot* a) { zp_set_stencil_reference(zc::cnum(a[0].i32)); }

void t_zp_blend_constants(Slot* a)
{
    zp_blend_constants(n::f32(a[0]), n::f32(a[1]), n::f32(a[2]), n::f32(a[3]));
}

void t_zp_set_push_constants_f32(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<float>(a[1]));
    zp_set_push_constants_f32(zc::cnum(a[0].i32), n::arr<float>(a[1]), c2);
}

void t_zp_set_push_constants_i32(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<int>(a[1]));
    zp_set_push_constants_i32(zc::cnum(a[0].i32), n::arr<int>(a[1]), c2);
}

void t_zp_push_debug_group(Slot* a) { zp_push_debug_group(n::cstr(a + 0)); }

void t_zp_pop_debug_group(Slot*) { zp_pop_debug_group(); }

void t_zp_command_list_create(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_command_list_create(zc::cnum(a[0].i32))));
}

void t_zp_command_list_set(Slot* a) { zp_command_list_set(static_cast<unsigned int>(a[0].i32)); }

void t_zp_command_list_wait(Slot* a) { zp_command_list_wait(static_cast<unsigned int>(a[0].i32)); }

void t_zp_swapchain_create(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_swapchain_create(n::cstr(a + 0), zc::cnum(a[2].i32),
                            zc::cnum(a[3].i32))));
}

void t_zp_swapchain_destroy(Slot* a) { zp_swapchain_destroy(static_cast<unsigned int>(a[0].i32)); }

void t_zp_swapchain_width(Slot* a)
{
    n::setInt(a[0], zp_swapchain_width(static_cast<unsigned int>(a[0].i32)));
}

void t_zp_swapchain_height(Slot* a)
{
    n::setInt(a[0], zp_swapchain_height(static_cast<unsigned int>(a[0].i32)));
}

void t_zp_swapchain_read_pixels(Slot* a)
{
    const int32_t c6 = clampCount(a[6].i32, n::arrLen<unsigned char>(a[5]));
    n::setUnsigned(a[0], zp_swapchain_read_pixels(static_cast<unsigned int>(a[0].i32),
                                 zc::cnum(a[1].i32), zc::cnum(a[2].i32), zc::cnum(a[3].i32),
                                 zc::cnum(a[4].i32), n::arr<unsigned char>(a[5]), c6));
}

void t_zp_bind_pipeline(Slot* a) { zp_bind_pipeline(static_cast<unsigned int>(a[0].i32)); }

void t_zp_bind_vertex_buffer(Slot* a)
{
    zp_bind_vertex_buffer(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32),
            zc::cnum(a[2].i32));
}

void t_zp_bind_index_buffer(Slot* a) { zp_bind_index_buffer(static_cast<unsigned int>(a[0].i32)); }

void t_zp_bind_uniform_buffer(Slot* a)
{
    zp_bind_uniform_buffer(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32));
}

void t_zp_bind_texture(Slot* a)
{
    zp_bind_texture(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32),
            static_cast<unsigned int>(a[2].i32));
}

void t_zp_bind_texture_mip(Slot* a)
{
    zp_bind_texture_mip(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32), zc::cnum(a[2].i32),
            static_cast<unsigned int>(a[3].i32));
}

void t_zp_draw(Slot* a)
{
    zp_draw(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32), zc::cnum(a[3].i32));
}

void t_zp_draw_indexed(Slot* a)
{
    zp_draw_indexed(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32), zc::cnum(a[3].i32),
            zc::cnum(a[4].i32));
}

void t_zp_draw_indirect(Slot* a)
{
    zp_draw_indirect(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32));
}

void t_zp_draw_indexed_indirect(Slot* a)
{
    zp_draw_indexed_indirect(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32));
}

void t_zp_draw_indirect_count(Slot* a)
{
    zp_draw_indirect_count(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            static_cast<unsigned int>(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32),
            zc::cnum(a[5].i32));
}

void t_zp_draw_indexed_indirect_count(Slot* a)
{
    zp_draw_indexed_indirect_count(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            static_cast<unsigned int>(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32),
            zc::cnum(a[5].i32));
}

void t_zp_draw_mesh(Slot* a)
{
    zp_draw_mesh(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32));
}

void t_zp_draw_mesh_indirect(Slot* a)
{
    zp_draw_mesh_indirect(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32));
}

void t_zp_draw_feedback(Slot* a)
{
    zp_draw_feedback(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32),
            zc::cnum(a[3].i32));
}

void t_zp_compute_begin(Slot*) { zp_compute_begin(); }

void t_zp_bind_storage_buffer(Slot* a)
{
    zp_bind_storage_buffer(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32));
}

void t_zp_bind_storage_texture(Slot* a)
{
    zp_bind_storage_texture(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32),
            zc::cnum(a[2].i32), zc::cnum(a[3].i32));
}

void t_zp_dispatch(Slot* a)
{
    zp_dispatch(zc::cnum(a[0].i32), zc::cnum(a[1].i32), zc::cnum(a[2].i32));
}

void t_zp_dispatch_indirect(Slot* a)
{
    zp_dispatch_indirect(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32));
}

void t_zp_compute_end(Slot*) { zp_compute_end(); }

void t_zp_accel_bottom(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_accel_bottom(static_cast<unsigned int>(a[0].i32),
                            zc::cnum(a[1].i32), zc::cnum(a[2].i32), zc::cnum(a[3].i32),
                            static_cast<unsigned int>(a[4].i32), zc::cnum(a[5].i32),
                            zc::cnum(a[6].i32), a[7].u64 != 0, a[8].u64 != 0)));
}

void t_zp_accel_top(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_accel_top(zc::cnum(a[0].i32))));
}

void t_zp_accel_build_top(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<float>(a[1]));
    const int32_t c4 = clampCount(a[4].i32, n::arrLen<int>(a[3]));
    n::setUnsigned(a[0],
            zp_accel_build_top(static_cast<unsigned int>(a[0].i32), n::arr<float>(a[1]), c2,
                    n::arr<int>(a[3]), c4, zc::cnum(a[5].i32)));
}

void t_zp_accel_refit(Slot* a) { zp_accel_refit(static_cast<unsigned int>(a[0].i32)); }

void t_zp_accel_destroy(Slot* a) { zp_accel_destroy(static_cast<unsigned int>(a[0].i32)); }

void t_zp_bind_accel(Slot* a)
{
    zp_bind_accel(zc::cnum(a[0].i32), static_cast<unsigned int>(a[1].i32));
}

void t_zp_read_pixels(Slot* a)
{
    const int32_t c6 = clampCount(a[6].i32, n::arrLen<unsigned char>(a[5]));
    n::setUnsigned(a[0], zp_read_pixels(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
                                 zc::cnum(a[2].i32), zc::cnum(a[3].i32), zc::cnum(a[4].i32),
                                 n::arr<unsigned char>(a[5]), c6));
}

void t_zp_read_buffer_f32(Slot* a)
{
    const int32_t c3 = clampCount(a[3].i32, n::arrLen<float>(a[2]));
    n::setUnsigned(a[0], zp_read_buffer_f32(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
                                 n::arr<float>(a[2]), c3, zc::cnum(a[4].i32)));
}

void t_zp_read_buffer_i32(Slot* a)
{
    const int32_t c3 = clampCount(a[3].i32, n::arrLen<int>(a[2]));
    n::setUnsigned(a[0], zp_read_buffer_i32(static_cast<unsigned int>(a[0].i32), zc::cnum(a[1].i32),
                                 n::arr<int>(a[2]), c3, zc::cnum(a[4].i32)));
}

void t_zp_screenshot(Slot* a) { n::setUnsigned(a[0], zp_screenshot(n::cstr(a + 0))); }

void t_zp_readback_begin(Slot* a)
{
    n::setInt(a[0], static_cast<int32_t>(zp_readback_begin(static_cast<unsigned int>(a[0].i32),
                            zc::cnum(a[1].i32), zc::cnum(a[2].i32), zc::cnum(a[3].i32),
                            zc::cnum(a[4].i32))));
}

void t_zp_buffer_readback_begin(Slot* a)
{
    n::setInt(a[0],
            static_cast<int32_t>(zp_buffer_readback_begin(static_cast<unsigned int>(a[0].i32),
                    zc::cnum(a[1].i32), zc::cnum(a[2].i32))));
}

void t_zp_readback_get(Slot* a)
{
    const int32_t c2 = clampCount(a[2].i32, n::arrLen<unsigned char>(a[1]));
    n::setUnsigned(a[0],
            zp_readback_get(static_cast<unsigned int>(a[0].i32), n::arr<unsigned char>(a[1]), c2));
}

void t_zp_readback_free(Slot* a) { zp_readback_free(static_cast<unsigned int>(a[0].i32)); }

void t_zp_key_down(Slot* a) { n::setUnsigned(a[0], zp_key_down(zc::cnum(a[0].i32))); }

void t_zp_key_pressed(Slot* a) { n::setUnsigned(a[0], zp_key_pressed(zc::cnum(a[0].i32))); }

void t_zp_key_released(Slot* a) { n::setUnsigned(a[0], zp_key_released(zc::cnum(a[0].i32))); }

void t_zp_mouse_down(Slot* a) { n::setUnsigned(a[0], zp_mouse_down(zc::cnum(a[0].i32))); }

void t_zp_mouse_pressed(Slot* a) { n::setUnsigned(a[0], zp_mouse_pressed(zc::cnum(a[0].i32))); }

void t_zp_mouse_x(Slot* a) { n::setF32(a[0], zp_mouse_x()); }

void t_zp_mouse_y(Slot* a) { n::setF32(a[0], zp_mouse_y()); }

void t_zp_mouse_dx(Slot* a) { n::setF32(a[0], zp_mouse_dx()); }

void t_zp_mouse_dy(Slot* a) { n::setF32(a[0], zp_mouse_dy()); }

void t_zp_mouse_wheel(Slot* a) { n::setF32(a[0], zp_mouse_wheel()); }

} // namespace

extern const zvm::NativeEntry gZprismaNatives[] = {
    { "zp_set_headless", t_zp_set_headless },
    { "zp_set_async_queues", t_zp_set_async_queues },
    { "zp_set_web_profile", t_zp_set_web_profile },
    { "zp_set_window_color_space", t_zp_set_window_color_space },
    { "zp_set_pipeline_cache_folder", t_zp_set_pipeline_cache_folder },
    { "zp_is_driver_supported", t_zp_is_driver_supported },
    { "zp_open", t_zp_open },
    { "zp_close", t_zp_close },
    { "zp_error", t_zp_error },
    { "zp_driver_type", t_zp_driver_type },
    { "zp_should_close", t_zp_should_close },
    { "zp_set_should_close", t_zp_set_should_close },
    { "zp_width", t_zp_width },
    { "zp_height", t_zp_height },
    { "zp_time", t_zp_time },
    { "zp_set_vsync", t_zp_set_vsync },
    { "zp_device_lost", t_zp_device_lost },
    { "zp_release_surface", t_zp_release_surface },
    { "zp_save_pipeline_cache", t_zp_save_pipeline_cache },
    { "zp_window_color_space", t_zp_window_color_space },
    { "zp_memory_budget", t_zp_memory_budget },
    { "zp_memory_usage", t_zp_memory_usage },
    { "zp_caps_gles", t_zp_caps_gles },
    { "zp_caps_version_major", t_zp_caps_version_major },
    { "zp_caps_version_minor", t_zp_caps_version_minor },
    { "zp_caps_compute", t_zp_caps_compute },
    { "zp_caps_geometry_shaders", t_zp_caps_geometry_shaders },
    { "zp_caps_tessellation", t_zp_caps_tessellation },
    { "zp_caps_multiple_windows", t_zp_caps_multiple_windows },
    { "zp_caps_indirect_draw", t_zp_caps_indirect_draw },
    { "zp_caps_indirect_count", t_zp_caps_indirect_count },
    { "zp_caps_base_vertex", t_zp_caps_base_vertex },
    { "zp_caps_base_instance", t_zp_caps_base_instance },
    { "zp_caps_transform_feedback", t_zp_caps_transform_feedback },
    { "zp_caps_storage_buffers_in_graphics", t_zp_caps_storage_buffers_in_graphics },
    { "zp_caps_storage_writes_in_graphics", t_zp_caps_storage_writes_in_graphics },
    { "zp_caps_storage_writes_in_vertex_stages", t_zp_caps_storage_writes_in_vertex_stages },
    { "zp_caps_debug_output", t_zp_caps_debug_output },
    { "zp_caps_float_color_targets", t_zp_caps_float_color_targets },
    { "zp_caps_half_float_color_targets", t_zp_caps_half_float_color_targets },
    { "zp_caps_float_linear_filtering", t_zp_caps_float_linear_filtering },
    { "zp_caps_wireframe", t_zp_caps_wireframe },
    { "zp_caps_independent_blend", t_zp_caps_independent_blend },
    { "zp_caps_texture_bc", t_zp_caps_texture_bc },
    { "zp_caps_texture_etc2", t_zp_caps_texture_etc2 },
    { "zp_caps_texture_astc", t_zp_caps_texture_astc },
    { "zp_caps_cube_arrays", t_zp_caps_cube_arrays },
    { "zp_caps_compressed_texture_copy", t_zp_caps_compressed_texture_copy },
    { "zp_caps_occlusion_queries", t_zp_caps_occlusion_queries },
    { "zp_caps_timer_queries", t_zp_caps_timer_queries },
    { "zp_caps_pipeline_cache", t_zp_caps_pipeline_cache },
    { "zp_caps_bindless", t_zp_caps_bindless },
    { "zp_caps_max_bindless_textures", t_zp_caps_max_bindless_textures },
    { "zp_caps_max_bindless_samplers", t_zp_caps_max_bindless_samplers },
    { "zp_caps_buffer_address", t_zp_caps_buffer_address },
    { "zp_caps_memoryless_targets", t_zp_caps_memoryless_targets },
    { "zp_caps_texture_views", t_zp_caps_texture_views },
    { "zp_caps_command_lists", t_zp_caps_command_lists },
    { "zp_caps_memory_budget", t_zp_caps_memory_budget },
    { "zp_caps_memory_aliasing", t_zp_caps_memory_aliasing },
    { "zp_caps_depth_clamp", t_zp_caps_depth_clamp },
    { "zp_caps_depth_bias_clamp", t_zp_caps_depth_bias_clamp },
    { "zp_caps_sample_shading", t_zp_caps_sample_shading },
    { "zp_caps_dual_source_blend", t_zp_caps_dual_source_blend },
    { "zp_caps_mesh_shaders", t_zp_caps_mesh_shaders },
    { "zp_caps_max_mesh_groups", t_zp_caps_max_mesh_groups },
    { "zp_caps_ray_query", t_zp_caps_ray_query },
    { "zp_caps_async_compute", t_zp_caps_async_compute },
    { "zp_caps_async_transfer", t_zp_caps_async_transfer },
    { "zp_caps_max_texture_size", t_zp_caps_max_texture_size },
    { "zp_caps_max_cube_texture_size", t_zp_caps_max_cube_texture_size },
    { "zp_caps_max_3d_texture_size", t_zp_caps_max_3d_texture_size },
    { "zp_caps_max_array_layers", t_zp_caps_max_array_layers },
    { "zp_caps_max_texture_bindings", t_zp_caps_max_texture_bindings },
    { "zp_caps_max_stage_textures", t_zp_caps_max_stage_textures },
    { "zp_caps_max_uniform_bindings", t_zp_caps_max_uniform_bindings },
    { "zp_caps_max_stage_uniform_blocks", t_zp_caps_max_stage_uniform_blocks },
    { "zp_caps_max_uniform_block_size", t_zp_caps_max_uniform_block_size },
    { "zp_caps_max_vertex_stride", t_zp_caps_max_vertex_stride },
    { "zp_caps_max_color_targets", t_zp_caps_max_color_targets },
    { "zp_caps_max_samples", t_zp_caps_max_samples },
    { "zp_caps_max_patch_control_points", t_zp_caps_max_patch_control_points },
    { "zp_caps_uniform_buffer_offset_alignment", t_zp_caps_uniform_buffer_offset_alignment },
    { "zp_caps_storage_buffer_offset_alignment", t_zp_caps_storage_buffer_offset_alignment },
    { "zp_caps_max_compute_storage_buffers", t_zp_caps_max_compute_storage_buffers },
    { "zp_caps_max_compute_storage_textures", t_zp_caps_max_compute_storage_textures },
    { "zp_caps_max_compute_invocations", t_zp_caps_max_compute_invocations },
    { "zp_caps_max_compute_output_resources", t_zp_caps_max_compute_output_resources },
    { "zp_caps_max_anisotropy", t_zp_caps_max_anisotropy },
    { "zp_buffer_create", t_zp_buffer_create },
    { "zp_buffer_update_f32", t_zp_buffer_update_f32 },
    { "zp_buffer_update_i32", t_zp_buffer_update_i32 },
    { "zp_buffer_update_u16", t_zp_buffer_update_u16 },
    { "zp_buffer_update_u8", t_zp_buffer_update_u8 },
    { "zp_buffer_replace_f32", t_zp_buffer_replace_f32 },
    { "zp_buffer_replace_i32", t_zp_buffer_replace_i32 },
    { "zp_buffer_replace_u16", t_zp_buffer_replace_u16 },
    { "zp_buffer_replace_u8", t_zp_buffer_replace_u8 },
    { "zp_buffer_map", t_zp_buffer_map },
    { "zp_buffer_map_write_f32", t_zp_buffer_map_write_f32 },
    { "zp_buffer_map_write_i32", t_zp_buffer_map_write_i32 },
    { "zp_buffer_map_write_u16", t_zp_buffer_map_write_u16 },
    { "zp_buffer_map_write_u8", t_zp_buffer_map_write_u8 },
    { "zp_buffer_unmap", t_zp_buffer_unmap },
    { "zp_copy_buffer", t_zp_copy_buffer },
    { "zp_fill_buffer", t_zp_fill_buffer },
    { "zp_buffer_address", t_zp_buffer_address },
    { "zp_buffer_destroy", t_zp_buffer_destroy },
    { "zp_texture_create", t_zp_texture_create },
    { "zp_texture_create_ex", t_zp_texture_create_ex },
    { "zp_texture_prepare", t_zp_texture_prepare },
    { "zp_texture_view", t_zp_texture_view },
    { "zp_texture_update", t_zp_texture_update },
    { "zp_texture_update_region", t_zp_texture_update_region },
    { "zp_texture_update_region_ex", t_zp_texture_update_region_ex },
    { "zp_texture_update_f32", t_zp_texture_update_f32 },
    { "zp_texture_update_region_f32", t_zp_texture_update_region_f32 },
    { "zp_texture_update_region_i32", t_zp_texture_update_region_i32 },
    { "zp_texture_generate_mipmaps", t_zp_texture_generate_mipmaps },
    { "zp_copy_texture", t_zp_copy_texture },
    { "zp_texture_clear_depth", t_zp_texture_clear_depth },
    { "zp_bindless_texture_index", t_zp_bindless_texture_index },
    { "zp_bindless_sampler_index", t_zp_bindless_sampler_index },
    { "zp_texture_destroy", t_zp_texture_destroy },
    { "zp_sampler_create", t_zp_sampler_create },
    { "zp_sampler_destroy", t_zp_sampler_destroy },
    { "zp_query_create", t_zp_query_create },
    { "zp_query_destroy", t_zp_query_destroy },
    { "zp_query_begin", t_zp_query_begin },
    { "zp_query_end", t_zp_query_end },
    { "zp_query_result", t_zp_query_result },
    { "zp_shader_load", t_zp_shader_load },
    { "zp_shader_load_memory", t_zp_shader_load_memory },
    { "zp_shader_destroy", t_zp_shader_destroy },
    { "zp_pipeline_begin", t_zp_pipeline_begin },
    { "zp_pipeline_geometry", t_zp_pipeline_geometry },
    { "zp_pipeline_begin_mesh", t_zp_pipeline_begin_mesh },
    { "zp_pipeline_tessellation", t_zp_pipeline_tessellation },
    { "zp_pipeline_vertex_buffer", t_zp_pipeline_vertex_buffer },
    { "zp_pipeline_attribute", t_zp_pipeline_attribute },
    { "zp_pipeline_topology", t_zp_pipeline_topology },
    { "zp_pipeline_raster", t_zp_pipeline_raster },
    { "zp_pipeline_depth", t_zp_pipeline_depth },
    { "zp_pipeline_depth_bias", t_zp_pipeline_depth_bias },
    { "zp_pipeline_depth_clamp", t_zp_pipeline_depth_clamp },
    { "zp_pipeline_depth_bias_clamp", t_zp_pipeline_depth_bias_clamp },
    { "zp_pipeline_min_sample_shading", t_zp_pipeline_min_sample_shading },
    { "zp_pipeline_alpha_to_coverage", t_zp_pipeline_alpha_to_coverage },
    { "zp_pipeline_stencil", t_zp_pipeline_stencil },
    { "zp_pipeline_stencil_back", t_zp_pipeline_stencil_back },
    { "zp_pipeline_blend", t_zp_pipeline_blend },
    { "zp_pipeline_targets_window", t_zp_pipeline_targets_window },
    { "zp_pipeline_target_color", t_zp_pipeline_target_color },
    { "zp_pipeline_target_depth", t_zp_pipeline_target_depth },
    { "zp_pipeline_samples", t_zp_pipeline_samples },
    { "zp_pipeline_feedback_varying", t_zp_pipeline_feedback_varying },
    { "zp_pipeline_specialization_float", t_zp_pipeline_specialization_float },
    { "zp_pipeline_specialization_int", t_zp_pipeline_specialization_int },
    { "zp_pipeline_make", t_zp_pipeline_make },
    { "zp_pipeline_make_deferred", t_zp_pipeline_make_deferred },
    { "zp_pipeline_status", t_zp_pipeline_status },
    { "zp_compute_pipeline_begin", t_zp_compute_pipeline_begin },
    { "zp_compute_pipeline_specialization_float", t_zp_compute_pipeline_specialization_float },
    { "zp_compute_pipeline_specialization_int", t_zp_compute_pipeline_specialization_int },
    { "zp_compute_pipeline_make", t_zp_compute_pipeline_make },
    { "zp_pipeline_destroy", t_zp_pipeline_destroy },
    { "zp_frame_begin", t_zp_frame_begin },
    { "zp_frame_end", t_zp_frame_end },
    { "zp_present", t_zp_present },
    { "zp_pass_begin", t_zp_pass_begin },
    { "zp_pass_color", t_zp_pass_color },
    { "zp_pass_resolve", t_zp_pass_resolve },
    { "zp_pass_depth", t_zp_pass_depth },
    { "zp_pass_depth_resolve", t_zp_pass_depth_resolve },
    { "zp_pass_stencil_load", t_zp_pass_stencil_load },
    { "zp_pass_swapchain", t_zp_pass_swapchain },
    { "zp_pass_window", t_zp_pass_window },
    { "zp_pass_open", t_zp_pass_open },
    { "zp_pass_close", t_zp_pass_close },
    { "zp_viewport", t_zp_viewport },
    { "zp_scissor", t_zp_scissor },
    { "zp_set_stencil_reference", t_zp_set_stencil_reference },
    { "zp_blend_constants", t_zp_blend_constants },
    { "zp_set_push_constants_f32", t_zp_set_push_constants_f32 },
    { "zp_set_push_constants_i32", t_zp_set_push_constants_i32 },
    { "zp_push_debug_group", t_zp_push_debug_group },
    { "zp_pop_debug_group", t_zp_pop_debug_group },
    { "zp_command_list_create", t_zp_command_list_create },
    { "zp_command_list_set", t_zp_command_list_set },
    { "zp_command_list_wait", t_zp_command_list_wait },
    { "zp_swapchain_create", t_zp_swapchain_create },
    { "zp_swapchain_destroy", t_zp_swapchain_destroy },
    { "zp_swapchain_width", t_zp_swapchain_width },
    { "zp_swapchain_height", t_zp_swapchain_height },
    { "zp_swapchain_read_pixels", t_zp_swapchain_read_pixels },
    { "zp_bind_pipeline", t_zp_bind_pipeline },
    { "zp_bind_vertex_buffer", t_zp_bind_vertex_buffer },
    { "zp_bind_index_buffer", t_zp_bind_index_buffer },
    { "zp_bind_uniform_buffer", t_zp_bind_uniform_buffer },
    { "zp_bind_texture", t_zp_bind_texture },
    { "zp_bind_texture_mip", t_zp_bind_texture_mip },
    { "zp_draw", t_zp_draw },
    { "zp_draw_indexed", t_zp_draw_indexed },
    { "zp_draw_indirect", t_zp_draw_indirect },
    { "zp_draw_indexed_indirect", t_zp_draw_indexed_indirect },
    { "zp_draw_indirect_count", t_zp_draw_indirect_count },
    { "zp_draw_indexed_indirect_count", t_zp_draw_indexed_indirect_count },
    { "zp_draw_mesh", t_zp_draw_mesh },
    { "zp_draw_mesh_indirect", t_zp_draw_mesh_indirect },
    { "zp_draw_feedback", t_zp_draw_feedback },
    { "zp_compute_begin", t_zp_compute_begin },
    { "zp_bind_storage_buffer", t_zp_bind_storage_buffer },
    { "zp_bind_storage_texture", t_zp_bind_storage_texture },
    { "zp_dispatch", t_zp_dispatch },
    { "zp_dispatch_indirect", t_zp_dispatch_indirect },
    { "zp_compute_end", t_zp_compute_end },
    { "zp_accel_bottom", t_zp_accel_bottom },
    { "zp_accel_top", t_zp_accel_top },
    { "zp_accel_build_top", t_zp_accel_build_top },
    { "zp_accel_refit", t_zp_accel_refit },
    { "zp_accel_destroy", t_zp_accel_destroy },
    { "zp_bind_accel", t_zp_bind_accel },
    { "zp_read_pixels", t_zp_read_pixels },
    { "zp_read_buffer_f32", t_zp_read_buffer_f32 },
    { "zp_read_buffer_i32", t_zp_read_buffer_i32 },
    { "zp_screenshot", t_zp_screenshot },
    { "zp_readback_begin", t_zp_readback_begin },
    { "zp_buffer_readback_begin", t_zp_buffer_readback_begin },
    { "zp_readback_get", t_zp_readback_get },
    { "zp_readback_free", t_zp_readback_free },
    { "zp_key_down", t_zp_key_down },
    { "zp_key_pressed", t_zp_key_pressed },
    { "zp_key_released", t_zp_key_released },
    { "zp_mouse_down", t_zp_mouse_down },
    { "zp_mouse_pressed", t_zp_mouse_pressed },
    { "zp_mouse_x", t_zp_mouse_x },
    { "zp_mouse_y", t_zp_mouse_y },
    { "zp_mouse_dx", t_zp_mouse_dx },
    { "zp_mouse_dy", t_zp_mouse_dy },
    { "zp_mouse_wheel", t_zp_mouse_wheel },
};

extern const size_t gZprismaNativesCount = sizeof(gZprismaNatives) / sizeof(gZprismaNatives[0]);
