cmake_minimum_required(VERSION 3.12.0)
project(gfx1993 VERSION 0.5.0 LANGUAGES CXX)

option(BUILD_SHARED_LIBS "Build using shared libraries" OFF)

# The examples and tests are built by default only when gfx1993 is the top-level project.
# A project that pulls gfx1993 in (add_subdirectory / FetchContent) then doesn't have to
# download and configure their dependencies (Dear ImGui, SDL2 and GUnit with its
# submodules), which can take minutes.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(GFX1993_IS_TOP_LEVEL ON)
else()
    set(GFX1993_IS_TOP_LEVEL OFF)
endif()

# Build with full optimizations unless asked otherwise. Projects that pull gfx1993 in keep
# their own build type, and multi-config generators (e.g. Visual Studio, Xcode) choose it at
# build time instead.
get_property(GFX1993_IS_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(GFX1993_IS_TOP_LEVEL AND NOT GFX1993_IS_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE)
    message(STATUS "No build type set, using Release")
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
option(GFX1993_BUILD_EXAMPLES "Build the examples" ${GFX1993_IS_TOP_LEVEL})
option(GFX1993_BUILD_TESTS "Build the unit tests" ${GFX1993_IS_TOP_LEVEL})

set(GFX1993_SHADER_VARYING_COUNT 4 CACHE STRING
    "How many varying vec4s are interpolated for every pixel (at least 1); see include/config.h")
if(NOT GFX1993_SHADER_VARYING_COUNT MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "GFX1993_SHADER_VARYING_COUNT has to be a number, at least 1; "
                        "it is '${GFX1993_SHADER_VARYING_COUNT}'")
endif()

# Compile + link setup
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -O2 -DGLM_ENABLE_EXPERIMENTAL")
set(CMAKE_CXX_STANDARD 17)

# Requirements
#
# glm and abseil are looked up on the system first; if either isn't
# installed, it's fetched and built from source instead, so a fresh checkout
# builds without any manual dependency installation.

include(FetchContent)

# Fetched dependencies (e.g. SDL2, below) may call include(CTest), which
# flips the BUILD_TESTING cache variable to ON project-wide and would make
# unrelated vendored test frameworks try to build their own test suites.
# gfx1993's own tests (tests/) aren't gated by this variable, so it's safe
# to force off here.
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

find_package(glm CONFIG QUIET)
if(NOT glm_FOUND)
    message(STATUS "glm not found on the system, fetching it instead")
    FetchContent_Declare(
        glm
        GIT_REPOSITORY https://github.com/g-truc/glm.git
        GIT_TAG        1.0.1
    )
    FetchContent_MakeAvailable(glm)
endif()

find_package(absl CONFIG QUIET)
if(NOT absl_FOUND)
    message(STATUS "abseil not found on the system, fetching it instead")
    set(ABSL_PROPAGATE_CXX_STD ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        abseil-cpp
        GIT_REPOSITORY https://github.com/abseil/abseil-cpp.git
        GIT_TAG        20240722.0
    )
    FetchContent_MakeAvailable(abseil-cpp)
endif()

# Tracy profiler client. Zones are instrumented via include/Profiler.h;
# actual capture only happens once a Tracy profiler GUI connects.
option(GFX1993_ENABLE_TRACY "Build with the Tracy profiler client" ON)
if(GFX1993_ENABLE_TRACY)
    set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        tracy
        GIT_REPOSITORY https://github.com/wolfpld/tracy.git
        GIT_TAG        v0.11.1
    )
    FetchContent_MakeAvailable(tracy)
endif()

add_library(gfx1993
    src/BoundingVolumes.cpp
    src/Clipper.cpp
    src/Camera.cpp  
    src/Depthbuffer.cpp
    src/Framebuffer.cpp
    src/Frustum.cpp
    src/Geometry.cpp
    src/IndexedFramebuffer.cpp
    src/Pipeline.cpp
    src/PlyGeometry.cpp
    src/Rasterizer.cpp
    src/RenderConfig.cpp
    src/RenderDebugInfo.cpp
    src/Shader.cpp
    src/Texture.cpp
    src/ThreadPool.cpp
    src/TiledRasterizer.cpp
    src/Viewport.cpp
)

# glm is header-only. A glm found by find_package() provides the imported target
# glm::glm. The glm fetched above is a regular build-tree target outside any export
# set, which gfx1993's export()/install(EXPORT) can't reference; use its include path.
if(DEFINED glm_SOURCE_DIR)
    target_include_directories(gfx1993 SYSTEM PUBLIC $<BUILD_INTERFACE:${glm_SOURCE_DIR}>)
elseif(TARGET glm::glm)
    target_link_libraries(gfx1993 PUBLIC glm::glm)
endif()

target_include_directories(gfx1993 PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
    PRIVATE src)

# Public, because it changes the size of the vertex structs.
target_compile_definitions(gfx1993 PUBLIC
    GFX1993_SHADER_VARYING_COUNT=${GFX1993_SHADER_VARYING_COUNT})

if(GFX1993_ENABLE_TRACY)
    target_link_libraries(gfx1993 PUBLIC TracyClient)
    # Public, so code including Profiler.h agrees with the library.
    target_compile_definitions(gfx1993 PUBLIC GFX1993_ENABLE_PROFILING=1)
endif()

include(GNUInstallDirs)
install(TARGETS ${PROJECT_NAME} EXPORT gfx1993-config  
    ARCHIVE  DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY  DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME  DESTINATION ${CMAKE_INSTALL_BINDIR})


install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/${PROJECT_NAME})

install(EXPORT gfx1993-config DESTINATION share/gfx1993/cmake)

export(TARGETS ${PROJECT_NAME} FILE gfx1993-config.cmake)

if(GFX1993_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(GFX1993_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
