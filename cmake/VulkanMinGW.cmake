set(PRISMA_VULKAN_HEADER_ROOT /usr/include CACHE PATH
    "Folder that holds vulkan/ and vk_video/ (the Vulkan headers of the build machine)")

if(NOT EXISTS ${PRISMA_VULKAN_HEADER_ROOT}/vulkan/vulkan_core.h)
  message(STATUS "prisma: no Vulkan headers in ${PRISMA_VULKAN_HEADER_ROOT}, Vulkan is off")
  return()
endif()

set(PRISMA_VULKAN_WIN_DIR ${CMAKE_BINARY_DIR}/vulkan-windows)
set(PRISMA_VULKAN_WIN_INCLUDE ${PRISMA_VULKAN_WIN_DIR}/include)
file(MAKE_DIRECTORY ${PRISMA_VULKAN_WIN_INCLUDE})
foreach(folder vulkan vk_video)
  if(EXISTS ${PRISMA_VULKAN_HEADER_ROOT}/${folder} AND NOT EXISTS ${PRISMA_VULKAN_WIN_INCLUDE}/${folder})
    file(CREATE_LINK ${PRISMA_VULKAN_HEADER_ROOT}/${folder} ${PRISMA_VULKAN_WIN_INCLUDE}/${folder} SYMBOLIC)
  endif()
endforeach()

add_library(Vulkan::Headers INTERFACE IMPORTED)
set_target_properties(Vulkan::Headers PROPERTIES
  INTERFACE_INCLUDE_DIRECTORIES ${PRISMA_VULKAN_WIN_INCLUDE})
set(Vulkan_FOUND TRUE)
