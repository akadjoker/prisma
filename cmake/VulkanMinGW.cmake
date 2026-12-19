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

set(PRISMA_VULKAN_DEF ${PRISMA_VULKAN_WIN_DIR}/vulkan-1.def)
set(PRISMA_VULKAN_IMPLIB ${PRISMA_VULKAN_WIN_DIR}/libvulkan-1.dll.a)
set(PRISMA_VULKAN_HEADERS_IN
    ${PRISMA_VULKAN_HEADER_ROOT}/vulkan/vulkan_core.h
    ${PRISMA_VULKAN_HEADER_ROOT}/vulkan/vulkan_win32.h)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PRISMA_VULKAN_HEADERS_IN})

set(def_text "LIBRARY vulkan-1.dll\nEXPORTS\n")
foreach(header ${PRISMA_VULKAN_HEADERS_IN})
  file(STRINGS ${header} prototypes REGEX "^VKAPI_ATTR .* VKAPI_CALL vk[A-Za-z0-9_]+\\(")
  foreach(line ${prototypes})
    string(REGEX REPLACE "^.*VKAPI_CALL (vk[A-Za-z0-9_]+)\\(.*$" "\\1" name "${line}")
    string(APPEND def_text "${name}\n")
  endforeach()
endforeach()
file(WRITE ${PRISMA_VULKAN_DEF} "${def_text}")

execute_process(
  COMMAND ${CMAKE_DLLTOOL} -m i386:x86-64 -d ${PRISMA_VULKAN_DEF} -y ${PRISMA_VULKAN_IMPLIB}
  RESULT_VARIABLE dlltool_result ERROR_VARIABLE dlltool_log)
if(NOT dlltool_result EQUAL 0)
  message(FATAL_ERROR "dlltool could not make the vulkan-1 import library\n${dlltool_log}")
endif()

add_library(Vulkan::Vulkan INTERFACE IMPORTED)
set_target_properties(Vulkan::Vulkan PROPERTIES
  INTERFACE_INCLUDE_DIRECTORIES ${PRISMA_VULKAN_WIN_INCLUDE}
  INTERFACE_LINK_LIBRARIES "${PRISMA_VULKAN_IMPLIB};delayimp")
set(Vulkan_FOUND TRUE)
