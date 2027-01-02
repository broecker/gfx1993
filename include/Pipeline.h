#ifndef SRENDER_PIPELINE_H
#define SRENDER_PIPELINE_H

#include "config.h"

#include <glm/glm.hpp>
#include <vector>

namespace gfx1993 {

// Defines the high-level overview of the render pipeline.
// The full pipeline looks like this:
// Vertex -> [Vertex Shader] -> VertexOut -> RenderPrimitive -> ShadingGeometry
// -> [FragmentShader] -> Fragment
struct Vertex;
struct VertexOut;
struct PointPrimitive;
struct LinePrimitive;
struct TrianglePrimitive;
struct ShadingGeometry;
struct Fragment;

// Input of for the Vertex shader. This is a vertex in a geometry with all its
// attributes.
struct Vertex {
  // 3D position in model space.
  glm::vec4 position;
  // Normal vector in model space.
  glm::vec3 normal;
  // RGBA color.
  glm::vec4 color;
  // u/v texture coordinates.
  glm::vec2 texcoord;

  inline Vertex()
      : position(0, 0, 0, 1), normal(0.f), color(1.f), texcoord(0.f) {}

  inline explicit Vertex(const glm::vec4 &pos)
      : position(pos), normal(0.f), color(0, 0, 0, 1), texcoord(0.f) {}

  inline explicit Vertex(const glm::vec4 &pos, const glm::vec4 &col)
      : position(pos), normal(0.f), color(col), texcoord(0.f) {}

  inline Vertex(const glm::vec4 &pos, const glm::vec3 &n, const glm::vec4 &col,
                const glm::vec2 &tc)
      : position(pos), normal(n), color(col), texcoord(tc) {}
};

// The output of a vertex shader -- the transformed vertex.
struct VertexOut {
  // After view and projection transform.
  glm::vec4 clipPosition;

  // For shading; position and normal in world coords.
  glm::vec3 worldPosition;
  glm::vec3 worldNormal;

  // Material info here. Right now we only store the color and texture
  // coordinates.
  glm::vec4 color;
  glm::vec2 texcoord;

  // User/custom-defined varyings that will be interpolated between
  // fragments.
  // Zeroed, because they are interpolated whether or not a shader sets them:
  // leftover memory can hold denormal floats, which are very slow to compute
  // with.
  glm::vec4 varying[GFX1993_SHADER_VARYING_COUNT] = {};

  // 1 / clip-space W. Filled during the perspective divide.
  float invW = 1.f;
};

// Linearly interpolates between two vertexouts.
VertexOut lerp(const VertexOut &a, const VertexOut &b, float d);

struct PointPrimitive {
  VertexOut p;

  inline explicit PointPrimitive(const VertexOut &o) : p(o) {}

  ShadingGeometry rasterize() const;
};

struct LinePrimitive {
  VertexOut a, b;

  inline LinePrimitive(const VertexOut &a_, const VertexOut &b_)
      : a(a_), b(b_){};

  ShadingGeometry rasterize(float d) const;
};

struct TrianglePrimitive {
  VertexOut a, b, c;
  glm::vec3 surfaceNormal;
  uint64_t primitiveId;

  inline TrianglePrimitive(const VertexOut &a_, const VertexOut &b_,
                           const VertexOut &c_, uint64_t primId = 0)
      : a(a_), b(b_), c(c_),
        surfaceNormal(
            glm::normalize(glm::cross(b_.worldPosition - a_.worldPosition,
                                      c_.worldPosition - a_.worldPosition))),
        primitiveId(primId) {}

  ShadingGeometry rasterize(const glm::vec3 &bary) const;

  inline void setColor(const glm::vec4 &color) {
    a.color = color;
    b.color = color;
    c.color = color;
  }
};

// Shading Geometry is the input of a fragment shader.
struct ShadingGeometry {
  // World position and normal
  glm::vec3 position;
  glm::vec3 normal;

  // The normal of the initial geometric surface in world coordinates. This is
  // only filled-in for triangles.
  glm::vec3 surfaceNormal;

  glm::vec4 color;
  glm::vec2 texcoord;

  glm::ivec2 windowCoord;
  float depth;

  glm::vec4 varying[GFX1993_SHADER_VARYING_COUNT] = {};
};

// Three-way LERP along barycentric coordinates.
template <typename glm_vec>
inline glm_vec baryLerp(const glm_vec &a, const glm_vec &b, const glm_vec &c,
                        const glm::vec3 &bary) {
  float bsum = bary.x + bary.y + bary.z;
  return (a * bary.x + b * bary.y + c * bary.z) / bsum;
}

// Inline, because this runs for every visible fragment.
inline ShadingGeometry
TrianglePrimitive::rasterize(const glm::vec3 &bary) const {
  ShadingGeometry sgeo;
  sgeo.position =
      baryLerp(a.worldPosition, b.worldPosition, c.worldPosition, bary);
  sgeo.normal = baryLerp(a.worldNormal, b.worldNormal, c.worldNormal, bary);
  sgeo.color = baryLerp(a.color, b.color, c.color, bary);
  sgeo.texcoord = baryLerp(a.texcoord, b.texcoord, c.texcoord, bary);

  for (int i = 0; i < GFX1993_SHADER_VARYING_COUNT; ++i) {
    sgeo.varying[i] = baryLerp(a.varying[i], b.varying[i], c.varying[i], bary);
  }
  sgeo.surfaceNormal = surfaceNormal;
  return sgeo;
}

// Linearly interpolates between two ShadingGeometries.
ShadingGeometry interpolate(const ShadingGeometry &a, const ShadingGeometry &b,
                            float d);

// Neighboring pixels in one row of a triangle, for a fragment shader to shade
// at once. Everything is interpolated between the two ends of the row, and only
// when it is asked for: what a shader doesn't use costs nothing.
struct ShadingSpan {
  // At the first pixel of the triangle's row, and how much that changes up to
  // the last one. (Not of the span: it can be a part of the row.)
  const ShadingGeometry &first, &change;
  // For each pixel of the span: how far along the row it is, from 0 to 1 and
  // with the perspective taken into account; and its depth.
  const float *parameters, *depths;
  glm::ivec2 start;
  int size;

  // One attribute of pixel i, for example `get(&ShadingGeometry::color, i)`.
  template <typename T> T get(T ShadingGeometry::*attribute, int i) const {
    return first.*attribute + change.*attribute * parameters[i];
  }
  glm::vec3 position(int i) const { return get(&ShadingGeometry::position, i); }
  glm::vec3 normal(int i) const { return get(&ShadingGeometry::normal, i); }
  glm::vec4 color(int i) const { return get(&ShadingGeometry::color, i); }
  glm::vec2 texcoord(int i) const { return get(&ShadingGeometry::texcoord, i); }
  glm::vec4 varying(int index, int i) const {
    return first.varying[index] + change.varying[index] * parameters[i];
  }
  const glm::vec3 &surfaceNormal() const { return first.surfaceNormal; }
  glm::ivec2 windowCoord(int i) const { return {start.x + i, start.y}; }
  float depth(int i) const { return depths[i]; }

  // All of them, as for FragmentShader::shadeSingle().
  ShadingGeometry geometry(int i) const {
    ShadingGeometry g;
    g.position = position(i);
    g.normal = normal(i);
    g.surfaceNormal = surfaceNormal();
    g.color = color(i);
    g.texcoord = texcoord(i);
    g.windowCoord = windowCoord(i);
    g.depth = depth(i);
    for (int v = 0; v < GFX1993_SHADER_VARYING_COUNT; ++v) {
      g.varying[v] = varying(v, i);
    }
    return g;
  }
};

// Final fragment shader output that will be written into a framebuffer.
struct Fragment {
  glm::vec4 color;
  bool discard = false;
};

struct ViewportCoords {
  glm::ivec2 coords;
  float depth;
};

// Lists of stuffs.
typedef std::vector<Vertex> VertexList;
typedef std::vector<unsigned int> IndexList;
typedef std::vector<VertexOut> VertexOutList;

typedef std::vector<PointPrimitive> PointPrimitiveList;
typedef std::vector<LinePrimitive> LinePrimitiveList;
typedef std::vector<TrianglePrimitive> TrianglePrimitiveList;

} // namespace gfx1993
#endif // SRENDER_PIPELINE_H
