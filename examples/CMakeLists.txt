if(NOT WIN32)
  add_executable(example_triangle triangle.cpp)
  target_include_directories(example_triangle PRIVATE ${PROJECT_SOURCE_DIR}/tests)
  target_link_libraries(example_triangle PRIVATE prisma ${PRISMA_EGL})
  prisma_shaders(example_triangle shaders/triangle.vert shaders/triangle.frag)
  if(PRISMA_VULKAN)
    target_compile_definitions(example_triangle PRIVATE PRISMA_TEST_VULKAN)
    target_link_libraries(example_triangle PRIVATE Vulkan::Vulkan)
  endif()
endif()

add_executable(example_window triangle_window.cpp)
target_link_libraries(example_window PRIVATE prisma platform)
prisma_shaders(example_window shaders/spin.vert shaders/triangle.frag)

add_executable(example_bench bench.cpp)
target_link_libraries(example_bench PRIVATE prisma platform)
prisma_shaders(example_bench
  shaders/bench_mesh.vert shaders/bench_color.frag shaders/bench_instanced.vert
  shaders/bench_fullscreen.vert shaders/bench_fill.frag shaders/bench_copy.frag
  shaders/bench_particles.comp shaders/bench_points.vert shaders/bench_quad.vert
  shaders/bench_gbuffer.vert shaders/bench_gbuffer.frag shaders/bench_light.frag
  shaders/bench_bloom.frag)
if(PRISMA_EGL AND NOT WIN32)
  target_include_directories(example_bench PRIVATE ${PROJECT_SOURCE_DIR}/tests)
  target_compile_definitions(example_bench PRIVATE PRISMA_BENCH_HEADLESS)
  target_link_libraries(example_bench PRIVATE ${PRISMA_EGL})
  if(PRISMA_VULKAN)
    target_compile_definitions(example_bench PRIVATE PRISMA_TEST_VULKAN)
    target_link_libraries(example_bench PRIVATE Vulkan::Vulkan)
  endif()
endif()

add_subdirectory(tutorials)
