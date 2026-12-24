#ifndef RASTERISER_INCLUDED
#define RASTERISER_INCLUDED

#include <memory>

#include "Clipper.h"
#include "Pipeline.h"
#include "RenderConfig.h"
#include "RenderDebugInfo.h"
#include "ThreadPool.h"

namespace gfx1993 {

// Main class that does the heavy lifting in putting fragments into the
// framebuffer.
class Rasterizer {
public:
  virtual ~Rasterizer() = default;

  // Draws the vertices as points. Only the indexed vertices are drawn.
  void drawPoints(const RenderConfig &renderConfig,
                  const VertexList &vertices,
                  const IndexList &indices) const;

  // Draws the vertices as lines. Every two indices define the endpoints of a
  // line.
  void drawLines(const RenderConfig &renderConfig,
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
  void drawTriangles(const RenderConfig &renderConfig,
                     const VertexList &vertices,
                     const IndexList &indices) const;

  // Fills the screen in coordinates [0..1] with the given fragment shader.
  // Because no actual vertices are drawn, no vertex shader is used.
  // The depth is in window coordinates and is used for the depth test and the
  // depth write: 0 is the near plane (e.g. for overlays), 1 the far plane (e.g.
  // for backgrounds).
  void drawScreenFillingQuad(const RenderConfig &renderConfig,
                             float depth = 0.f);

  inline void resetDebugInfo() { debugInfo.reset(); }

  inline DebugInfo& getDebugInfo() { return debugInfo; }

  const Clipper& getClipper() const { return clipper; }

private:
  // Draws a line after it was clipped to the Viewport.
  void drawLine(const RenderConfig &renderConfig,
                const LinePrimitive &line) const;

  // Draws a triangle that was clipped to the viewport.
  void drawTriangle(const RenderConfig &renderConfig,
                    const TrianglePrimitive &t) const;

  // Vertex transform of the input vertices
  VertexOutList
  transformVertices(const VertexList &verticesIn,
                    const std::shared_ptr<VertexShader> &vertexShader) const;

  // Rasterizes a single fragment to the buffer after performing depth test and
  // alpha blending. This is called from both the drawTriangle and drawLine
  // methods. Returns whether the pixel was actually drawn or not.
  bool drawFragment(const RenderConfig &renderConfig,
                    const ShadingGeometry &geometry) const;

  // Rasterizes a single fragment /only/ to the depth buffer.
  bool drawDepthFragment(const RenderConfig &renderConfig,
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

  Clipper           clipper;
  mutable DebugInfo debugInfo;

  // Single pool backing every parallel stage in the rasterizer (vertex
  // transform, triangle clipping, screen-quad and triangle-fill shading), so
  // all of that work shares one set of worker threads instead of each stage
  // spinning up its own.
  mutable ThreadPool threadPool;
};

} // namespace gfx1993

#endif