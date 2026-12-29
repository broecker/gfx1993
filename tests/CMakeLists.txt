cmake_minimum_required(VERSION 3.9.0)

# Compile + link setup
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -O0 -g -DGLM_ENABLE_EXPERIMENTAL")

include(FetchContent)
# Pinned to an exact revision rather than a branch: GUnit has no ABI/API
# stability guarantee, and its EXPECT/ASSERT operator overloads have changed
# behaviour between revisions (the floating-point comparison path in
# GUnit/GAssert.h, for instance). Tracking `master` means a fresh
# FetchContent can pull different assertion semantics on any machine, on any
# day, with no local change to blame. This is v1.16.0 plus three commits,
# the last of which fixes variable printing on assertion failure.
FetchContent_Declare(
gunit
GIT_REPOSITORY https://github.com/cpp-testing/GUnit.git
GIT_TAG        b00874d951d67fb388960138ac8a9f20d24ade85
)
FETCHCONTENT_MAKEAVAILABLE(gunit)

include_directories(../include)

include_directories(../include)
add_executable(clipper-test ClipperTest.cpp)
target_link_libraries(clipper-test PRIVATE gfx1993 gunit)
add_test(NAME clipper COMMAND clipper-test)

add_executable(frustum-test FrustumTest.cpp)
target_link_libraries(frustum-test PRIVATE gfx1993 gunit)
add_test(NAME frustum COMMAND frustum-test)

add_executable(pipeline-test PipelineTest.cpp)
target_link_libraries(pipeline-test PRIVATE gfx1993 gunit)
add_test(NAME pipeline COMMAND pipeline-test)

add_executable(rasterizer-test RasterizerTest.cpp)
target_link_libraries(rasterizer-test PRIVATE gfx1993 gunit)
add_test(NAME rasterizer COMMAND rasterizer-test)

add_executable(tiled-rasterizer-test TiledRasterizerTest.cpp)
target_link_libraries(tiled-rasterizer-test PRIVATE gfx1993 gunit)
add_test(NAME tiled-rasterizer COMMAND tiled-rasterizer-test)

add_executable(threadpool-test ThreadPoolTest.cpp)
target_link_libraries(threadpool-test PRIVATE gfx1993 gunit)
add_test(NAME threadpool COMMAND threadpool-test)

add_executable(renderconfig-test RenderConfigTest.cpp)
target_link_libraries(renderconfig-test PRIVATE gfx1993 gunit)
add_test(NAME renderconfig COMMAND renderconfig-test)

add_executable(texture-test TextureTest.cpp)
target_link_libraries(texture-test PRIVATE gfx1993 gunit)
add_test(NAME texture COMMAND texture-test)

add_executable(camera-test CameraTest.cpp)
target_link_libraries(camera-test PRIVATE gfx1993 gunit)
add_test(NAME camera COMMAND camera-test)

add_executable(plygeometry-test PlyGeometryTest.cpp)
target_link_libraries(plygeometry-test PRIVATE gfx1993 gunit)
add_test(NAME plygeometry COMMAND plygeometry-test)

add_executable(framebuffer-test FramebufferTest.cpp)
target_link_libraries(framebuffer-test PRIVATE gfx1993 gunit)
add_test(NAME framebuffer COMMAND framebuffer-test)

add_executable(indexedframebuffer-test IndexedFramebufferTest.cpp)
target_link_libraries(indexedframebuffer-test PRIVATE gfx1993 gunit)
add_test(NAME indexedframebuffer COMMAND indexedframebuffer-test)

add_executable(depthbuffer-test DepthbufferTest.cpp)
target_link_libraries(depthbuffer-test PRIVATE gfx1993 gunit)
add_test(NAME depthbuffer COMMAND depthbuffer-test)

add_executable(boundingvolumes-test BoundingVolumesTest.cpp)
target_link_libraries(boundingvolumes-test PRIVATE gfx1993 gunit)
add_test(NAME boundingvolumes COMMAND boundingvolumes-test)