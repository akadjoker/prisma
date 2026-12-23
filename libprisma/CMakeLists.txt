file(GLOB_RECURSE PRISMA_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/prisma/*.cpp")
if(NOT PRISMA_OPENGL)
  list(FILTER PRISMA_SOURCES EXCLUDE REGEX "/rhi/gl/")
elseif(PRISMA_GLES)
  list(FILTER PRISMA_SOURCES EXCLUDE REGEX "/rhi/gl/loader/OpenGL\\.cpp$")
else()
  list(FILTER PRISMA_SOURCES EXCLUDE REGEX "/rhi/gl/loader/OpenGLES3\\.cpp$")
endif()
if(NOT PRISMA_VULKAN)
  list(FILTER PRISMA_SOURCES EXCLUDE REGEX "/rhi/vulkan/")
endif()
if(NOT PRISMA_D3D12)
  list(FILTER PRISMA_SOURCES EXCLUDE REGEX "/rhi/d3d12/")
endif()

add_library(prisma STATIC ${PRISMA_SOURCES})
target_include_directories(prisma
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(prisma PUBLIC ct)
if(NOT MSVC)
  target_compile_options(prisma PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
endif()

if(PRISMA_OPENGL)
  target_compile_definitions(prisma PRIVATE PRISMA_HAS_OPENGL)
  target_link_libraries(prisma PRIVATE ${CMAKE_DL_LIBS})
  if(PRISMA_GLES)
    target_compile_definitions(prisma PUBLIC PRISMA_GLES)
    target_link_libraries(prisma PRIVATE EGL)
  elseif(WIN32)
    # The loader asks wglGetProcAddress for what the window library does not give.
    target_link_libraries(prisma PRIVATE opengl32)
  endif()
  if(NOT MSVC)
    set_source_files_properties(
      src/prisma/rhi/gl/loader/OpenGL.cpp
      src/prisma/rhi/gl/loader/OpenGLES3.cpp
      PROPERTIES COMPILE_OPTIONS "-w")
  endif()
endif()

if(PRISMA_VULKAN)
  if(NOT TARGET Vulkan::Headers)
    find_package(Vulkan REQUIRED)
  endif()
  target_compile_definitions(prisma PRIVATE PRISMA_HAS_VULKAN)
  # Only the headers: the driver opens the loader when it is created (VulkanFunctions.cpp).
  target_link_libraries(prisma PRIVATE Vulkan::Headers ${CMAKE_DL_LIBS})
endif()

if(PRISMA_D3D12)
  if(NOT TARGET spirv-cross-hlsl)
    set(SPIRV_CROSS_CLI ON CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_SHARED OFF CACHE BOOL "" FORCE)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../external/SPIRV-Cross
                     ${PROJECT_BINARY_DIR}/spirv-cross EXCLUDE_FROM_ALL)
  endif()
  target_compile_definitions(prisma PRIVATE PRISMA_HAS_D3D12)
  target_include_directories(prisma SYSTEM PRIVATE ${PRISMA_D3D12_HEADERS})
  target_link_libraries(prisma PRIVATE spirv-cross-hlsl spirv-cross-glsl spirv-cross-core
                                       ${CMAKE_DL_LIBS})
  if(WIN32)
    target_link_libraries(prisma PRIVATE ole32)
  endif()
  if(NOT MSVC)
    set_source_files_properties(src/prisma/rhi/d3d12/D3D12Hlsl.cpp
                                PROPERTIES COMPILE_OPTIONS "-fexceptions")
  endif()
endif()
