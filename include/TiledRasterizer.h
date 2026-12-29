#ifndef GFX1993_TILEDRASTERIZER_H
#define GFX1993_TILEDRASTERIZER_H

#include <cstddef>
#include <memory>

#include "Rasterizer.h"

namespace gfx1993 {

// Renders in queued mode: draw calls only record what to draw, and flush()
// draws all of it. The threads first share the vertices and the triangles of
// all draws, sort the triangles into square tiles of the screen, and then each
// draw whole tiles, one after the other. Every tile draws its triangles in the
// order they were given, so the result is the same as in the immediate mode of
// the Rasterizer it is based on, also with blending.
//
// The caller has to
// - keep the vertices and indices given to drawTriangles() alive and unchanged
//   until flush(). Everything else is copied, the shaders with their
//   snapshot(); what a shader points to must stay as it is, too.
// - call flush() before it reads the frame or depth buffer, or writes to them
//   itself, except with clearBuffers() and drawPixels().
//
// Points, draws with drawTriangleBounds, and draws with a fragment or index
// shader that has no snapshot() are drawn at once, after everything recorded
// before them.
class TiledRasterizer : public Rasterizer {
public:
  TiledRasterizer();
  ~TiledRasterizer() override; // Drops what was recorded but not flushed.

  void drawPoints(const RenderConfig &renderConfig, const VertexList &vertices,
                  const IndexList &indices) const override;

  void drawLines(const RenderConfig &renderConfig, const VertexList &vertices,
                 const IndexList &indices) const override;

  void drawTriangles(const RenderConfig &renderConfig,
                     const VertexList &vertices,
                     const IndexList &indices) const override;

  void drawScreenFillingQuad(const RenderConfig &renderConfig,
                             float depth = 0.f) override;

  // In its turn between the draws, and by all threads.
  void clearBuffers(const RenderConfig &renderConfig,
                    const glm::vec4 &clearColor) const override;
  void clearBuffers(const RenderConfig &renderConfig,
                    uint8_t clearIndex) const override;

  // The rectangles are tiles, in their turn between the draws and from several
  // threads at once. `fn` is copied, and called by flush().
  void drawPixels(const RenderConfig &renderConfig,
                  const PixelFunction &fn) const override;

  void flush() const override;

private:
  struct Queue;
  struct Counts;

  // Makes the copy of the configuration that a recorded draw keeps, except for
  // the vertex shader. False if the draw can't be recorded.
  bool copyForQueue(const RenderConfig &renderConfig, RenderConfig &copy) const;

  // The queue is for buffers of one size: flushes if these have another.
  void setBufferSize(const RenderConfig &renderConfig) const;

  // Clears the depth buffer; clearColors(first, last) does the rest.
  void clearInTiles(const RenderConfig &renderConfig,
                    const PixelFunction &clearColors) const;

  // The stages of flush().
  void transformQueuedVertices() const;
  void sortIntoTiles() const;
  void drawTiles() const;
  void drawTile(size_t tile, Counts &counts) const;

  std::unique_ptr<Queue> queue;
};

} // namespace gfx1993

#endif // GFX1993_TILEDRASTERIZER_H
