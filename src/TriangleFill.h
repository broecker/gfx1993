#ifndef GFX1993_TRIANGLEFILL_H
#define GFX1993_TRIANGLEFILL_H

// The pixel loops, apart from the Rasterizer, so that every rasterizer covers
// and shades the same pixels.

#include "Depthbuffer.h"
#include "Framebuffer.h"
#include "IndexedFramebuffer.h"
#include "Pipeline.h"
#include "RenderConfig.h"
#include "Shader.h"
#include "Viewport.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>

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
  double inverseStepX = 0;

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
    inverseStepX = 1. / static_cast<double>(std::abs(stepX));
  }

  int64_t at(const glm::ivec2 &pixel) const {
    return origin + stepX * pixel.x + stepY * pixel.y;
  }

  // How many steps of |stepX| fit into `distance` (>= 0), rounded down. It is
  // exact: the doubles can only be off by one, which is put right.
  int64_t wholeSteps(int64_t distance) const {
    const int64_t step = std::abs(stepX);
    int64_t steps = static_cast<int64_t>(distance * inverseStepX);
    steps -= steps * step > distance;
    steps += (steps + 1) * step <= distance;
    return steps;
  }
};

// A triangle in window coordinates.
struct TriangleSetup {
  glm::vec3 depth;      // of the corners
  TriangleEdge edge[3]; // edge i is opposite of corner i
  // The pixels whose centers are within the bounds, both included. There may
  // be none: see empty().
  glm::ivec2 min, max;
  int left, right; // the bounds in x before they are clipped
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
    left = min.x;
    right = max.x;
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

  // Finds the pixels that the triangle covers in a row, clipped or not. False
  // if there are none.
  bool findRow(int y, int &first, int &last) const {
    int64_t skipped = 0, end = right - left; // from the left
    for (const TriangleEdge &e : edge) {
      const int64_t inside = e.at({left, y}) - e.least; // if >= 0
      if (e.stepX > 0) {
        if (inside < 0) {
          skipped = std::max(skipped, e.wholeSteps(-inside - 1) + 1);
        }
      } else if (inside < 0) {
        return false;
      } else if (e.stepX < 0) {
        end = std::min(end, e.wholeSteps(inside));
      }
    }
    if (skipped > end) {
      return false;
    }
    first = left + static_cast<int>(skipped);
    last = left + static_cast<int>(end);
    return true;
  }

  // The barycentric coordinates of a pixel's center.
  glm::vec3 weights(const glm::ivec2 &pixel) const {
    return glm::vec3(edge[0].at(pixel), edge[1].at(pixel), edge[2].at(pixel)) /
           static_cast<float>(area);
  }

private:
  static glm::ivec2 subpixels(const glm::vec3 &window) {
    // Rounds, as window coordinates aren't negative. (glm::round() is a call.)
    return glm::ivec2(glm::vec2(window) * float(kSubpixels) + 0.5f);
  }
};

struct FragmentCounts {
  uint32_t drawn = 0, discarded = 0;

  void add(bool wasDrawn) { ++(wasDrawn ? drawn : discarded); }
  void add(const FragmentCounts &o) {
    drawn += o.drawn;
    discarded += o.discarded;
  }
  void addTo(PrimitiveDebugInfo &info) const {
    info.fragmentsDrawn += drawn;
    info.fragmentsDiscarded += discarded;
  }
};

// Shades visible pixels of an IndexedFramebuffer, at most kMaxSpan.
constexpr int kMaxSpan = 64;
inline void drawIndexSpan(const RenderConfig &config, const ShadingSpan &span,
                          FragmentCounts &counts) {
  bool holes[kMaxSpan] = {};
  config.indexShader->shadeSpan(
      span, config.indexedFramebuffer->getPixels(span.start), holes);
  Depthbuffer *depthbuffer =
      config.depthWrite ? config.depthbuffer.get() : nullptr;
  int drawn = 0;
  for (int i = 0; i < span.size; ++i) {
    drawn += !holes[i];
    if (depthbuffer && !holes[i]) {
      depthbuffer->plot(span.windowCoord(i), span.depth(i));
    }
  }
  counts.drawn += drawn;
  counts.discarded += span.size - drawn;
}

// Fills the rows of triangles. It holds the memory for the pixels it works on,
// so use one for as many triangles as possible; but only from one thread.
class TriangleFiller {
public:
  FragmentCounts counts;

  // Draws a row of a triangle, from setup.min.x to setup.max.x. `primitive()`
  // returns the TrianglePrimitive; it is first called when a pixel passes the
  // depth test.
  template <typename Primitive>
  void fillRow(const RenderConfig &config, const TriangleSetup &setup, int y,
               Primitive &&primitive) {
    int rowFirst, rowLast;
    if (!setup.findRow(y, rowFirst, rowLast)) {
      return;
    }
    const int first = std::max(rowFirst, setup.min.x),
              last = std::min(rowLast, setup.max.x);
    if (first > last) {
      return;
    }
    // Everything is interpolated between the ends of the whole row, also if
    // only a part of it is drawn, so that the tiles of a TiledRasterizer add up
    // to the same picture.
    const glm::vec3 weightsFirst = setup.weights({rowFirst, y}),
                    weightsLast = setup.weights({rowLast, y});
    const float depthFirst = glm::dot(weightsFirst, setup.depth),
                depthChange = glm::dot(weightsLast, setup.depth) - depthFirst;
    const float step = rowLast > rowFirst ? 1.f / (rowLast - rowFirst) : 0.f;

    const Depthbuffer *test =
        config.depthTest ? config.depthbuffer.get() : nullptr;
    std::optional<Row> row;
    for (int x = first; x <= last; x += kMaxSpan) {
      const int size = std::min(kMaxSpan, last - x + 1);
      for (int i = 0; i < size; ++i) {
        parameters[i] = (x + i - rowFirst) * step;
        depths[i] = depthFirst + depthChange * parameters[i];
      }
      // Spans of visible pixels: the depth test costs far less than shading.
      const auto visible = [&](int i) {
        return !test || test->isVisible(x + i, y, depths[i]);
      };
      bool corrected = false;
      for (int i = 0; i < size;) {
        if (!visible(i)) {
          ++counts.discarded;
          ++i;
          continue;
        }
        int end = i + 1;
        while (end < size && visible(end)) {
          ++end;
        }
        const glm::ivec2 start(x + i, y);
        if (!config.framebuffer && !config.indexedFramebuffer) {
          drawDepths(config, start, depths + i, end - i);
        } else {
          if (!row) {
            row.emplace(primitive(), weightsFirst, weightsLast,
                        config.perspectiveCorrect);
          }
          if (config.perspectiveCorrect && !corrected) {
            for (int k = i; k < size; ++k) {
              parameters[k] *=
                  row->invWLast /
                  (row->invWFirst +
                   parameters[k] * (row->invWLast - row->invWFirst));
            }
            corrected = true;
          }
          const ShadingSpan span{row->first, row->change, parameters + i,
                                 depths + i, start,       end - i};
          if (config.indexedFramebuffer) {
            drawIndexSpan(config, span, counts);
          } else {
            drawSpan(config, span);
          }
        }
        i = end;
      }
    }
  }

private:
  // The attributes along a row.
  struct Row {
    ShadingGeometry first, change;
    float invWFirst = 1.f, invWLast = 1.f;

    Row(const TrianglePrimitive &t, glm::vec3 weightsFirst,
        glm::vec3 weightsLast, bool perspectiveCorrect) {
      if (perspectiveCorrect) {
        const glm::vec3 invW(t.a.invW, t.b.invW, t.c.invW);
        weightsFirst *= invW;
        weightsLast *= invW;
        invWFirst = weightsFirst.x + weightsFirst.y + weightsFirst.z;
        invWLast = weightsLast.x + weightsLast.y + weightsLast.z;
      }
      first = t.rasterize(weightsFirst);
      change = t.rasterize(weightsLast);
      change.position -= first.position;
      change.normal -= first.normal;
      change.color -= first.color;
      change.texcoord -= first.texcoord;
      for (int i = 0; i < GFX1993_SHADER_VARYING_COUNT; ++i) {
        change.varying[i] -= first.varying[i];
      }
    }
  };

  void drawDepths(const RenderConfig &config, const glm::ivec2 &start,
                  const float *depth, int size) {
    if (!config.depthWrite) {
      counts.discarded += size;
      return;
    }
    for (int i = 0; i < size; ++i) {
      config.depthbuffer->plot(start.x + i, start.y, depth[i]);
    }
    counts.drawn += size;
  }

  void drawSpan(const RenderConfig &config, const ShadingSpan &span) {
    config.fragmentShader->shadeSpan(span, fragments);
    Framebuffer &framebuffer = *config.framebuffer;
    Depthbuffer *depthbuffer =
        config.depthWrite ? config.depthbuffer.get() : nullptr;
    for (int i = 0; i < span.size; ++i) {
      const Fragment &fragment = fragments[i];
      if (fragment.discard) {
        ++counts.discarded;
        continue;
      }
      const glm::ivec2 p = span.windowCoord(i);
      if (depthbuffer) {
        depthbuffer->plot(p, span.depth(i));
      }
      const float alpha = fragment.color.a;
      if (config.alphaBlending && alpha < 1) {
        framebuffer.plot(p, framebuffer.getPixel(p) * (1.f - alpha) +
                                fragment.color * alpha);
      } else {
        framebuffer.plot(p, fragment.color);
      }
      ++counts.drawn;
    }
  }

  float parameters[kMaxSpan], depths[kMaxSpan];
  Fragment fragments[kMaxSpan];
};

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
