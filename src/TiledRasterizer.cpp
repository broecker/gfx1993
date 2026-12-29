// A flush has three stages, each shared by all threads of the pool:
// 1. Vertices: every recorded draw's vertices are transformed.
// 2. Triangles: batches of them are clipped and culled, and each batch sorts
//    what is left into the tiles its bounds touch.
// 3. Tiles: each is drawn by one thread, which goes through the batches in the
//    order of the draw calls. No two threads write to the same pixel.

#include "TiledRasterizer.h"

#include "Depthbuffer.h"
#include "Framebuffer.h"
#include "Profiler.h"
#include "Shader.h"
#include "TriangleFill.h"
#include "Viewport.h"
#include "config.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <typeinfo>
#include <utility>
#include <vector>

using glm::ivec2;
using glm::vec3;

namespace gfx1993 {

namespace {

constexpr int kTileSize = GFX1993_TILE_SIZE;
constexpr size_t kBatchSize = GFX1993_TILED_BATCH_SIZE;
constexpr uint32_t kCut = std::numeric_limits<uint32_t>::max();

// What clipping, culling and binning need of a transformed vertex, apart from
// its large attributes.
struct VertexPosition {
  vec3 ndc;
  vec3 window;          // z is the depth
  unsigned int outside; // Clipper::outsidePlanes()
};

// A triangle to draw. Its attributes stay with the vertices until a pixel of it
// is visible.
struct BinnedTriangle {
  vec3 a, b, c; // window coordinates
  // Its vertices in the draw; or, if clipping cut it, v[0] is its index in
  // Batch::cut and v[1] is kCut.
  uint32_t v[3];
};

// A recorded draw call.
struct Draw {
  enum Kind { Triangles, Lines, ScreenQuad, Pixels } kind;
  RenderConfig config; // its shaders and viewport are copies

  // Triangles. The caller keeps the vertices and indices alive.
  const VertexList *vertices = nullptr;
  const IndexList *indices = nullptr;
  VertexOutList transformed; // during the call, if it had to be then
  VertexOut *out = nullptr;  // the transformed vertices
  VertexPosition *positions = nullptr;

  LinePrimitiveList lines; // clipped, and divided by w
  float depth = 0.f;       // of the quad
  Rasterizer::PixelFunction pixels;
};

// A range of a draw's primitives, sorted into tiles.
struct Batch {
  const Draw *draw = nullptr;
  size_t begin = 0, end = 0; // of the draw's indices, or its lines

  std::vector<BinnedTriangle> triangles;
  TrianglePrimitiveList cut;
  uint32_t drawn = 0, culled = 0;

  // The primitives of tile t: items[starts[t]] up to items[starts[t + 1]].
  std::vector<uint32_t> starts, items;
};

// The tiles of the screen.
struct TileGrid {
  int columns, rows;

  explicit TileGrid(const ivec2 &size)
      : columns((size.x + kTileSize - 1) / kTileSize),
        rows((size.y + kTileSize - 1) / kTileSize) {}
  size_t count() const { return static_cast<size_t>(columns) * rows; }
  ivec2 first(size_t tile) const {
    return ivec2(tile % columns, tile / columns) * kTileSize;
  }

  template <typename Fn>
  void forEach(const ivec2 &min, const ivec2 &max, Fn &&fn) const {
    for (int y = min.y / kTileSize; y <= max.y / kTileSize; ++y) {
      for (int x = min.x / kTileSize; x <= max.x / kTileSize; ++x) {
        fn(static_cast<size_t>(y) * columns + x);
      }
    }
  }
};

// The shader's snapshot(), if it has one that can stand in for it: a subclass
// that didn't override the function would lose its own part.
template <typename Shader>
std::shared_ptr<Shader> usableSnapshot(const Shader &shader) {
  std::shared_ptr<Shader> copy = shader.snapshot();
  if (copy) {
    const Shader &copied = *copy;
    if (typeid(copied) != typeid(shader)) {
      return nullptr;
    }
  }
  return copy;
}

VertexPosition positionOf(const VertexOut &v, const Viewport &viewport,
                          const Clipper &clipper) {
  // As perspectiveDivide() has it.
  const glm::vec4 ndc = v.clipPosition / v.clipPosition.w;
  return {vec3(ndc), viewport.calculateWindowCoordinates(ndc),
          clipper.outsidePlanes(v.clipPosition)};
}

bool facesAway(const vec3 &a, const vec3 &b, const vec3 &c) {
  return glm::normalize(glm::cross(b - a, c - a)).z <= 0;
}

// Fills the batch's bins from the bounds (inside the screen; empty if min is
// past max) of each of its primitives: counts them for each tile, then puts
// them in, which keeps their order.
template <typename BoundsOf>
void fillBins(Batch &batch, const TileGrid &grid, size_t count,
              BoundsOf &&boundsOf) {
  std::vector<uint32_t> &starts = batch.starts;
  starts.assign(grid.count() + 2, 0);
  const auto each = [&](auto &&fn) {
    for (size_t i = 0; i < count; ++i) {
      ivec2 min, max;
      boundsOf(i, min, max);
      if (min.x <= max.x && min.y <= max.y) {
        grid.forEach(min, max, [&](size_t tile) { fn(tile, i); });
      }
    }
  };
  // One place further on, so that filling the bins moves the starts there.
  each([&](size_t tile, size_t) { ++starts[tile + 2]; });
  for (size_t t = 2; t < starts.size(); ++t) {
    starts[t] += starts[t - 1];
  }
  batch.items.resize(starts.back());
  each([&](size_t tile, size_t i) {
    batch.items[starts[tile + 1]++] = static_cast<uint32_t>(i);
  });
}

// Clips and culls the batch's triangles.
void clipTriangles(Batch &batch, const Clipper &clipper) {
  const Draw &d = *batch.draw;
  const Viewport &viewport = *d.config.viewport;
  const IndexList &indices = *d.indices;
  for (size_t i = batch.begin; i < batch.end; i += 3) {
    const uint32_t ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
    const VertexPosition &a = d.positions[ia], &b = d.positions[ib],
                         &c = d.positions[ic];
    if (a.outside & b.outside & c.outside) {
      continue;
    }
    if ((a.outside | b.outside | c.outside) == 0) {
      if (d.config.cullBackFaces && facesAway(a.ndc, b.ndc, c.ndc)) {
        ++batch.culled;
      } else {
        batch.triangles.push_back({a.window, b.window, c.window, {ia, ib, ic}});
      }
      continue;
    }
    size_t part = batch.cut.size();
    clipper.clipTriangleToNdc(d.out[ia], d.out[ib], d.out[ic], batch.cut);
    for (; part < batch.cut.size(); ++part) {
      TrianglePrimitive &t = batch.cut[part];
      perspectiveDivide(t.a);
      perspectiveDivide(t.b);
      perspectiveDivide(t.c);
      if (d.config.cullBackFaces &&
          facesAway(vec3(t.a.clipPosition), vec3(t.b.clipPosition),
                    vec3(t.c.clipPosition))) {
        ++batch.culled;
        continue;
      }
      batch.triangles.push_back(
          {viewport.calculateWindowCoordinates(t.a.clipPosition),
           viewport.calculateWindowCoordinates(t.b.clipPosition),
           viewport.calculateWindowCoordinates(t.c.clipPosition),
           {static_cast<uint32_t>(part), kCut, kCut}});
    }
  }
  batch.drawn = static_cast<uint32_t>(batch.triangles.size());
}

void sortTriangles(Batch &batch, const TileGrid &grid) {
  const Viewport &viewport = *batch.draw->config.viewport;
  const ivec2 last = viewport.origin + viewport.size - 1;
  fillBins(batch, grid, batch.triangles.size(),
           [&](size_t i, ivec2 &min, ivec2 &max) {
             const BinnedTriangle &t = batch.triangles[i];
             TriangleSetup s(t.a, t.b, t.c);
             s.clip(viewport.origin, last);
             min = s.min;
             max = s.empty() ? min - 1 : s.max;
           });
}

void sortLines(Batch &batch, const TileGrid &grid) {
  const Viewport &viewport = *batch.draw->config.viewport;
  const LinePrimitiveList &lines = batch.draw->lines;
  const auto pixelOf = [&](const VertexOut &v) {
    return windowPixel(viewport,
                       viewport.calculateWindowCoordinates(v.clipPosition));
  };
  // walkLine() draws nothing if both ends are on the same pixel.
  for (const LinePrimitive &line : lines) {
    batch.drawn += pixelOf(line.a) != pixelOf(line.b);
  }
  fillBins(batch, grid, lines.size(), [&](size_t i, ivec2 &min, ivec2 &max) {
    const ivec2 a = pixelOf(lines[i].a), b = pixelOf(lines[i].b);
    min = glm::min(a, b);
    max = a == b ? min - 1 : glm::max(a, b);
  });
}

// Draws the part of a triangle that is between two pixels.
void drawTrianglePart(const Batch &batch, const BinnedTriangle &t,
                      const ivec2 &first, const ivec2 &last,
                      TriangleFiller &filler) {
  TriangleSetup setup(t.a, t.b, t.c);
  const ivec2 min = setup.min, max = setup.max;
  setup.clip(first, last);
  if (setup.empty() ||
      ((min != setup.min || max != setup.max) && setup.missesBounds())) {
    return;
  }
  // Most triangles far away are small and hidden: only put together those of
  // which something is seen.
  std::optional<TrianglePrimitive> whole;
  const auto primitive = [&]() -> const TrianglePrimitive & {
    if (t.v[1] == kCut) {
      return batch.cut[t.v[0]];
    }
    if (!whole) {
      const VertexOut *out = batch.draw->out;
      whole.emplace(out[t.v[0]], out[t.v[1]], out[t.v[2]]);
      perspectiveDivide(whole->a);
      perspectiveDivide(whole->b);
      perspectiveDivide(whole->c);
    }
    return *whole;
  };
  for (int y = setup.min.y; y <= setup.max.y; ++y) {
    filler.fillRow(batch.draw->config, setup, y, primitive);
  }
}

// Draws the part of a line that is between two pixels.
template <typename DrawPixel>
void drawLinePart(const RenderConfig &config, const LinePrimitive &line,
                  const ivec2 &first, const ivec2 &last, DrawPixel &&drawPixel,
                  FragmentCounts &counts) {
  walkLine(config, line, [&](const ivec2 &p, float depth, float t) {
    if (p.x < first.x || p.y < first.y || p.x > last.x || p.y > last.y) {
      return;
    }
    ShadingGeometry sgeo = line.rasterize(t);
    sgeo.windowCoord = p;
    sgeo.depth = depth;
    counts.add(drawPixel(sgeo));
  });
}

} // namespace

struct TiledRasterizer::Queue {
  ivec2 size{0}; // of the buffers, the same for all draws of a flush
  // All of these keep their elements, and with them their memory, for the next
  // flush.
  std::vector<Draw> draws;
  std::vector<Batch> batches;
  size_t drawCount = 0, batchCount = 0;
  std::vector<VertexOut> out; // of all draws, one after the other
  std::vector<VertexPosition> positions;

  Draw &add(Draw::Kind kind, RenderConfig &&config) {
    if (drawCount == draws.size()) {
      draws.emplace_back();
    }
    Draw &d = draws[drawCount++];
    d.kind = kind;
    d.config = std::move(config);
    return d;
  }

  void addBatch(const Draw &draw, size_t begin, size_t end) {
    if (batchCount == batches.size()) {
      batches.emplace_back();
    }
    Batch &b = batches[batchCount++];
    b.draw = &draw;
    b.begin = begin;
    b.end = end;
    b.triangles.clear();
    b.cut.clear();
    b.drawn = b.culled = 0;
  }

  // Lets go of the shaders and buffers, but keeps the memory.
  void clear() {
    for (size_t i = 0; i < drawCount; ++i) {
      draws[i].config = {};
      draws[i].transformed.clear();
      draws[i].lines.clear();
      draws[i].pixels = nullptr;
    }
    drawCount = batchCount = 0;
  }
};

struct TiledRasterizer::Counts {
  FragmentCounts triangles, lines, screenQuad;
};

TiledRasterizer::TiledRasterizer() : queue(std::make_unique<Queue>()) {}
TiledRasterizer::~TiledRasterizer() = default;

void TiledRasterizer::setBufferSize(const RenderConfig &renderConfig) const {
  const ivec2 size = renderConfig.bufferSize();
  if (size != queue->size) {
    flush();
    queue->size = size;
  }
}

bool TiledRasterizer::copyForQueue(const RenderConfig &renderConfig,
                                   RenderConfig &copy) const {
  if (!renderConfig.isValid() || renderConfig.drawTriangleBounds) {
    return false;
  }
  std::shared_ptr<FragmentShader> shader;
  std::shared_ptr<IndexShader> indexShader;
  if (renderConfig.indexedFramebuffer) {
    indexShader = usableSnapshot(*renderConfig.indexShader);
  } else {
    shader = usableSnapshot(*renderConfig.fragmentShader);
  }
  if (!shader && !indexShader) {
    return false;
  }
  setBufferSize(renderConfig);
  copy = renderConfig;
  copy.fragmentShader = std::move(shader);
  copy.indexShader = std::move(indexShader);
  copy.viewport = std::make_shared<Viewport>(*renderConfig.viewport);
  return true;
}

void TiledRasterizer::drawPoints(const RenderConfig &renderConfig,
                                 const VertexList &vertices,
                                 const IndexList &indices) const {
  flush();
  Rasterizer::drawPoints(renderConfig, vertices, indices);
}

void TiledRasterizer::drawLines(const RenderConfig &renderConfig,
                                const VertexList &vertices,
                                const IndexList &indices) const {
  RenderConfig config;
  if (indices.size() % 2 == 1 || !copyForQueue(renderConfig, config)) {
    flush();
    Rasterizer::drawLines(renderConfig, vertices, indices);
    return;
  }
  GFX1993_ZONE_N("rasterize.lines.record");
  debugInfo.lines.processed++;
  queue->add(Draw::Lines, std::move(config)).lines =
      assembleLines(renderConfig, vertices, indices);
}

void TiledRasterizer::drawTriangles(const RenderConfig &renderConfig,
                                    const VertexList &vertices,
                                    const IndexList &indices) const {
  RenderConfig config;
  if (!copyForQueue(renderConfig, config)) {
    flush();
    Rasterizer::drawTriangles(renderConfig, vertices, indices);
    return;
  }
  GFX1993_ZONE_N("rasterize.tris.record");
  debugInfo.triangles.processed++;
  config.vertexShader = usableSnapshot(*renderConfig.vertexShader);
  Draw &d = queue->add(Draw::Triangles, std::move(config));
  d.vertices = &vertices;
  d.indices = &indices;
  if (d.config.vertexShader) {
    d.config.vertexShader->beginDraw();
  } else {
    d.transformed = transformVertices(vertices, renderConfig.vertexShader);
  }
}

void TiledRasterizer::drawScreenFillingQuad(const RenderConfig &renderConfig,
                                            float depth) {
  RenderConfig config;
  if (!copyForQueue(renderConfig, config)) {
    flush();
    Rasterizer::drawScreenFillingQuad(renderConfig, depth);
    return;
  }
  debugInfo.screenFillingQuad.processed++;
  debugInfo.screenFillingQuad.drawn++;
  queue->add(Draw::ScreenQuad, std::move(config)).depth = depth;
}

void TiledRasterizer::clearBuffers(const RenderConfig &renderConfig,
                                   const glm::vec4 &clearColor) const {
  clearInTiles(renderConfig,
               [framebuffer = renderConfig.framebuffer,
                clearColor](const ivec2 &first, const ivec2 &last) {
                 if (framebuffer) {
                   framebuffer->clear(clearColor, first, last);
                 }
               });
}

void TiledRasterizer::clearBuffers(const RenderConfig &renderConfig,
                                   uint8_t clearIndex) const {
  clearInTiles(renderConfig,
               [framebuffer = renderConfig.indexedFramebuffer,
                clearIndex](const ivec2 &first, const ivec2 &last) {
                 if (framebuffer) {
                   framebuffer->clear(clearIndex, first, last);
                 }
               });
}

void TiledRasterizer::clearInTiles(const RenderConfig &renderConfig,
                                   const PixelFunction &clearColors) const {
  RenderConfig whole;
  whole.framebuffer = renderConfig.framebuffer;
  whole.indexedFramebuffer = renderConfig.indexedFramebuffer;
  whole.depthbuffer = renderConfig.depthbuffer;
  whole.viewport =
      std::make_shared<Viewport>(ivec2(0), renderConfig.bufferSize());
  drawPixels(whole, [depthbuffer = whole.depthbuffer,
                     clearColors](const ivec2 &first, const ivec2 &last) {
    clearColors(first, last);
    if (depthbuffer) {
      depthbuffer->clear(std::numeric_limits<float>::max(), first, last);
    }
  });
}

void TiledRasterizer::drawPixels(const RenderConfig &renderConfig,
                                 const PixelFunction &fn) const {
  setBufferSize(renderConfig);
  RenderConfig config;
  config.viewport = std::make_shared<Viewport>(*renderConfig.viewport);
  queue->add(Draw::Pixels, std::move(config)).pixels = fn;
}

void TiledRasterizer::flush() const {
  if (queue->drawCount == 0) {
    return;
  }
  GFX1993_ZONE_N("rasterize.flush");
  transformQueuedVertices();
  sortIntoTiles();
  drawTiles();
  queue->clear();
}

void TiledRasterizer::transformQueuedVertices() const {
  Queue &q = *queue;
  size_t vertexCount = 0;
  for (size_t i = 0; i < q.drawCount; ++i) {
    if (q.draws[i].kind == Draw::Triangles) {
      vertexCount += q.draws[i].vertices->size();
    }
  }
  if (q.positions.size() < vertexCount) {
    q.out.resize(vertexCount);
    q.positions.resize(vertexCount);
  }

  struct VertexRange {
    Draw *draw;
    size_t begin, end;
  };
  std::vector<VertexRange> ranges;
  vertexCount = 0;
  for (size_t i = 0; i < q.drawCount; ++i) {
    Draw &d = q.draws[i];
    if (d.kind != Draw::Triangles) {
      continue;
    }
    d.out = d.config.vertexShader ? q.out.data() + vertexCount
                                  : d.transformed.data();
    d.positions = q.positions.data() + vertexCount;
    const size_t count = d.vertices->size();
    vertexCount += count;
    for (size_t v = 0; v < count; v += kBatchSize) {
      ranges.push_back({&d, v, std::min(v + kBatchSize, count)});
    }
  }

  threadPool.parallelTasks(ranges.size(), [&](size_t, size_t task) {
    GFX1993_ZONE_N("rasterize.flush.vertices");
    const VertexRange &r = ranges[task];
    Draw &d = *r.draw;
    for (size_t i = r.begin; i < r.end; ++i) {
      if (d.config.vertexShader) {
        d.out[i] = d.config.vertexShader->transformSingle((*d.vertices)[i]);
      }
      d.positions[i] = positionOf(d.out[i], *d.config.viewport, clipper);
    }
  });
}

void TiledRasterizer::sortIntoTiles() const {
  Queue &q = *queue;
  for (size_t i = 0; i < q.drawCount; ++i) {
    const Draw &d = q.draws[i];
    if (d.kind != Draw::Triangles) {
      q.addBatch(d, 0, d.lines.size());
      continue;
    }
    const size_t count = d.indices->size() / 3 * 3;
    for (size_t t = 0; t < count; t += 3 * kBatchSize) {
      q.addBatch(d, t, std::min(t + 3 * kBatchSize, count));
    }
  }

  const TileGrid grid(q.size);
  threadPool.parallelTasks(q.batchCount, [&](size_t, size_t task) {
    GFX1993_ZONE_N("rasterize.flush.sort");
    Batch &batch = q.batches[task];
    if (batch.draw->kind == Draw::Triangles) {
      clipTriangles(batch, clipper);
      sortTriangles(batch, grid);
    } else if (batch.draw->kind == Draw::Lines) {
      sortLines(batch, grid); // They are clipped already.
    }
  });

  for (size_t i = 0; i < q.batchCount; ++i) {
    const Batch &b = q.batches[i];
    if (b.draw->kind == Draw::Triangles) {
      debugInfo.triangles.drawn += b.drawn;
      debugInfo.triangles.backfaceCulled += b.culled;
    } else if (b.draw->kind == Draw::Lines) {
      debugInfo.lines.drawn += b.drawn;
    }
  }
}

void TiledRasterizer::drawTiles() const {
  std::vector<Counts> perWorkerCounts(threadPool.getThreadCount());
  threadPool.parallelTasks(
      TileGrid(queue->size).count(), [&](size_t worker, size_t tile) {
        GFX1993_ZONE_N("rasterize.flush.tile");
        // Added up at the end of a tile, or the workers would fight over the
        // cache line.
        Counts counts;
        drawTile(tile, counts);
        perWorkerCounts[worker].triangles.add(counts.triangles);
        perWorkerCounts[worker].lines.add(counts.lines);
        perWorkerCounts[worker].screenQuad.add(counts.screenQuad);
      });
  for (const Counts &c : perWorkerCounts) {
    c.triangles.addTo(debugInfo.triangles);
    c.lines.addTo(debugInfo.lines);
    c.screenQuad.addTo(debugInfo.screenFillingQuad);
  }
}

void TiledRasterizer::drawTile(size_t tile, Counts &counts) const {
  const ivec2 tileFirst = TileGrid(queue->size).first(tile),
              tileLast = tileFirst + kTileSize - 1;
  TriangleFiller filler;
  for (size_t n = 0; n < queue->batchCount; ++n) {
    const Batch &batch = queue->batches[n];
    const Draw &d = *batch.draw;
    const Viewport &viewport = *d.config.viewport;
    // The part of the viewport in this tile.
    const ivec2 first = glm::max(tileFirst, viewport.origin),
                last = glm::min(tileLast, viewport.origin + viewport.size - 1);
    if (first.x > last.x || first.y > last.y) {
      continue;
    }
    const auto drawPixel = [&](const ShadingGeometry &sgeo) {
      return drawFragment(d.config, sgeo);
    };
    switch (d.kind) {
    case Draw::Triangles:
      for (uint32_t i = batch.starts[tile]; i < batch.starts[tile + 1]; ++i) {
        drawTrianglePart(batch, batch.triangles[batch.items[i]], first, last,
                         filler);
      }
      break;
    case Draw::Lines:
      for (uint32_t i = batch.starts[tile]; i < batch.starts[tile + 1]; ++i) {
        drawLinePart(d.config, d.lines[batch.items[i]], first, last, drawPixel,
                     counts.lines);
      }
      break;
    case Draw::ScreenQuad:
      for (int y = first.y; y <= last.y; ++y) {
        for (int x = first.x; x <= last.x; ++x) {
          counts.screenQuad.add(drawPixel(screenQuadGeometry(
              viewport, ivec2(x, y) - viewport.origin, d.depth)));
        }
      }
      break;
    case Draw::Pixels:
      d.pixels(first, last);
      break;
    }
  }
  counts.triangles = filler.counts;
}

} // namespace gfx1993
