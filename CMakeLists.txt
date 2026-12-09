cmake_minimum_required(VERSION 3.20)
project(PVRMINE VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

option(PVRMINE_BUILD_TESTS "Build host-side unit tests" OFF)

include(FetchContent)

# Header-only Khronos dependencies. Pinned to the same SDK tag so the
# Vulkan/SPIR-V enums in the layer and the offline tools agree.
FetchContent_Declare(vulkan_headers
  GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
  GIT_TAG        vulkan-sdk-1.4.363.0
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(vulkan_headers)

FetchContent_Declare(spirv_headers
  GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Headers.git
  GIT_TAG        vulkan-sdk-1.4.363.0
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(spirv_headers)

add_library(pvrmine_core STATIC
  src/common/log.cpp
  src/common/json.cpp
  src/core/context.cpp
  src/core/format.cpp
  src/core/quirks.cpp
  src/core/spirv.cpp
  src/core/baseline.cpp
  src/core/hooks.cpp
)
target_include_directories(pvrmine_core PUBLIC
  src
  ${vulkan_headers_SOURCE_DIR}/include
  ${spirv_headers_SOURCE_DIR}/include
)
target_compile_definitions(pvrmine_core PUBLIC PVRMINE_VERSION="${PROJECT_VERSION}")
target_compile_options(pvrmine_core PRIVATE
  -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
)
if (ANDROID)
  target_compile_definitions(pvrmine_core PUBLIC PVRMINE_ANDROID=1)
  target_link_libraries(pvrmine_core PUBLIC log)
endif()

# The real Vulkan layer. Android discovers libraries named libVkLayer_*.so.
add_library(VkLayer_pvrmine SHARED
  src/layer/layer_entry.cpp
)
target_link_libraries(VkLayer_pvrmine PRIVATE pvrmine_core)

# The proxy. It is installed as libvulkan.so (or LD_PRELOADed) in the
# Winlator/Bionic container and forwards to the real loader or ICD.
add_library(vulkan_pvrmine SHARED
  src/proxy/proxy_entry.cpp
  src/proxy/proxy_real.cpp
)
target_link_libraries(vulkan_pvrmine PRIVATE pvrmine_core dl)

if (ANDROID)
  # Android 15+ devices may use 16 KiB pages. A layer/ICD loaded into the app
  # process must have PT_LOAD alignment of at least 16 KiB.
  foreach (target VkLayer_pvrmine vulkan_pvrmine)
    target_link_options(${target} PRIVATE
      "-Wl,-z,max-page-size=16384"
      "-Wl,-z,common-page-size=16384"
    )
  endforeach()
endif()

if (PVRMINE_BUILD_TESTS)
  enable_testing()
  add_executable(pvrmine_tests tests/host/test_main.cpp)
  target_link_libraries(pvrmine_tests PRIVATE pvrmine_core)
  target_compile_definitions(pvrmine_tests PRIVATE PVRMINE_HOST=1)
  add_test(NAME pvrmine_tests COMMAND pvrmine_tests)

  # Fake Vulkan implementation + end-to-end proxy forwarding test.
  add_library(pvrmine_fake_vulkan SHARED tests/host/fake_vulkan.cpp)
  target_include_directories(pvrmine_fake_vulkan PRIVATE
    ${vulkan_headers_SOURCE_DIR}/include
    tests/host
  )
  set_target_properties(pvrmine_fake_vulkan PROPERTIES OUTPUT_NAME vulkan_fake)

  add_executable(proxy_smoke tests/host/test_proxy.cpp)
  target_include_directories(proxy_smoke PRIVATE
    ${vulkan_headers_SOURCE_DIR}/include
    tests/host
  )
  target_link_libraries(proxy_smoke PRIVATE ${CMAKE_DL_LIBS})
  add_dependencies(proxy_smoke vulkan_pvrmine pvrmine_fake_vulkan)

  add_test(NAME proxy_smoke_normal
    COMMAND proxy_smoke $<TARGET_FILE:vulkan_pvrmine> $<TARGET_FILE:pvrmine_fake_vulkan>)
  add_test(NAME proxy_smoke_disabled
    COMMAND proxy_smoke $<TARGET_FILE:vulkan_pvrmine> $<TARGET_FILE:pvrmine_fake_vulkan> disabled)
endif()

install(TARGETS VkLayer_pvrmine vulkan_pvrmine
  LIBRARY DESTINATION lib
)
