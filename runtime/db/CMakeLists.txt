cmake_minimum_required(VERSION 3.20)

# ============================================================
# Lamp Framework - Native Database Layer (BSON & OP_MSG)
#
# File: runtime/db/CMakeLists.txt
# ============================================================

add_library(lamp_db INTERFACE)
add_library(lamp::db ALIAS lamp_db)

target_compile_features(
    lamp_db
    INTERFACE
        cxx_std_20
)

target_include_directories(
    lamp_db
    INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
        $<INSTALL_INTERFACE:include/lamp/runtime>
)

target_sources(
    lamp_db
    INTERFACE
        "${CMAKE_CURRENT_SOURCE_DIR}/bson.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/mongo_client.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/pg_client.hpp"
)

if(LAMP_BUILD_TESTS)

    add_executable(
        lamp_bson_test
        tests/bson_test.cpp
    )

    target_compile_features(
        lamp_bson_test
        PRIVATE
            cxx_std_20
    )

    target_link_libraries(
        lamp_bson_test
        PRIVATE
            lamp::db
    )

    if(MSVC)
        target_compile_options(lamp_bson_test PRIVATE /W4 /permissive-)
        set_property(TARGET lamp_bson_test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(lamp_bson_test PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_test(
        NAME lamp_bson_test
        COMMAND lamp_bson_test
    )

    add_executable(
        lamp_pg_test
        tests/pg_test.cpp
    )

    target_compile_features(
        lamp_pg_test
        PRIVATE
            cxx_std_20
    )

    target_link_libraries(
        lamp_pg_test
        PRIVATE
            lamp::db
    )

    if(MSVC)
        target_compile_options(lamp_pg_test PRIVATE /W4 /permissive-)
        target_link_libraries(lamp_pg_test PRIVATE ws2_32)
        set_property(TARGET lamp_pg_test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(lamp_pg_test PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_test(
        NAME lamp_pg_test
        COMMAND lamp_pg_test
    )

endif()
