#include "Rasterizer.h"

#include "Depthbuffer.h"
#include "Framebuffer.h"
#include "Profiler.h"
#include "Shader.h"
#include "TriangleFill.h"
#include "Viewport.h"
#include "config.h"

#include <algorithm>
#include <glm/ext.hpp>
#include <glm/gtx/io.hpp>
#include <glm/gtx/transform.hpp>
#include <iostream>
#include <list>
#include <utility>
#include <vector>

using glm::ivec2;
using glm::vec2;
using glm::vec3;
using glm::vec4;

namespace gfx1993 {

#define SAVE_COUNTER(rasterFunction, debugCounter)                             \
  if (rasterFunction) {                                                        \
    debugCounter.fragmentsDrawn++;                                             \
  } else {                                                                     \
    debugCounter.fragmentsDiscarded++;                                         \
  }

void Rasterizer::drawPoints(const RenderConfig &renderConfig,
                            const VertexList &vertices,
                            const IndexList &indices) const {
  if (!renderConfig.isValid()) {
    std::cerr << "Invalid render configuration!\n";
  }
  GFX1993_ZONE_N("rasterize.points");
  debugInfo.points.processed += indices.size();

  // Vertex transform.
  VertexOutList transformedVertices;
  {
    GFX1993_ZONE_N("rasterize.points.transform");
    transformedVertices =
        transformVertices(vertices, renderConfig.vertexShader);
  }

  // Primitive assembly
  PointPrimitiveList points;
  {
    GFX1993_ZONE_N("rasterize.points.assembly");
    for (size_t i = 0; i < indices.size(); ++i) {
      points.push_back(PointPrimitive(transformedVertices[indices[i]]));
    }
  }

  // Clipping
  PointPrimitiveList clipped;
  {
    GFX1993_ZONE_N("rasterize.points.clip");
    clipped = clipper.clipPointsToNdc(points);

    // Perspective divide
    for (auto &p : clipped) {
      perspectiveDivide(p.p);
    }
  }

  // Rasterization
  {
    GFX1993_ZONE_N("rasterize.points.shade");
    for (const auto &p : clipped) {
      const vec3 pos_win =
          renderConfig.viewport->calculateWindowCoordinates(p.p.clipPosition);

      // If there is a depth buffer but the depth test fails -> discard fragment
      // (early)
      if (renderConfig.depthbuffer &&
          !renderConfig.depthbuffer->isVisible(pos_win, pos_win.z))
        continue;

      // Enable 'fat' points here.
      if (renderConfig.pointSize > 1) {
        int halfSize = (renderConfig.pointSize - 1) / 2;
        for (int x = -halfSize; x <= halfSize; ++x) {
          for (int y = -halfSize; y <= halfSize; ++y) {
            // calculate shading geometry
            ShadingGeometry sgeo = p.rasterize();
            sgeo.windowCoord = ivec2(pos_win) + ivec2(x, y);
            sgeo.depth = pos_win.z;

            if (!renderConfig.viewport->isInside(sgeo.windowCoord)) {
              continue;
            }

            // shade fragment and plot
            SAVE_COUNTER(drawFragment(renderConfig, sgeo), debugInfo.points);
          }
        }
      } else {
        ShadingGeometry sgeo = p.rasterize();
        sgeo.windowCoord = ivec2(pos_win);
        sgeo.depth = pos_win.z;
        // shade fragment and plot
        SAVE_COUNTER(drawFragment(renderConfig, sgeo), debugInfo.points);
      }
      debugInfo.points.drawn++;
    }
  }
}

VertexOutList Rasterizer::transformVertices(
    const VertexList &vertices,
    const std::shared_ptr<VertexShader> &vertexShader) const {
  assert(vertexShader);
  VertexOutList out(vertices.size());

  vertexShader->beginDraw();

#if GFX1993_PARALLEL_TRANSFORM
  if (vertices.size() >= GFX1993_PARALLEL_TRANSFORM_MIN_VERTICES) {
    threadPool.parallelFor(
        vertices.size(), [&](size_t /*worker*/, size_t begin, size_t end) {
          GFX1993_ZONE_N("rasterize.transform.worker");
          for (size_t i = begin; i < end; ++i) {
            out[i] = vertexShader->transformSingle(vertices[i]);
          }
        });
    return out;
  }
#endif
  std::transform(vertices.begin(), vertices.end(), out.begin(),
                 [&vertexShader](const auto &v) {
                   return vertexShader->transformSingle(v);
                 });
  return out;
}

static inline bool insideClipSpace(const VertexOut &v) {
  return v.clipPosition.x >= -1 && v.clipPosition.x <= 1 &&
         v.clipPosition.y >= -1 && v.clipPosition.y <= 1 &&
         v.clipPosition.z >= -1 && v.clipPosition.z <= 1;
}

LinePrimitiveList Rasterizer::assembleLines(const RenderConfig &renderConfig,
                                            const VertexList &vertices,
                                            const IndexList &indices) const {
  // Vertex transformation
  VertexOutList transformedVertices;
  transformedVertices.reserve(vertices.size());
  {
    GFX1993_ZONE_N("rasterize.lines.transform");
    transformedVertices =
        transformVertices(vertices, renderConfig.vertexShader);
  }

  // Primitive assembly
  LinePrimitiveList lines;
  lines.reserve(indices.size() / 2);
  {
    GFX1993_ZONE_N("rasterize.lines.assembly");
    for (size_t i = 0; i < indices.size(); i += 2) {
      const VertexOut &a = transformedVertices[indices[i + 0]];
      const VertexOut &b = transformedVertices[indices[i + 1]];
      lines.push_back(LinePrimitive(a, b));
    }
  }

  // Clipping
  LinePrimitiveList clipped;
  {
    GFX1993_ZONE_N("rasterize.lines.clip");
    clipped = clipper.clipLines(lines);

    // Perspective divide
    for (auto &line : clipped) {
      perspectiveDivide(line.a);
      perspectiveDivide(line.b);
    }
  }
  return clipped;
}

void Rasterizer::drawLines(const RenderConfig &renderConfig,
                           const VertexList &vertices,
                           const IndexList &indices) const {
  if (!renderConfig.isValid()) {
    std::cerr << "Invalid render configuration!\n";
    return;
  }

  if (indices.size() % 2 == 1) {
    std::cerr << "Invalid indices; expected an even number, got: "
              << indices.size() << std::endl;
    return;
  }

  GFX1993_ZONE_N("rasterize.lines");
  debugInfo.lines.processed++;

  const LinePrimitiveList clipped =
      assembleLines(renderConfig, vertices, indices);

  // Rasterization
#if GFX1993_PARALLEL_LINES
  // An IndexShader writes to the picture itself, so its lines can't be shaded
  // ahead.
  if (renderConfig.indexedFramebuffer) {
    for (const auto &line : clipped) {
      drawLine(renderConfig, line);
    }
  } else {
    GFX1993_ZONE_N("rasterize.lines.draw");

    // Unlike the row-partitioned triangle/quad fill, two different lines can
    // legitimately target the same pixel (e.g. shared wireframe/grid
    // endpoints), so splitting the line list across workers and calling
    // drawFragment() directly from each would race on the shared
    // framebuffer/depthbuffer. Instead, workers only compute shading here
    // (a pure function of each line's own geometry); the depth test and
    // buffer writes happen serially afterwards, in original line order, so
    // output is identical to the fully serial path.
    struct PendingFragment {
      ivec2 windowCoord;
      float depth;
      Fragment frag;
    };

    std::vector<std::vector<PendingFragment>> perWorkerFragments(
        threadPool.getThreadCount());
    std::vector<uint32_t> perWorkerLinesDrawn(threadPool.getThreadCount(), 0);

    threadPool.parallelFor(clipped.size(), [&](size_t worker, size_t begin,
                                               size_t end) {
      GFX1993_ZONE_N("rasterize.lines.shade.worker");
      auto &pending = perWorkerFragments[worker];
      uint32_t &linesDrawn = perWorkerLinesDrawn[worker];

      for (size_t i = begin; i < end; ++i) {
        const LinePrimitive &line = clipped[i];

        if (!walkLine(renderConfig, line,
                      [&](const ivec2 &p, float depth, float t) {
                        ShadingGeometry sgeo = line.rasterize(t);
                        sgeo.windowCoord = p;
                        sgeo.depth = depth;
                        pending.push_back(
                            {p, depth,
                             renderConfig.fragmentShader->shadeSingle(sgeo)});
                      })) {
          continue;
        }
        ++linesDrawn;
      }
    });

    for (uint32_t linesDrawn : perWorkerLinesDrawn) {
      debugInfo.lines.drawn += linesDrawn;
    }

    // Commit every worker's shaded fragments serially, in original line
    // order (perWorkerFragments[0] holds the earliest lines, etc., since
    // ThreadPool::parallelFor splits into contiguous, increasing ranges).
    for (const auto &pending : perWorkerFragments) {
      for (const auto &pf : pending) {
        SAVE_COUNTER(commitShadedFragment(renderConfig, pf.windowCoord,
                                          pf.depth, pf.frag),
                     debugInfo.lines);
      }
    }
  }
#else
  for (const auto &line : clipped) {
    drawLine(renderConfig, line);
  }
#endif
}

void Rasterizer::drawLineStrip(const RenderConfig &renderConfig,
                               const VertexList &vertices,
                               const IndexList &indices) const {
  // We can reuse the existing code by expanding the current indices. We expand
  // the indices by doubling the internal vertices; i.e. [0,2,4,6] ->
  // [0,2,2,4,4,6]
  IndexList expandedIndices;

  for (size_t i = 0; i < indices.size() - 1; ++i) {
    expandedIndices.push_back(indices[i + 0]);
    expandedIndices.push_back(indices[i + 1]);
  }

  drawLines(renderConfig, vertices, expandedIndices);
}

void Rasterizer::drawTriangles(const RenderConfig &renderConfig,
                               const VertexList &vertices,
                               const IndexList &indices) const {
  if (!renderConfig.isValid()) {
    std::cerr << "Invalid render configuration!\n";
    return;
  }
  GFX1993_ZONE_N("rasterize.tris");
  debugInfo.triangles.processed++;

  // transform vertices
  VertexOutList transformedVertices;
  {
    GFX1993_ZONE_N("rasterize.tris.transform");
    transformedVertices =
        transformVertices(vertices, renderConfig.vertexShader);
  }

  // Primitive assembly and clipping. This happens on the calling thread: it is
  // cheap for the triangles that are not cut, and most draws are too small to
  // be worth waking the pool.
  // https://www.gamasutra.com/view/news/168577/Indepth_Software_rasterizer_and_triangle_clipping.php
  // https://fgiesen.wordpress.com/2011/07/05/a-trip-through-the-graphics-pipeline-2011-part-5/
  TrianglePrimitiveList clipped;
  clipped.reserve(indices.size() / 3);
  IndexList trianglesToDraw;
  {
    GFX1993_ZONE_N("rasterize.tris.clip");
    for (size_t i = 0; i < indices.size(); i += 3) {
      clipper.clipTriangleToNdc(transformedVertices[indices[i + 0]],
                                transformedVertices[indices[i + 1]],
                                transformedVertices[indices[i + 2]], clipped);
    }

    // Perspective divide
    for (size_t i = 0; i < clipped.size(); ++i) {
      auto &triangle = clipped[i];
      perspectiveDivide(triangle.a);
      perspectiveDivide(triangle.b);
      perspectiveDivide(triangle.c);

      if (renderConfig.cullBackFaces) {
        GFX1993_ZONE_N("rasterize.tris.clip.cullface");
        vec3 clipNormal = glm::normalize(glm::cross(
            vec3(triangle.b.clipPosition) - vec3(triangle.a.clipPosition),
            vec3(triangle.c.clipPosition) - vec3(triangle.a.clipPosition)));
        if (clipNormal.z <= 0) {
          debugInfo.triangles.backfaceCulled++;
        } else {
          trianglesToDraw.push_back(i);
        }
      } else {
        trianglesToDraw.push_back(i);
      }
    }
  }

  // Rasterization.
  TriangleFiller filler;
  for (size_t i = 0; i < trianglesToDraw.size(); ++i) {
    debugInfo.triangles.drawn++;
    drawTriangle(renderConfig, clipped[trianglesToDraw[i]], filler);
  }
  filler.counts.addTo(debugInfo.triangles);
}

void Rasterizer::drawScreenFillingQuad(const RenderConfig &renderConfig,
                                       float depth) {
  if (!renderConfig.isValid()) {
    std::cerr << "Invalid render configuration!\n";
    return;
  }

  GFX1993_ZONE_N("rasterize.screenQuad");
  debugInfo.screenFillingQuad.processed++;
  debugInfo.screenFillingQuad.drawn++;

  auto shadeScreenQuadRow = [&](int y, uint32_t &fragmentsDrawn,
                                uint32_t &fragmentsDiscarded) {
    for (int x = 0; x < renderConfig.viewport->size.x; ++x) {
      const ShadingGeometry sgeo =
          screenQuadGeometry(*renderConfig.viewport, ivec2(x, y), depth);
      if (drawFragment(renderConfig, sgeo)) {
        ++fragmentsDrawn;
      } else {
        ++fragmentsDiscarded;
      }
    }
  };

#if GFX1993_PARALLEL_SHADE_SCREENQUAD
  // Each worker accumulates its own counts -- merged into debugInfo once
  // every worker has finished, instead of an atomic increment per fragment.
  std::vector<std::pair<uint32_t, uint32_t>> perWorkerCounts(
      threadPool.getThreadCount(), std::make_pair(0u, 0u));

  threadPool.parallelFor(renderConfig.viewport->size.y,
                         [&](size_t worker, size_t begin, size_t end) {
                           GFX1993_ZONE_N("rasterize.screenQuad.worker");
                           auto &counts = perWorkerCounts[worker];
                           for (size_t y = begin; y < end; ++y) {
                             shadeScreenQuadRow(static_cast<int>(y),
                                                counts.first, counts.second);
                           }
                         });

  for (const auto &counts : perWorkerCounts) {
    debugInfo.screenFillingQuad.fragmentsDrawn += counts.first;
    debugInfo.screenFillingQuad.fragmentsDiscarded += counts.second;
  }
#else
  uint32_t fragmentsDrawn = 0, fragmentsDiscarded = 0;
  for (int y = 0; y < renderConfig.viewport->size.y; ++y) {
    shadeScreenQuadRow(y, fragmentsDrawn, fragmentsDiscarded);
  }
  debugInfo.screenFillingQuad.fragmentsDrawn += fragmentsDrawn;
  debugInfo.screenFillingQuad.fragmentsDiscarded += fragmentsDiscarded;
#endif
}

void Rasterizer::clearBuffers(const RenderConfig &renderConfig,
                              const glm::vec4 &clearColor) const {
  RenderConfig config = renderConfig;
  config.clearBuffers(clearColor);
}

void Rasterizer::clearBuffers(const RenderConfig &renderConfig,
                              uint8_t clearIndex) const {
  RenderConfig config = renderConfig;
  config.clearBuffers(clearIndex);
}

void Rasterizer::drawPixels(const RenderConfig &renderConfig,
                            const PixelFunction &fn) const {
  const Viewport &viewport = *renderConfig.viewport;
  fn(viewport.origin, viewport.origin + viewport.size - 1);
}

// Bresenham line drawing
void Rasterizer::drawLine(const RenderConfig &renderConfig,
                          const LinePrimitive &line) const {
  GFX1993_ZONE_N("rasterize.lines.draw");

  using namespace glm;

  const vec3 posA_win =
      renderConfig.viewport->calculateWindowCoordinates(line.a.clipPosition);
  const vec3 posB_win =
      renderConfig.viewport->calculateWindowCoordinates(line.b.clipPosition);

  ivec2 a = windowPixel(*renderConfig.viewport, posA_win);
  ivec2 b = windowPixel(*renderConfig.viewport, posB_win);

  unsigned int positionCounter = 0;

  const int dx = abs(a.x - b.x), sx = a.x < b.x ? 1 : -1;
  const int dy = abs(a.y - b.y), sy = a.y < b.y ? 1 : -1;
  // Bresenham takes one step per pixel along the major axis.
  const int stepCount = std::max(dx, dy);
  if (stepCount == 0) {
    // Invalid line.
    return;
  }

  int err = (dx > dy ? dx : -dy) / 2, e2;

  for (;;) {
    // interpolation for depth and texturing/color
    float delta = static_cast<float>(positionCounter) / stepCount;
    float depth = mix(posA_win.z, posB_win.z, delta);

    ShadingGeometry sgeo =
        line.rasterize(attributeParameter(renderConfig, line, delta));
    sgeo.windowCoord = a;
    sgeo.depth = depth;

    {
      GFX1993_ZONE_N("rasterize.lines.shade");
      SAVE_COUNTER(drawFragment(renderConfig, sgeo), debugInfo.lines);
    }

    // 'Core' Bresenham algorithm.
    if (a.x == b.x && a.y == b.y)
      break;
    e2 = err;
    if (e2 > -dx) {
      err -= dy;
      a.x += sx;
    }
    if (e2 < dy) {
      err += dx;
      a.y += sy;
    }

    ++positionCounter;
  }
  debugInfo.lines.drawn++;
}

// Parameter-based rasterization of triangles. It calculates the screen-space
// bounding box of the triangle, then checks every contained pixel whether its
// center is in the triangle or not. If the fragment is inside, it proceeds to
// the depth test and shading stage.
void Rasterizer::drawTriangle(const RenderConfig &renderConfig,
                              const TrianglePrimitive &t,
                              TriangleFiller &filler) const {
  GFX1993_ZONE_N("rasterize.tris.shade");

  TriangleSetup setup(
      renderConfig.viewport->calculateWindowCoordinates(t.a.clipPosition),
      renderConfig.viewport->calculateWindowCoordinates(t.b.clipPosition),
      renderConfig.viewport->calculateWindowCoordinates(t.c.clipPosition));
  setup.clip(renderConfig.viewport->origin,
             renderConfig.viewport->origin + renderConfig.viewport->size - 1);
  if (setup.empty()) {
    return;
  }
  const ivec2 min = setup.min, max = setup.max;

  if (renderConfig.drawTriangleBounds && renderConfig.framebuffer) {
    GFX1993_ZONE_N("rasterize.tris.shade.bbox");
    // draw bounding box
    vec4 bboxColour(1, 0, 0, 1);
    for (int x = min.x; x <= max.x; ++x) {
      ivec2 p(x, min.y);
      renderConfig.framebuffer->plot(p, bboxColour);
      p = ivec2(x, max.y);
      renderConfig.framebuffer->plot(p, bboxColour);
    }

    for (int y = min.y; y <= max.y; ++y) {
      ivec2 p(min.x, y);
      renderConfig.framebuffer->plot(p, bboxColour);
      p = ivec2(max.x, y);
      renderConfig.framebuffer->plot(p, bboxColour);
    }
  }

  // Rasterize -- loop over the screen-space bounding box.
  {
    GFX1993_ZONE_N("rasterize.tris.shade.fill");

    const auto fillRows = [&](TriangleFiller &with, int first, int last) {
      for (int y = first; y <= last; ++y) {
        with.fillRow(renderConfig, setup, y,
                     [&t]() -> const TrianglePrimitive & { return t; });
      }
    };

    const int rowCount = max.y - min.y + 1;

#if GFX1993_PARALLEL_SHADE_TRIANGLE
    // Only large triangles are worth spreading across the pool; see config.h.
    // TODO(mbroecker): Maybe also consider whether one dimension of the
    // bounding box is much larger than the other.
    const long long boxPixels = static_cast<long long>(rowCount) *
                                static_cast<long long>(max.x - min.x + 1);
    if (rowCount > 1 && threadPool.getThreadCount() > 1 &&
        boxPixels >= GFX1993_PARALLEL_SHADE_TRIANGLE_MIN_PIXELS) {
      // Each worker accumulates its own counts -- merged into debugInfo once
      // every worker has finished, instead of an atomic increment per fragment.
      std::vector<FragmentCounts> perWorkerCounts(threadPool.getThreadCount());

      threadPool.parallelFor(
          static_cast<size_t>(rowCount),
          [&](size_t worker, size_t begin, size_t end) {
            GFX1993_ZONE_N("rasterize.tris.shade.fill.worker");
            TriangleFiller ownFiller;
            fillRows(ownFiller, min.y + static_cast<int>(begin),
                     min.y + static_cast<int>(end) - 1);
            perWorkerCounts[worker] = ownFiller.counts;
          });

      for (const FragmentCounts &counts : perWorkerCounts) {
        counts.addTo(debugInfo.triangles);
      }
      return;
    }
#endif
    fillRows(filler, min.y, max.y);
  }
}

bool Rasterizer::drawDepthFragment(const RenderConfig &renderConfig,
                                   const ShadingGeometry &geometry) const {
  if (!renderConfig.depthWrite) {
    return false;
  }
  if (renderConfig.depthTest) {
    return renderConfig.depthbuffer->conditionalPlot(
        geometry.windowCoord.x, geometry.windowCoord.y, geometry.depth);
  } else {
    renderConfig.depthbuffer->plot(geometry.windowCoord.x,
                                   geometry.windowCoord.y, geometry.depth);
    return true;
  }
}

bool Rasterizer::drawIndexFragment(const RenderConfig &renderConfig,
                                   const ShadingGeometry &geometry) const {
  if (renderConfig.depthbuffer && renderConfig.depthTest &&
      !renderConfig.depthbuffer->isVisible(geometry.windowCoord,
                                           geometry.depth)) {
    return false;
  }
  // A row of one pixel.
  static const ShadingGeometry noChange = [] {
    ShadingGeometry g{};
    g.position = g.normal = glm::vec3(0);
    g.color = glm::vec4(0);
    g.texcoord = glm::vec2(0);
    return g;
  }();
  const float parameter = 0.f;
  FragmentCounts counts;
  drawIndexSpan(renderConfig,
                {geometry, noChange, &parameter, &geometry.depth,
                 geometry.windowCoord, 1},
                counts);
  return counts.drawn == 1;
}

bool Rasterizer::drawFragment(const RenderConfig &renderConfig,
                              const ShadingGeometry &geometry) const {
  if (renderConfig.indexedFramebuffer) {
    return drawIndexFragment(renderConfig, geometry);
  }

  // No need for shading, write to depth buffer and that's it.
  if (!renderConfig.framebuffer) {
    return drawDepthFragment(renderConfig, geometry);
  }

  if (!renderConfig.depthbuffer || !renderConfig.depthTest ||
      (renderConfig.depthbuffer && renderConfig.depthbuffer->isVisible(
                                       geometry.windowCoord, geometry.depth))) {

    Fragment frag = renderConfig.fragmentShader->shadeSingle(geometry);

    // Fragment was discarded by the frag shader -- ignore and
    // keep rasterizing.
    if (frag.discard) {
      return false;
    } else {
      // Fragment is valid -- write depth now.
      if (renderConfig.depthbuffer && renderConfig.depthWrite)
        renderConfig.depthbuffer->plot(geometry.windowCoord, geometry.depth);
    }

    // If we have enabled alpha blending and have a transparent
    // fragment.
    if (renderConfig.alphaBlending && frag.color.a < 1) {
      glm::vec4 color =
          renderConfig.framebuffer->getPixel(geometry.windowCoord) *
              (1.f - frag.color.a) +
          frag.color * frag.color.a;
      renderConfig.framebuffer->plot(geometry.windowCoord, color);
    } else {
      renderConfig.framebuffer->plot(geometry.windowCoord, frag.color);
    }
    return true;
  } else {
    return false;
  }
}

bool Rasterizer::commitShadedFragment(const RenderConfig &renderConfig,
                                      const glm::ivec2 &windowCoord,
                                      float depth, const Fragment &frag) const {
  // No framebuffer -- write to depth buffer and that's it. Mirrors
  // drawDepthFragment(), which only needs windowCoord/depth from a
  // ShadingGeometry.
  if (!renderConfig.framebuffer) {
    if (!renderConfig.depthWrite) {
      return false;
    }
    if (renderConfig.depthTest) {
      return renderConfig.depthbuffer->conditionalPlot(windowCoord.x,
                                                       windowCoord.y, depth);
    } else {
      renderConfig.depthbuffer->plot(windowCoord.x, windowCoord.y, depth);
      return true;
    }
  }

  if (!renderConfig.depthbuffer || !renderConfig.depthTest ||
      (renderConfig.depthbuffer &&
       renderConfig.depthbuffer->isVisible(windowCoord, depth))) {

    // Fragment was discarded by the frag shader -- ignore and keep
    // rasterizing.
    if (frag.discard) {
      return false;
    } else {
      // Fragment is valid -- write depth now.
      if (renderConfig.depthbuffer && renderConfig.depthWrite)
        renderConfig.depthbuffer->plot(windowCoord, depth);
    }

    // If we have enabled alpha blending and have a transparent fragment.
    if (renderConfig.alphaBlending && frag.color.a < 1) {
      glm::vec4 color = renderConfig.framebuffer->getPixel(windowCoord) *
                            (1.f - frag.color.a) +
                        frag.color * frag.color.a;
      renderConfig.framebuffer->plot(windowCoord, color);
    } else {
      renderConfig.framebuffer->plot(windowCoord, frag.color);
    }
    return true;
  } else {
    return false;
  }
}

} // namespace gfx1993
