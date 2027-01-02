#ifndef GFX1993_TRIANGLEFILL_H
#define GFX1993_TRIANGLEFILL_H

// The pixel loops, apart from the Rasterizer, so that every rasterizer covers
// and shades the same pixels.

#include "Pipeline.h"
#include "RenderConfig.h"
#include "Viewport.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include <glm/glm.hpp>

namespace gfx1993 {

// Divides the clip position by w in place. This sets clipPosition.w to 1, so
// 1/w is kept for perspective-correct interpolation.
inline void perspectiveDivide(VertexOut &v) {
  v.invW = 1.f / v.clipPosition.w;
  v.clipPosition /= v.clipPosition.w;
}

// Converts the screen-space parameter t of a point on the line a-b to the
// parameter used to interpolate the vertex attributes.
inline float attributeParameter(const RenderConfig &renderConfig,
                                const LinePrimitive &line, float t) {
  if (!renderConfig.perspectiveCorrect) {
    return t;
  }
  return t * line.b.invW / glm::mix(line.a.invW, line.b.invW, t);
}

// The pixel that holds a window position inside the viewport. Clipping keeps
// points that lie exactly on the right or bottom edge (NDC x = 1 or y = -1),
// which map to one pixel past the last; those belong to the last pixel.
inline glm::ivec2 windowPixel(const Viewport &viewport,
                              const glm::vec3 &window) {
  return glm::clamp(glm::ivec2(window), viewport.origin,
                    viewport.origin + viewport.size - 1);
}

// Triangle corners are rounded to 1 / kSubpixels of a pixel. From there on, all
// decisions about coverage are exact: they are made with integers.
constexpr int kSubpixelBits = 8;
constexpr int kSubpixels = 1 << kSubpixelBits;

// One edge of a triangle, as a function of the pixel that is zero on the edge
// and positive on the inside. It is evaluated at the pixel's center.
struct TriangleEdge {
  int64_t stepX = 0, stepY = 0; // from one pixel to the next
  int64_t origin = 0;           // at pixel (0, 0)
  // The least value that is inside. A center exactly on an edge that two
  // triangles share is inside of just one of them: the one that has the edge on
  // its left or, if it is horizontal, at its top.
  int64_t least = 0;

  TriangleEdge() = default;

  // Between two corners in subpixels. orientation: see TriangleSetup.
  TriangleEdge(const glm::ivec2 &p, const glm::ivec2 &q, int orientation) {
    const int64_t dx = orientation * (int64_t(q.x) - p.x),
                  dy = orientation * (int64_t(q.y) - p.y);
    constexpr int center = kSubpixels / 2;
    stepX = -dy * kSubpixels;
    stepY = dx * kSubpixels;
    origin = dx * (center - int64_t(p.y)) - dy * (center - int64_t(p.x));
    least = stepX > 0 || (stepX == 0 && stepY > 0) ? 0 : 1;
  }

  int64_t at(const glm::ivec2 &pixel) const {
    return origin + stepX * pixel.x + stepY * pixel.y;
  }
};

// A triangle in window coordinates.
struct TriangleSetup {
  glm::vec3 depth;      // of the corners
  TriangleEdge edge[3]; // edge i is opposite of corner i
  // The pixels whose centers are within the bounds, both included. There may
  // be none: see empty().
  glm::ivec2 min, max;
  // Twice the area, in square subpixels. It is the sum of the edge functions,
  // wherever they are evaluated.
  int64_t area;
  // Which way round the corners are on the screen: -1 or 1. Back faces are
  // culled earlier if requested, so either is accepted here. 0: the triangle
  // has no area and covers no pixels (its barycentric weights would divide by
  // zero).
  int orientation;

  TriangleSetup(const glm::vec3 &windowA, const glm::vec3 &windowB,
                const glm::vec3 &windowC)
      : depth(windowA.z, windowB.z, windowC.z) {
    const glm::ivec2 a = subpixels(windowA), b = subpixels(windowB),
                     c = subpixels(windowC);
    const int64_t signedArea = (int64_t(b.x) - a.x) * (int64_t(c.y) - a.y) -
                               (int64_t(b.y) - a.y) * (int64_t(c.x) - a.x);
    orientation = signedArea < 0 ? -1 : signedArea > 0 ? 1 : 0;
    area = orientation * signedArea;
    edge[0] = TriangleEdge(b, c, orientation);
    edge[1] = TriangleEdge(c, a, orientation);
    edge[2] = TriangleEdge(a, b, orientation);
    // The first center at or after the least corner, and the last one at or
    // before the greatest. Shifting rounds down, also below zero.
    constexpr int center = kSubpixels / 2;
    min = (glm::min(a, glm::min(b, c)) + (kSubpixels - 1 - center)) >>
          kSubpixelBits;
    max = (glm::max(a, glm::max(b, c)) - center) >> kSubpixelBits;
  }

  // Limits the bounds to a rectangle, corners included.
  void clip(const glm::ivec2 &first, const glm::ivec2 &last) {
    min = glm::max(min, first);
    max = glm::min(max, last);
  }

  // Whether it covers no pixels for certain: it has no area, or slips through
  // between the centers.
  bool empty() const {
    return orientation == 0 || min.x > max.x || min.y > max.y;
  }

  // Whether the bounds, once clipped, are fully outside one of the edges.
  bool missesBounds() const {
    for (const TriangleEdge &e : edge) {
      // Linear in x and y: the largest value is at a corner.
      if (e.at({e.stepX > 0 ? max.x : min.x, e.stepY > 0 ? max.y : min.y}) <
          e.least) {
        return true;
      }
    }
    return false;
  }

private:
  static glm::ivec2 subpixels(const glm::vec3 &window) {
    return glm::ivec2(glm::round(glm::vec2(window) * float(kSubpixels)));
  }
};

// Shades one row of a triangle, from setup.min.x to setup.max.x.
// `primitive()` returns the TrianglePrimitive; it is first called when a pixel
// passes the depth test. `draw(ShadingGeometry)` says whether it drew it.
template <typename Primitive, typename Draw>
inline void
fillTriangleRow(const RenderConfig &renderConfig, const TriangleSetup &s, int y,
                Primitive &&primitive, Draw &&draw, uint32_t &fragmentsDrawn,
                uint32_t &fragmentsDiscarded) {
  const bool testDepth = renderConfig.depthbuffer && renderConfig.depthTest;
  const TriangleEdge &e0 = s.edge[0], &e1 = s.edge[1], &e2 = s.edge[2];
  // The edge functions at the start of the row; each changes by a constant
  // from one pixel to the next.
  const glm::ivec2 start(s.min.x, y);
  int64_t w0 = e0.at(start), w1 = e1.at(start), w2 = e2.at(start);
  const float area = static_cast<float>(s.area);

  bool entered = false;
  for (int x = s.min.x; x <= s.max.x;
       ++x, w0 += e0.stepX, w1 += e1.stepX, w2 += e2.stepX) {
    if (w0 < e0.least || w1 < e1.least || w2 < e2.least) {
      // A triangle is convex: once a row has left it, it won't return.
      if (entered) {
        break;
      }
      continue;
    }
    entered = true;

    // determine barycentric coords
    const glm::vec3 lambda((float)w0 / area, (float)w1 / area,
                           (float)w2 / area);

    // calculate depth here
    const float z =
        lambda.x * s.depth.x + lambda.y * s.depth.y + lambda.z * s.depth.z;

    // Test the depth before interpolating the attributes, which costs far
    // more than the test.
    const glm::ivec2 p(x, y);
    if (testDepth && !renderConfig.depthbuffer->isVisible(p, z)) {
      ++fragmentsDiscarded;
      continue;
    }

    const TrianglePrimitive &t = primitive();
    glm::vec3 weights = lambda;
    if (renderConfig.perspectiveCorrect) {
      weights *= glm::vec3(t.a.invW, t.b.invW, t.c.invW);
    }

    ShadingGeometry sgeo = t.rasterize(weights);
    sgeo.windowCoord = p;
    sgeo.depth = z;

    if (draw(sgeo)) {
      ++fragmentsDrawn;
    } else {
      ++fragmentsDiscarded;
    }
  }
}

// Calls `fn(pixel, depth, t)` for every pixel of a line that was clipped to the
// viewport (Bresenham); t is the parameter for LinePrimitive::rasterize().
// False if both ends are in the same pixel: such a line isn't drawn.
template <typename Fn>
inline bool walkLine(const RenderConfig &renderConfig,
                     const LinePrimitive &line, Fn &&fn) {
  const glm::vec3 posA =
      renderConfig.viewport->calculateWindowCoordinates(line.a.clipPosition);
  const glm::vec3 posB =
      renderConfig.viewport->calculateWindowCoordinates(line.b.clipPosition);

  glm::ivec2 a = windowPixel(*renderConfig.viewport, posA);
  const glm::ivec2 b = windowPixel(*renderConfig.viewport, posB);

  const int dx = std::abs(a.x - b.x), sx = a.x < b.x ? 1 : -1;
  const int dy = std::abs(a.y - b.y), sy = a.y < b.y ? 1 : -1;
  // Bresenham takes one step per pixel along the major axis.
  const int stepCount = std::max(dx, dy);
  if (stepCount == 0) {
    return false;
  }

  int err = (dx > dy ? dx : -dy) / 2;
  for (unsigned int positionCounter = 0;; ++positionCounter) {
    const float delta = static_cast<float>(positionCounter) / stepCount;
    fn(a, glm::mix(posA.z, posB.z, delta),
       attributeParameter(renderConfig, line, delta));

    // 'Core' Bresenham algorithm.
    if (a.x == b.x && a.y == b.y) {
      return true;
    }
    const int e2 = err;
    if (e2 > -dx) {
      err -= dy;
      a.x += sx;
    }
    if (e2 < dy) {
      err += dx;
      a.y += sy;
    }
  }
}

// What the screen-filling quad's shader gets for a pixel of the viewport.
inline ShadingGeometry screenQuadGeometry(const Viewport &viewport,
                                          const glm::ivec2 &pixel,
                                          float depth) {
  ShadingGeometry sgeo;
  sgeo.color = glm::vec4(1);
  sgeo.normal = glm::vec3(0);
  sgeo.windowCoord = pixel + viewport.origin;
  sgeo.depth = depth;

  const glm::vec2 pos = glm::vec2(pixel) / glm::vec2(viewport.size);
  sgeo.position = glm::vec3(pos, 0.0);
  sgeo.texcoord = pos;
  return sgeo;
}

} // namespace gfx1993

#endif // GFX1993_TRIANGLEFILL_H
