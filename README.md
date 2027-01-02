# Gfx:1993 - Artisanal Software Rendering

## Wat
This is a software-based rasterizer/3D engine. It's fairly low-level and
barebones. I use it to explore and teach myself about 3D graphics pipelines.
When I started working on it, OpenGL 2.0 was widely used, so that's what I used
as a model for the pipeline. 

The rasterizer supports triangle, line and point primitives provided as vertex
and index lists. It uses a vertex and a fragment shader to actually transform
the vertices and calculate the fragment color, so it's fairly flexible.
Performance, however, is not the prime focus of this project. 

### 256 colors
To draw like the games of 1993, with one byte per pixel and a palette, give the
`RenderConfig` an `IndexedFramebuffer` and an `IndexShader` instead of a
`Framebuffer` and a `FragmentShader`. The shader writes palette indices, a row
of pixels at a time. For instance, with a table for each distance that maps the
palette to its hazy colors:

```cpp
struct HazyTexture : gfx1993::IndexShader {
  const uint8_t *texels;               // 256 x 256
  std::array<uint8_t, 256> haze[16];   // near to far

  void shadeSpan(const gfx1993::ShadingSpan &span, uint8_t *pixels,
                 bool *holes) override {
    for (int i = 0; i < span.size; ++i) {
      const glm::ivec2 t(span.texcoord(i) * 255.f);
      const uint8_t texel = texels[t.y * 256 + t.x];
      if (texel == 0) {
        holes[i] = true;               // transparent
      } else {
        pixels[i] = haze[int(span.depth(i) * 15)][texel];
      }
    }
  }
};
```

This is also the fastest way to draw. `IndexedFramebuffer::palette` can be
changed at any time, and `getUint8RgbaBuffer()` gives the picture in its colors.

## License
MIT Open-Source license; see LICENSE in this root folder. 

## Build and Dependencies
The project's build file can be created using cmake. Tested on Ubuntu without
problems but YMMV. 

To build run:
```sh
cmake -B build -S . -DCMAKE_INSTALL_PREFIX:PATH=${HOME}
cd build
make -j

# Optionally:
make install
```

This makes an optimized Release build, with asserts turned off. For debugging,
pass `-DCMAKE_BUILD_TYPE=Debug` to the first command.

Unit tests can be found under `tests/` and run with `ctest`. Example binaries
are found in `examples/` and can be run individually.

The examples and tests are built when gfx1993 is the top-level project. A
project that includes gfx1993 (with `add_subdirectory` or `FetchContent`) gets
just the library by default and doesn't download the examples' and tests'
dependencies. The `GFX1993_BUILD_EXAMPLES` and `GFX1993_BUILD_TESTS` options
override this either way.

`GFX1993_SHADER_VARYING_COUNT` (4 by default, at least 1) sets how many varying
`vec4`s are interpolated for every pixel. If your shaders use fewer, lower it to
draw faster:

```sh
cmake -B build -S . -DGFX1993_SHADER_VARYING_COUNT=1
```

A project that includes gfx1993 can set it as a cache variable before
`add_subdirectory` or `FetchContent_MakeAvailable`.

Dependencies: 
- glm
- SDL2
- abseil

CMake looks for these on the system first; any that aren't installed are
fetched and built from source automatically instead, so a fresh checkout
builds without installing anything by hand. The
[Tracy](https://github.com/wolfpld/tracy) profiler client (when
`GFX1993_ENABLE_TRACY` is on) and [Dear ImGui](https://github.com/ocornut/imgui)
(used by the example demo app for its FPS/rasterizer-stats overlay, when the
examples are built) are always fetched and built this way, since neither ships
an installable CMake package.

## TODOs
This is an unsorted list of outstanding tasks.

- Clean up the rasterizer. There's a lot of old, untouched code in there. Rasterizer should become an abstract class so 
that specialized rasterizers can be easily implemented.
- Add an RGB -> indexed color translation, so that true color pictures and textures can be used with an
`IndexedFramebuffer`: do a Voronoi triangulation of the palette, and pick the correct index color through it.
- Add dithering
- Add png input/output
- Add example with BSP tree traversal after disabling depth writes.
- Add other rasterizers
- Finish tile-based rendering: `TiledRasterizer` queues draws and draws them by screen tiles in `flush()`, but points
are still drawn at once, and the vertices of lines are transformed and clipped in the draw call.
- Add WAD file loading :) 
- Add Voxel and Voxelspace-like rendering
- Add portal-based rendering demo
