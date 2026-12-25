cmake_minimum_required(VERSION 3.20)
project(moondub C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(MDB_BUILD_TESTS "Build unit tests" ON)
option(MDB_BUILD_TOOLS "Build offline render and verification tools" ON)
option(MDB_ENABLE_SANITIZERS "Enable ASan + UBSan (Linux GCC/Clang)" OFF)
option(MDB_BUILD_WEB "Build Emscripten WebAssembly module" OFF)

if (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Werror)
    if (MDB_ENABLE_SANITIZERS)
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

file(GLOB_RECURSE MDB_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/core/*.c"
)

add_library(mdb_core STATIC ${MDB_CORE_SOURCES})
target_include_directories(mdb_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
)
if (UNIX AND NOT EMSCRIPTEN)
    target_link_libraries(mdb_core PUBLIC m)
endif()

if (MDB_BUILD_TESTS AND NOT EMSCRIPTEN)
    enable_testing()
    add_library(mdb_hal_test STATIC
        "${CMAKE_CURRENT_SOURCE_DIR}/platform/test/mdb_hal_test.c"
    )
    target_include_directories(mdb_hal_test PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/hal"
        "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
    )

    function(mdb_add_test name src)
        add_executable(${name} "${CMAKE_CURRENT_SOURCE_DIR}/${src}")
        target_include_directories(${name} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/mdb_test"
            "${CMAKE_CURRENT_SOURCE_DIR}/hal"
        )
        target_link_libraries(${name} PRIVATE mdb_core mdb_hal_test)
        if (UNIX AND NOT APPLE)
            target_link_libraries(${name} PRIVATE m)
        endif()
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    mdb_add_test(test_moondub_core tests/unit/test_moondub_core.c)
endif()

if (MDB_BUILD_TOOLS AND NOT EMSCRIPTEN)
    add_executable(mdb_verify "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_suite/mdb_verify.c")
    target_link_libraries(mdb_verify PRIVATE mdb_core)
    if (UNIX AND NOT APPLE)
        target_link_libraries(mdb_verify PRIVATE m)
    endif()
    set_target_properties(mdb_verify PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
endif()

if (EMSCRIPTEN OR MDB_BUILD_WEB)
    add_executable(moondub_web "${CMAKE_CURRENT_SOURCE_DIR}/platform/web/main_web.c")
    target_include_directories(moondub_web PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/hal")
    target_link_libraries(moondub_web PRIVATE mdb_core)
    set_target_properties(moondub_web PROPERTIES OUTPUT_NAME "moondub" SUFFIX ".js")
    target_link_options(moondub_web PRIVATE
        "-sMODULARIZE=1"
        "-sEXPORT_NAME=MoonDubModule"
        "-sALLOW_MEMORY_GROWTH=1"
        "-sEXPORTED_FUNCTIONS=['_malloc','_free','_mdb_web_init','_mdb_web_process','_mdb_web_service','_mdb_web_render','_mdb_web_fb_rgba','_mdb_web_button','_mdb_web_key','_mdb_web_encoder','_mdb_web_btn_led','_mdb_web_key_led']"
        "-sEXPORTED_RUNTIME_METHODS=['HEAPF32','HEAPU8']"
    )
endif()
