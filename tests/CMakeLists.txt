add_executable(test_null_driver test_null_driver.cpp)
target_link_libraries(test_null_driver PRIVATE prisma)
add_test(NAME null_driver COMMAND test_null_driver)

add_executable(test_free_ranges test_free_ranges.cpp)
target_include_directories(test_free_ranges PRIVATE ${PROJECT_SOURCE_DIR}/libprisma/src)
target_link_libraries(test_free_ranges PRIVATE ct)
add_test(NAME free_ranges COMMAND test_free_ranges)

if(PRISMA_SHADER_TOOLS)
  add_executable(test_storage_writes test_storage_writes.cpp)
  target_include_directories(test_storage_writes PRIVATE ${PROJECT_SOURCE_DIR}/libprisma/src)
  target_link_libraries(test_storage_writes PRIVATE prisma)
  prisma_shaders(test_storage_writes
    shaders/address_write.frag shaders/count.frag shaders/fill.comp shaders/limits.frag
    shaders/plain.vert shaders/red.frag shaders/storage.frag shaders/storage.geom
    shaders/storage.vert shaders/storage_all_members.frag shaders/storage_blocks.frag
    shaders/storage_blocks_readonly.frag shaders/storage_class.frag
    shaders/storage_class_readonly.frag shaders/storage_image.frag shaders/storage_image_atomic.frag
    shaders/storage_image_call.frag shaders/storage_image_readonly.frag
    shaders/storage_one_member.frag shaders/storage_readonly.geom shaders/storage_readonly.vert
    shaders/storage_subpass.frag shaders/storage_texels.frag shaders/storage_texels_readonly.frag
    shaders/storage_unmarked.frag shaders/storage_unused.frag shaders/store.frag
    shaders/textured.frag)
  add_test(NAME storage_writes COMMAND test_storage_writes)
endif()

if(PRISMA_OPENGL AND TARGET platform AND PRISMA_SHADER_TOOLS AND NOT WIN32)
  add_executable(test_driver test_driver.cpp)
  target_include_directories(test_driver PRIVATE ${PROJECT_SOURCE_DIR}/libprisma/src)
  target_link_libraries(test_driver PRIVATE prisma platform)
  prisma_shaders(test_driver
    shaders/plain.vert shaders/red.frag shaders/flat.vert shaders/flat.frag
    shaders/provoking.vert shaders/provoking.frag
    shaders/textured.vert shaders/textured.frag shaders/scaled.frag
    shaders/two_targets.frag shaders/instanced.vert shaders/instanced.frag shaders/index_probe.vert
    shaders/no_buffer.vert shaders/array.frag shaders/cube.frag shaders/volume.frag
    shaders/lod.frag shaders/shadow.vert shaders/shadow.frag shaders/cube_array.frag
    shaders/fill.comp shaders/vertices.comp shaders/storage.frag shaders/store.frag shaders/peek.comp
    shaders/limits.frag shaders/blocks.frag shaders/count.frag shaders/points.geom shaders/adjacency.geom shaders/notch.tesc shaders/notch.tese
    shaders/vary.vert shaders/vary_tri.tesc shaders/vary_tri.tese shaders/vary_quad.tesc shaders/vary_quad.tese
    shaders/unit_zero.frag shaders/uint_check.frag shaders/samples.frag shaders/push.vert shaders/push.frag shaders/frag_coord.frag
    shaders/frag_coord_y.frag shaders/point.vert shaders/point.frag
    shaders/push.comp shaders/spec.vert shaders/spec.frag shaders/spec.comp
    shaders/chain.comp shaders/bindless.frag shaders/address.comp shaders/dual.frag
    shaders/address_read.comp shaders/address_atomic.comp shaders/address_write.frag
    shaders/address_write.vert shaders/address_write.geom shaders/address_write.tesc
    shaders/address_write.tese shaders/address_patch.tesc shaders/address_write.mesh
    shaders/address_write.task shaders/address_table.comp shaders/address_table_read.comp
    shaders/address_copy.comp shaders/address_deep.comp
    shaders/halves.mesh shaders/tasked.mesh shaders/green.task shaders/mesh_color.frag shaders/ray.frag shaders/ray.comp)
  find_library(PRISMA_EGL EGL)
  if(NOT PRISMA_EGL)
    message(FATAL_ERROR "prisma tests: libEGL is needed to run the GPU tests without a window")
  endif()
  target_link_libraries(test_driver PRIVATE ${PRISMA_EGL})
  if(PRISMA_VULKAN)
    target_compile_definitions(test_driver PRIVATE PRISMA_TEST_VULKAN)
    target_link_libraries(test_driver PRIVATE Vulkan::Vulkan)
  endif()
  if(PRISMA_D3D12)
    target_compile_definitions(test_driver PRIVATE PRISMA_TEST_D3D12)
  endif()
  add_executable(bench_driver bench_driver.cpp)
  target_link_libraries(bench_driver PRIVATE prisma ${PRISMA_EGL})
  prisma_shaders(bench_driver shaders/flat.vert shaders/flat.frag shaders/textured.vert
    shaders/textured.frag shaders/fill.comp)
  if(PRISMA_VULKAN)
    target_compile_definitions(bench_driver PRIVATE PRISMA_TEST_VULKAN)
    target_link_libraries(bench_driver PRIVATE Vulkan::Vulkan)
  endif()
  add_test(NAME gl_driver COMMAND test_driver headless)
  set_tests_properties(gl_driver PROPERTIES LABELS gpu)
  add_test(NAME gl_driver_web COMMAND test_driver headless web)
  set_tests_properties(gl_driver_web PROPERTIES LABELS gpu)
  if(PRISMA_VULKAN)
    add_test(NAME vulkan_driver COMMAND test_driver headless vulkan)
    set_tests_properties(vulkan_driver PROPERTIES LABELS gpu)
    add_test(NAME vulkan_driver_offscreen COMMAND test_driver headless vulkan offscreen)
    set_tests_properties(vulkan_driver_offscreen PROPERTIES LABELS gpu)
  endif()
  if(PRISMA_D3D12)
    set(PRISMA_D3D12_TEST_ENV "" CACHE STRING "NAME=value entries (library paths) the d3d12 test runs with")
    add_test(NAME d3d12_driver COMMAND test_driver headless d3d12)
    set_tests_properties(d3d12_driver PROPERTIES LABELS gpu ENVIRONMENT "${PRISMA_D3D12_TEST_ENV}")
  endif()
  if(PRISMA_WINDOW_TESTS)
    add_test(NAME gl_driver_window COMMAND test_driver)
    set_tests_properties(gl_driver_window PROPERTIES LABELS window)
    if(PRISMA_VULKAN)
      add_test(NAME vulkan_driver_window COMMAND test_driver vulkan)
      set_tests_properties(vulkan_driver_window PROPERTIES LABELS window)
    endif()
  endif()
endif()

# No window and no EGL, so this one also runs on Windows.
if(PRISMA_D3D12 AND PRISMA_SHADER_TOOLS)
  set(PRISMA_D3D12_TEST_ENV "" CACHE STRING "NAME=value entries (library paths) the d3d12 test runs with")
  add_executable(test_hlsl test_hlsl.cpp)
  target_include_directories(test_hlsl PRIVATE ${PROJECT_SOURCE_DIR}/libprisma/src
    ${PRISMA_D3D12_HEADERS})
  target_link_libraries(test_hlsl PRIVATE prisma)
  prisma_shaders(test_hlsl shaders/no_buffer.vert shaders/red.frag)
  add_test(NAME d3d12_hlsl COMMAND test_hlsl)
  set_tests_properties(d3d12_hlsl PROPERTIES LABELS gpu ENVIRONMENT "${PRISMA_D3D12_TEST_ENV}")
endif()
