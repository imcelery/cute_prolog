cmake_minimum_required(VERSION 3.21)

# The floating-point std::to_chars runtime needs macOS 13.3 or later.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.3" CACHE STRING "Minimum macOS version")
endif()

project(CuteProlog VERSION 0.1.0 LANGUAGES CXX)
include(GNUInstallDirs)
include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8 /EHsc)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_executable(cutepl-codegen bench/native_codegen.cpp bench/logic.cpp)
add_library(cutepl-runtime STATIC
    bench/native_atoms.cpp
    bench/native_io.cpp
    bench/native_runtime.cpp
    bench/native_terms.cpp
)
target_include_directories(cutepl-runtime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/bench")

option(CUTE_PROLOG_GRAPHICS "Enable the raylib graphics module" OFF)
if(CUTE_PROLOG_GRAPHICS)
    find_package(raylib 5.5 QUIET)
    if(NOT TARGET raylib)
        include(FetchContent)
        set(BUILD_EXAMPLES OFF CACHE BOOL "Build raylib examples")
        FetchContent_Declare(raylib GIT_REPOSITORY https://github.com/raysan5/raylib.git GIT_TAG 5.5 GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(raylib)
    endif()
    target_sources(cutepl-runtime PRIVATE bench/native_graphics.cpp)
    target_compile_definitions(cutepl-runtime PUBLIC CUTE_PROLOG_GRAPHICS)
    target_link_libraries(cutepl-runtime PUBLIC raylib)
endif()

function(add_cutepl_executable target)
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/${target}-program.cpp")
    add_custom_command(
        OUTPUT "${generated}"
        COMMAND cutepl-codegen "${generated}" ${ARGN}
        DEPENDS cutepl-codegen ${ARGN}
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        VERBATIM
    )
    add_executable(${target} bench/native_bench.cpp "${generated}")
    target_compile_definitions(${target} PRIVATE
        PROLOG_STANDALONE
        CUTE_PROLOG_VERSION="${PROJECT_VERSION}"
    )
    target_link_libraries(${target} PRIVATE cutepl-runtime)
endfunction()

set(CUTE_PROLOG_SOURCES "" CACHE STRING "Semicolon-separated Prolog sources to compile into cutepl")
set(cute_sources "")
foreach(source IN LISTS CUTE_PROLOG_SOURCES)
    cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE)
    list(APPEND cute_sources "${source}")
endforeach()
add_cutepl_executable(cutepl ${cute_sources})

option(CUTE_PROLOG_APPLICATION_BENCHMARKS "Build application benchmarks with precompiled rules" OFF)
if(CUTE_PROLOG_APPLICATION_BENCHMARKS)
    add_cutepl_executable(cutepl-apps
        "${CMAKE_CURRENT_SOURCE_DIR}/bench/applications/routes.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/bench/applications/access.pl"
    )
endif()

if(BUILD_TESTING)
    add_cutepl_executable(cutepl-tests
        "${CMAKE_CURRENT_SOURCE_DIR}/bench/native-cycle.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/bench/native-ops-client.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/bench/native-ops-bridge.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/bench/native-ops-provider.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/bench/native-unicode-fixture.pl"
    )
    add_test(NAME cli COMMAND "${CMAKE_COMMAND}"
        "-DCUTEPL=$<TARGET_FILE:cutepl>"
        "-DCUTEPL_TESTS=$<TARGET_FILE:cutepl-tests>"
        "-DPROJECT_VERSION=${PROJECT_VERSION}"
        "-DEXAMPLE=${CMAKE_CURRENT_SOURCE_DIR}/examples/routes.pl"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake"
    )
endif()

install(TARGETS cutepl cutepl-codegen RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES README.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(DIRECTORY examples/ DESTINATION "${CMAKE_INSTALL_DATADIR}/cute-prolog/examples")

if(WIN32)
    set(CPACK_GENERATOR ZIP)
else()
    set(CPACK_GENERATOR TGZ)
endif()
string(TOLOWER "${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}" platform)
set(CUTE_PACKAGE_PLATFORM "${platform}" CACHE STRING "Platform name for distribution archives")
set(CPACK_PACKAGE_NAME cute-prolog)
set(CPACK_PACKAGE_FILE_NAME "cute-prolog-${PROJECT_VERSION}-${CUTE_PACKAGE_PLATFORM}")
include(CPack)
