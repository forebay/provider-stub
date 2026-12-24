spisor_bound_tests()

set(connector_stub_spisor_test_directory ${spisor_library_SOURCE_DIR}/test)

function(connector_stub_test_with name allocator)
    add_executable(${name} ${name}.c ${ARGN})
    target_link_libraries(${name} PRIVATE connector_stub_objects forebay_objects ${allocator})
    target_include_directories(${name} PRIVATE ${forebay_library_SOURCE_DIR}/test)
    target_compile_definitions(${name} PRIVATE CONNECTOR_STUB_SCRATCH_PATH="${CMAKE_CURRENT_BINARY_DIR}"
        CONNECTOR_STUB_MANIFEST_PATH="${PROJECT_SOURCE_DIR}/plugin.json")
    spisor_strict_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

function(connector_stub_test name)
    connector_stub_test_with(${name} spisor_allocator ${ARGN})
endfunction()

connector_stub_test(connector_test)
connector_stub_test(actions_test ${PROJECT_SOURCE_DIR}/src/plugin_actions.c)
target_link_libraries(actions_test PRIVATE weivel_c_shared)

# The context's functions are the test's own, so weivel's C layer lends its headers and is not linked.
set(connector_stub_plugin_sources ${PROJECT_SOURCE_DIR}/src/plugin.c ${PROJECT_SOURCE_DIR}/src/plugin_actions.c
    ${PROJECT_SOURCE_DIR}/src/plugin_config.c)
connector_stub_test(plugin_test ${connector_stub_plugin_sources})
set_tests_properties(plugin_test PROPERTIES TIMEOUT 120)
connector_stub_test_with(out_of_memory_test spisor_allocator_counting ${connector_stub_plugin_sources})
set_tests_properties(out_of_memory_test PROPERTIES TIMEOUT 1200)
target_include_directories(out_of_memory_test PRIVATE ${connector_stub_spisor_test_directory})
foreach(name plugin_test out_of_memory_test)
    target_include_directories(${name} PRIVATE $<TARGET_PROPERTY:weivel_c_shared,INTERFACE_INCLUDE_DIRECTORIES>)
endforeach()

# The clock is the test's own, so stub_calls.c is built in alone and not with the objects that bring the real one.
add_executable(calls_test calls_test.c ${PROJECT_SOURCE_DIR}/src/stub_calls.c)
target_include_directories(calls_test PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(calls_test PRIVATE spisor_library spisor_allocator)
spisor_strict_warnings(calls_test)
add_test(NAME calls_test COMMAND calls_test)

add_test(NAME sources_are_ascii
    COMMAND ${CMAKE_COMMAND} -DDIRECTORY=${PROJECT_SOURCE_DIR}/src
        -P ${connector_stub_spisor_test_directory}/ascii_check.cmake)

# A test-only C plugin consuming forebay.connector, as a proxy does, which the proof lists beside the stub.
add_library(connector_caller_plugin SHARED caller_plugin.c)
target_link_libraries(connector_caller_plugin PRIVATE weivel_c_shared)
target_include_directories(connector_caller_plugin PRIVATE ${forebay_library_SOURCE_DIR}/include
    ${forebay_library_SOURCE_DIR}/test ${spisor_library_SOURCE_DIR}/include)
set_target_properties(connector_caller_plugin PROPERTIES PREFIX "" OUTPUT_NAME connector-caller SUFFIX ".plugin"
    C_VISIBILITY_PRESET hidden SPISOR_TEST_ONLY TRUE)
spisor_strict_warnings(connector_caller_plugin)

spisor_add_fixture_languages(second)
spisor_add_host_proof(NAME stub_proof_test SOURCES stub_proof_test.c)
target_compile_definitions(stub_proof_test PRIVATE STUB_MANIFEST_PATH="${PROJECT_SOURCE_DIR}/plugin.json"
    STUB_PLUGIN_PATH="$<TARGET_FILE:connector_stub>" CALLER_PLUGIN_PATH="$<TARGET_FILE:connector_caller_plugin>"
    FOREBAY_LIBRARY_PATH="$<TARGET_FILE:forebay_library>" FOREBAY_LIBRARY_SOURCE_PATH="${forebay_library_SOURCE_DIR}")
add_dependencies(stub_proof_test connector_stub connector_caller_plugin forebay_library)
