#ifndef GFX1993_BASE_CONFIG_INCLUDED
#define GFX1993_BASE_CONFIG_INCLUDED

// Enables or disables Tracy profiling zones in the rasterizer. Set by the
// build: the GFX1993_ENABLE_TRACY CMake option (on by default) links Tracy's
// client and defines this to 1; without it, the zones compile to nothing.
// Profiling carries a small cost. Actual capture only happens when a Tracy
// profiler GUI is connected.
#ifndef GFX1993_ENABLE_PROFILING
#define GFX1993_ENABLE_PROFILING 0
#endif

// If set, prints error messages to stdout on invalid configurations.
#define GFX1993_VERBOSE_RENDER_CONFIG 1

// TODO: add base types, such as Framebuffer and Depthbuffer or
// Indexlist data types.


// How many varying vec4s a vertex shader can hand to a fragment shader, at
// least 1 (the skybox shaders use one). All of them are interpolated for every
// pixel, whether or not a shader uses them, so a program that needs fewer
// draws faster with fewer.
// Set it with the GFX1993_SHADER_VARYING_COUNT CMake option, not with a -D of
// your own: it changes the size of VertexOut and ShadingGeometry, so the
// library and the code using it have to agree.
#ifndef GFX1993_SHADER_VARYING_COUNT
#define GFX1993_SHADER_VARYING_COUNT 4
#endif
#if GFX1993_SHADER_VARYING_COUNT < 1
#error "GFX1993_SHADER_VARYING_COUNT has to be at least 1"
#endif

// Rasterizer::threadPool is the single gfx1993::ThreadPool shared by every
// parallel stage below -- one set of worker threads for the whole rasterizer,
// instead of each stage spinning up its own. Points are still processed
// serially; testing showed no performance increase. So is triangle clipping,
// which has little to do for triangles that are not cut.

// If set, uses the shared thread pool to transform vertices into clip space;
// i.e. it runs the Vertex Shader in parallel.
// Waking the pool costs more than transforming a few thousand vertices, so
// smaller draws run on the calling thread. Override with -D to tune.
#define GFX1993_PARALLEL_TRANSFORM 1
#ifndef GFX1993_PARALLEL_TRANSFORM_MIN_VERTICES
#define GFX1993_PARALLEL_TRANSFORM_MIN_VERTICES 8192
#endif

// If set, uses the shared thread pool to shade the screen-filling quad.
#define GFX1993_PARALLEL_SHADE_SCREENQUAD 1

// If set, uses the shared thread pool to shade screen triangles. This is
// only useful for large (in screen-space coverage) triangles. For smaller
// ones, the additional setup cost outweighs the performance gains: waking the
// pool and waiting for every worker costs tens of microseconds per triangle,
// more than shading a small triangle takes. So only triangles whose
// screen-space bounding box covers at least
// GFX1993_PARALLEL_SHADE_TRIANGLE_MIN_PIXELS pixels are spread across the
// pool; smaller ones are shaded on the calling thread. 1024 kept scenes of
// large triangles as fast as always parallelising, while scenes of many small
// triangles got about 9x faster. Override with -D to tune.
#define GFX1993_PARALLEL_SHADE_TRIANGLE 1
#ifndef GFX1993_PARALLEL_SHADE_TRIANGLE_MIN_PIXELS
#define GFX1993_PARALLEL_SHADE_TRIANGLE_MIN_PIXELS 1024
#endif

// If set, uses the shared thread pool to shade line fragments (drawLines).
// Unlike the row-partitioned triangle/quad fill, different lines can
// legitimately target the same pixel (e.g. shared wireframe/grid
// endpoints), so workers only compute shading in parallel -- the actual
// depth test and framebuffer/depthbuffer writes still happen serially
// afterwards, in original line order, to avoid racing on shared pixels.
#define GFX1993_PARALLEL_LINES 1

// TiledRasterizer: the tiles' width and height in pixels, and how many vertices
// or triangles a thread takes at a time. Override with -D to tune.
#ifndef GFX1993_TILE_SIZE
#define GFX1993_TILE_SIZE 64
#endif
#ifndef GFX1993_TILED_BATCH_SIZE
#define GFX1993_TILED_BATCH_SIZE 1024
#endif

// If enabled, adds another layer to the depth buffer that measures writes to
// each pixel.
#define GFX1993_DEPTHBUFFER_LOG_WRITES 1

// Constants to follow.
namespace gfx1993 {

// Internal rendering resolution. Currently only used to set up the Demo App.
constexpr unsigned int VGA_WIDTH = 640;
constexpr unsigned int VGA_HEIGHT = 480;

}  // namespace gfx1993

#endif // GFX1993_BASE_CONFIG_INCLUDED
