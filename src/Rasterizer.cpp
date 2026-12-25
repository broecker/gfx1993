#include "Rasterizer.h"

#include "Depthbuffer.h"
#include "Framebuffer.h"
#include "Profiler.h"
#include "Shader.h"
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

namespace {

// Divides the clip position by w in place. This sets clipPosition.w to 1, so
// 1/w is kept for perspective-correct interpolation.
static inline void perspectiveDivide(VertexOut &v) {
  v.invW = 1.f / v.clipPosition.w;
  v.clipPosition /= v.clipPosition.w;
}

// Converts the screen-space parameter t of a point on the line a-b to the
// parameter used to interpolate the vertex attributes.
static inline float attributeParameter(const RenderConfig &renderConfig,
                                       const LinePrimitive &line, float t) {
  if (!renderConfig.perspectiveCorrect) {
    return t;
  }
  return t * line.b.invW / glm::mix(line.a.invW, line.b.invW, t);
}

// The pixel that holds a window position inside the viewport. Clipping keeps
// points that lie exactly on the right or bottom edge (NDC x = 1 or y = -1),
// which map to one pixel past the last; those belong to the last pixel.
static inline ivec2 windowPixel(const Viewport &viewport, const vec3 &window) {
  return glm::clamp(ivec2(window), viewport.origin,
                    viewport.origin + viewport.size - 1);
}

} // namespace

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

  // Rasterization
#if GFX1993_PARALLEL_LINES
  {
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

        const vec3 posA_win = renderConfig.viewport->calculateWindowCoordinates(
            line.a.clipPosition);
        const vec3 posB_win = renderConfig.viewport->calculateWindowCoordinates(
            line.b.clipPosition);

        ivec2 a = windowPixel(*renderConfig.viewport, posA_win);
        ivec2 b = windowPixel(*renderConfig.viewport, posB_win);

        unsigned int positionCounter = 0;
        int dx = abs(a.x - b.x), sx = a.x < b.x ? 1 : -1;
        int dy = abs(a.y - b.y), sy = a.y < b.y ? 1 : -1;

        const int stepCount = std::max(dx, dy);
        if (stepCount == 0) {
          // Invalid line;
          continue;
        }

        int err = (dx > dy ? dx : -dy) / 2, e2;

        for (;;) {
          float delta = static_cast<float>(positionCounter) / stepCount;
          float depth = glm::mix(posA_win.z, posB_win.z, delta);

          ShadingGeometry sgeo =
              line.rasterize(attributeParameter(renderConfig, line, delta));
          sgeo.windowCoord = a;
          sgeo.depth = depth;

          pending.push_back(
              {a, depth, renderConfig.fragmentShader->shadeSingle(sgeo)});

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
  for (size_t i = 0; i < trianglesToDraw.size(); ++i) {
    debugInfo.triangles.drawn++;
    drawTriangle(renderConfig, clipped[trianglesToDraw[i]]);
  }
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
      ShadingGeometry sgeo;
      sgeo.color = vec4(1);
      sgeo.normal = vec3(0);
      sgeo.windowCoord = glm::ivec2(x, y) + renderConfig.viewport->origin;
      sgeo.depth = depth;

      vec2 pos = vec2(x, y) / vec2(renderConfig.viewport->size.x,
                                   renderConfig.viewport->size.y);
      sgeo.position = vec3(pos, 0.0);
      sgeo.texcoord = pos;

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

// Bresenham line drawing
void Rasterizer::drawLine(const RenderConfig &renderConfig,
                          const LinePrimitive &line) const {
  assert(renderConfig.fragmentShader);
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

// Finds which part of the half-space of line a-b point c is in (positive or
// negative)
static inline int pointInHalfspace(const glm::ivec2 &a, const glm::ivec2 &b,
                                   const glm::ivec2 &c) {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// Parameter-based rasterization of triangles. It calculates the screen-space
// bounding box of the triangle, then checks every contained pixel whether it's
// in the triangle or not. If the fragment is inside, it proceeds to the depth
// test and shading stage.
void Rasterizer::drawTriangle(const RenderConfig &renderConfig,
                              const TrianglePrimitive &t) const {
  assert(renderConfig.fragmentShader);
  GFX1993_ZONE_N("rasterize.tris.shade");

  using namespace glm;

  const vec3 posA_win =
      renderConfig.viewport->calculateWindowCoordinates(t.a.clipPosition);
  const vec3 posB_win =
      renderConfig.viewport->calculateWindowCoordinates(t.b.clipPosition);
  const vec3 posC_win =
      renderConfig.viewport->calculateWindowCoordinates(t.c.clipPosition);

  // three window/screen coordinates
  ivec2 a = ivec2(posA_win);
  ivec2 b = ivec2(posB_win);
  ivec2 c = ivec2(posC_win);

  // calculate bounds
  ivec2 min, max;
  min.x = glm::min(a.x, glm::min(b.x, c.x));
  min.y = glm::min(a.y, glm::min(b.y, c.y));
  max.x = glm::max(a.x, glm::max(b.x, c.x));
  max.y = glm::max(a.y, glm::max(b.y, c.y));

  // clip against screen coords
  min = glm::max(renderConfig.viewport->origin, min);
  max = glm::min(
      renderConfig.viewport->origin + renderConfig.viewport->size - 1, max);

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

  // Inside a triangle, all three edge functions share the sign of its signed
  // area: <= 0 for one screen-space winding, >= 0 for the other. Back faces
  // were already culled in drawTriangles() if requested, so accept either
  // winding here. Zero-area triangles cover no pixels (and their barycentric
  // weights below would divide by zero).
  const int area = pointInHalfspace(a, b, c);
  if (area == 0) {
    return;
  }
  const int orientation = area < 0 ? -1 : 1;

  // Rasterize -- loop over the screen-space bounding box.
  {
    GFX1993_ZONE_N("rasterize.tris.shade.fill");

    const bool testDepth = renderConfig.depthbuffer && renderConfig.depthTest;

    auto shadeTriangleRow = [&](int y, uint32_t &fragmentsDrawn,
                                uint32_t &fragmentsDiscarded) {
      // The edge functions at the start of the row; each changes by a constant
      // from one pixel to the next.
      const ivec2 start(min.x, y);
      int w0 = pointInHalfspace(b, c, start);
      int w1 = pointInHalfspace(c, a, start);
      int w2 = pointInHalfspace(a, b, start);

      bool entered = false;
      for (int x = min.x; x <= max.x;
           ++x, w0 += b.y - c.y, w1 += c.y - a.y, w2 += a.y - b.y) {
        if (orientation * w0 < 0 || orientation * w1 < 0 ||
            orientation * w2 < 0) {
          // A triangle is convex: once a row has left it, it won't return.
          if (entered) {
            break;
          }
          continue;
        }
        entered = true;

        // determine barycentric coords
        const float w = (float)(w0 + w1 + w2);
        const vec3 lambda((float)w0 / w, (float)w1 / w, (float)w2 / w);

        // calculate depth here
        const float z = lambda.x * posA_win.z + lambda.y * posB_win.z +
                        lambda.z * posC_win.z;

        // Test the depth before interpolating the attributes, which costs far
        // more than the test.
        const ivec2 p(x, y);
        if (testDepth && !renderConfig.depthbuffer->isVisible(p, z)) {
          ++fragmentsDiscarded;
          continue;
        }

        vec3 weights = lambda;
        if (renderConfig.perspectiveCorrect) {
          weights *= vec3(t.a.invW, t.b.invW, t.c.invW);
        }

        ShadingGeometry sgeo = t.rasterize(weights);
        sgeo.windowCoord = p;
        sgeo.depth = z;

        if (drawFragment(renderConfig, sgeo)) {
          ++fragmentsDrawn;
        } else {
          ++fragmentsDiscarded;
        }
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
      std::vector<std::pair<uint32_t, uint32_t>> perWorkerCounts(
          threadPool.getThreadCount(), std::make_pair(0u, 0u));

      threadPool.parallelFor(static_cast<size_t>(rowCount),
                             [&](size_t worker, size_t begin, size_t end) {
                               GFX1993_ZONE_N(
                                   "rasterize.tris.shade.fill.worker");
                               auto &counts = perWorkerCounts[worker];
                               for (size_t i = begin; i < end; ++i) {
                                 shadeTriangleRow(min.y + static_cast<int>(i),
                                                  counts.first, counts.second);
                               }
                             });

      for (const auto &counts : perWorkerCounts) {
        debugInfo.triangles.fragmentsDrawn += counts.first;
        debugInfo.triangles.fragmentsDiscarded += counts.second;
      }
      return;
    }
#endif
    uint32_t fragmentsDrawn = 0, fragmentsDiscarded = 0;
    for (int y = min.y; y <= max.y; ++y) {
      shadeTriangleRow(y, fragmentsDrawn, fragmentsDiscarded);
    }
    debugInfo.triangles.fragmentsDrawn += fragmentsDrawn;
    debugInfo.triangles.fragmentsDiscarded += fragmentsDiscarded;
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

bool Rasterizer::drawFragment(const RenderConfig &renderConfig,
                              const ShadingGeometry &geometry) const {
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
