cmake_minimum_required(VERSION 3.19)
project(provider_stub C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(provider_stub_forebay ${CMAKE_CURRENT_SOURCE_DIR}/siblings/forebay-library)
set(provider_stub_library ${provider_stub_forebay}/siblings/library)
if(NOT EXISTS ${provider_stub_library}/CMakeLists.txt)
    message(FATAL_ERROR "siblings/forebay-library and its nested library are missing: run naula siblings")
endif()

include(${provider_stub_library}/cmake/sanitizers.cmake)
set(SPISOR_HOST_PROOF_KIT ON)
add_subdirectory(${provider_stub_forebay} ${PROJECT_BINARY_DIR}/siblings/forebay-library)
include(${provider_stub_library}/cmake/allocation_check.cmake)
include(${provider_stub_library}/cmake/link_graph.cmake)
spisor_refuse_plain_allocation(${CMAKE_CURRENT_SOURCE_DIR}/src)
spisor_add_weivel()

foreach(output RUNTIME LIBRARY ARCHIVE)
    set(CMAKE_${output}_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    set(CMAKE_${output}_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin)
endforeach()

find_package(Threads REQUIRED)

add_library(provider_stub_objects OBJECT
    src/stub_accounts.c
    src/stub_calls.c
    src/stub_catalog.c
    src/stub_clock.c
    src/stub_offered.c
    src/stub_provider.c
    src/stub_rate_limit.c
    src/stub_replies.c
    src/stub_serve.c
    src/stub_settings.c
    src/stub_text.c)
target_include_directories(provider_stub_objects PUBLIC src ${forebay_library_SOURCE_DIR}/include)
target_link_libraries(provider_stub_objects PUBLIC spisor_library naula Threads::Threads)
set_target_properties(provider_stub_objects PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
spisor_strict_warnings(provider_stub_objects)

# One file name on every platform, since the one plugin.json names it as the entry.
add_library(provider_stub SHARED
    src/library_load.c
    src/plugin.c
    src/plugin_actions.c
    src/plugin_config.c)
target_link_libraries(provider_stub PRIVATE provider_stub_objects spisor_allocator weivel_c_shared)
set_target_properties(provider_stub PROPERTIES PREFIX "" OUTPUT_NAME provider-stub SUFFIX ".plugin"
    C_VISIBILITY_PRESET hidden)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(provider_stub PRIVATE -Wl,--exclude-libs,ALL)
endif()
spisor_strict_warnings(provider_stub)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    enable_testing()
    include(${provider_stub_library}/cmake/test_timeouts.cmake)
    spisor_refuse_unbounded_tests("${CMAKE_CURRENT_SOURCE_DIR}")
    add_subdirectory(test)
endif()

spisor_refuse_test_only_links("${CMAKE_CURRENT_SOURCE_DIR}")
