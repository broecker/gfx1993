#ifndef RASTERISER_INCLUDED
#define RASTERISER_INCLUDED

#include <cstdint>
#include <functional>
#include <memory>

#include "Clipper.h"
#include "Pipeline.h"
#include "RenderConfig.h"
#include "RenderDebugInfo.h"
#include "ThreadPool.h"

namespace gfx1993 {

class TriangleFiller; // Private to the library.

// Main class that does the heavy lifting in putting fragments into the
// framebuffer.
//
// It renders in immediate mode: a draw call has drawn everything into the
// buffers when it returns. TiledRasterizer renders in queued mode instead, so
// code that takes any Rasterizer has to call flush() before it reads the
// buffers.
class Rasterizer {
public:
  virtual ~Rasterizer() = default;

  // Draws the vertices as points. Only the indexed vertices are drawn.
  virtual void drawPoints(const RenderConfig &renderConfig,
                          const VertexList &vertices,
                          const IndexList &indices) const;

  // Draws the vertices as lines. Every two indices define the endpoints of a
  // line.
  virtual void drawLines(const RenderConfig &renderConfig,
                         const VertexList &vertices,
                         const IndexList &indices) const;

  // Draws a continuous line strip; each index is considered to be the either
  // the midpoint between two lines, or the endpoint in case of the first and
  // last index. To draw a closed loop, make sure that the first and last index
  // are the same; i.e. [0, 1, 2, 3, 0]
  void drawLineStrip(const RenderConfig &renderConfig,
                     const VertexList &vertices,
                     const IndexList &indices) const;

  // Draws the vertices as lines. Every three indices are treated as the three
  // corners of a triangle. Triangles are defined counter-clockwise.
  virtual void drawTriangles(const RenderConfig &renderConfig,
                             const VertexList &vertices,
                             const IndexList &indices) const;

  // Fills the screen in coordinates [0..1] with the given fragment shader.
  // Because no actual vertices are drawn, no vertex shader is used.
  // The depth is in window coordinates and is used for the depth test and the
  // depth write: 0 is the near plane (e.g. for overlays), 1 the far plane (e.g.
  // for backgrounds).
  virtual void drawScreenFillingQuad(const RenderConfig &renderConfig,
                                     float depth = 0.f);

  // As renderConfig.clearBuffers(): all of the buffers, not just the viewport.
  virtual void clearBuffers(const RenderConfig &renderConfig,
                            const glm::vec4 &clearColor) const;
  virtual void clearBuffers(const RenderConfig &renderConfig,
                            uint8_t clearIndex) const;

  // For writing to the buffers without a shader: calls `fn(first, last)` for
  // rectangles (pixels of the buffers, both corners included) that together
  // are the viewport. Here it is one call, but `fn` should be ready for several
  // from different threads, up to the next flush(): it may only touch the
  // pixels in its rectangle, and has to hold copies of what it needs.
  using PixelFunction =
      std::function<void(const glm::ivec2 &first, const glm::ivec2 &last)>;
  virtual void drawPixels(const RenderConfig &renderConfig,
                          const PixelFunction &fn) const;

  // Finishes drawing. There is never anything left to do in immediate mode.
  virtual void flush() const {}

  inline void resetDebugInfo() { debugInfo.reset(); }

  inline DebugInfo& getDebugInfo() { return debugInfo; }

  const Clipper& getClipper() const { return clipper; }

protected:
  // Vertex transform of the input vertices
  VertexOutList
  transformVertices(const VertexList &verticesIn,
                    const std::shared_ptr<VertexShader> &vertexShader) const;

  // The lines that drawLines() draws: transformed, clipped to the viewport and
  // divided by w.
  LinePrimitiveList assembleLines(const RenderConfig &renderConfig,
                                  const VertexList &vertices,
                                  const IndexList &indices) const;

  // Rasterizes a single fragment to the buffer after performing depth test and
  // alpha blending. This is called from both the drawTriangle and drawLine
  // methods. Returns whether the pixel was actually drawn or not.
  bool drawFragment(const RenderConfig &renderConfig,
                    const ShadingGeometry &geometry) const;

  Clipper clipper;
  mutable DebugInfo debugInfo;

  // Single pool backing every parallel stage in the rasterizer (vertex
  // transform, line shading, screen-quad and triangle-fill shading), so
  // all of that work shares one set of worker threads instead of each stage
  // spinning up its own.
  mutable ThreadPool threadPool;

private:
  // Draws a line after it was clipped to the Viewport.
  void drawLine(const RenderConfig &renderConfig,
                const LinePrimitive &line) const;

  // Draws a triangle that was clipped to the viewport. `filler` is for those
  // that are drawn on the calling thread.
  void drawTriangle(const RenderConfig &renderConfig,
                    const TrianglePrimitive &t, TriangleFiller &filler) const;

  // Rasterizes a single fragment /only/ to the depth buffer.
  bool drawDepthFragment(const RenderConfig &renderConfig,
                         const ShadingGeometry &geometry) const;

  // drawFragment() for an indexedFramebuffer.
  bool drawIndexFragment(const RenderConfig &renderConfig,
                         const ShadingGeometry &geometry) const;

  // Commits an already-shaded fragment (produced ahead of time, e.g. by the
  // parallel line-shading path in drawLines) to the depth/frame buffers:
  // depth test, discard, depth write, blend, and color write -- everything
  // drawFragment() does *after* invoking the fragment shader. Kept separate
  // from drawFragment() so that method's early depth-reject-before-shading
  // optimization (used by the hot triangle/quad fill paths) stays untouched.
  bool commitShadedFragment(const RenderConfig &renderConfig,
                            const glm::ivec2 &windowCoord, float depth,
                            const Fragment &frag) const;
};

} // namespace gfx1993

#endif