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

// Finds which part of the half-space of line a-b point c is in (positive or
// negative)
inline int pointInHalfspace(const glm::ivec2 &a, const glm::ivec2 &b,
                            const glm::ivec2 &c) {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// A triangle in window coordinates.
struct TriangleSetup {
  glm::vec3 posA, posB, posC; // z is the depth
  glm::ivec2 a, b, c;         // the pixels the corners are in
  glm::ivec2 min, max;        // bounds, both included
  // Inside a triangle, all three edge functions share the sign of its signed
  // area: <= 0 for one screen-space winding, >= 0 for the other. Back faces
  // are culled earlier if requested, so either winding is accepted here: this
  // is -1 or 1. 0: the triangle has no area and covers no pixels (its
  // barycentric weights would divide by zero).
  int orientation;

  TriangleSetup(const glm::vec3 &windowA, const glm::vec3 &windowB,
                const glm::vec3 &windowC)
      : posA(windowA), posB(windowB), posC(windowC), a(windowA), b(windowB),
        c(windowC), min(glm::min(a, glm::min(b, c))),
        max(glm::max(a, glm::max(b, c))) {
    const int area = pointInHalfspace(a, b, c);
    orientation = area < 0 ? -1 : area > 0 ? 1 : 0;
  }

  // Limits the bounds to a rectangle, corners included.
  void clip(const glm::ivec2 &first, const glm::ivec2 &last) {
    min = glm::max(min, first);
    max = glm::min(max, last);
  }

  // Whether the bounds, once clipped, are fully outside one of the edges.
  bool missesBounds() const {
    const auto outside = [&](const glm::ivec2 &p, const glm::ivec2 &q) {
      // Linear in x and y: the largest value is at a corner.
      return orientation * pointInHalfspace(p, q, min) < 0 &&
             orientation * pointInHalfspace(p, q, max) < 0 &&
             orientation * pointInHalfspace(p, q, {min.x, max.y}) < 0 &&
             orientation * pointInHalfspace(p, q, {max.x, min.y}) < 0;
    };
    return outside(b, c) || outside(c, a) || outside(a, b);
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
  const glm::ivec2 &a = s.a, &b = s.b, &c = s.c;
  // The edge functions at the start of the row; each changes by a constant
  // from one pixel to the next.
  const glm::ivec2 start(s.min.x, y);
  int w0 = pointInHalfspace(b, c, start);
  int w1 = pointInHalfspace(c, a, start);
  int w2 = pointInHalfspace(a, b, start);

  bool entered = false;
  for (int x = s.min.x; x <= s.max.x;
       ++x, w0 += b.y - c.y, w1 += c.y - a.y, w2 += a.y - b.y) {
    if (s.orientation * w0 < 0 || s.orientation * w1 < 0 ||
        s.orientation * w2 < 0) {
      // A triangle is convex: once a row has left it, it won't return.
      if (entered) {
        break;
      }
      continue;
    }
    entered = true;

    // determine barycentric coords
    const float w = (float)(w0 + w1 + w2);
    const glm::vec3 lambda((float)w0 / w, (float)w1 / w, (float)w2 / w);

    // calculate depth here
    const float z =
        lambda.x * s.posA.z + lambda.y * s.posB.z + lambda.z * s.posC.z;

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
