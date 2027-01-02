#include <GUnit.h>

#include <cstring>
#include <glm/ext.hpp>
#include <glm/glm.hpp>
#include <new>

#include "Pipeline.h"

namespace gfx1993 {

using glm::ivec2;
using glm::vec2;
using glm::vec3;
using glm::vec4;

// A different value for every varying, however many there are.
static vec4 varyingValue(float base, int i) { return vec4(base, i, 0, 1); }

static void fillVaryings(VertexOut &v, float base) {
  for (int i = 0; i < GFX1993_SHADER_VARYING_COUNT; ++i) {
    v.varying[i] = varyingValue(base, i);
  }
}

GTEST("Pipeline Test"){SHOULD("Rasterize point"){VertexOut vertexOut;
vertexOut.clipPosition = vec4(0, 0, 0, 1);
vertexOut.worldPosition = vec3(0);
vertexOut.worldNormal = vec3(0);
vertexOut.color = vec4(1, 0, 0, 1);
vertexOut.texcoord = vec2(0, 1);

fillVaryings(vertexOut, 1);

PointPrimitive point(vertexOut);

ShadingGeometry sgeo = point.rasterize();

EXPECT(sgeo.position == vertexOut.worldPosition);
EXPECT(sgeo.normal == vertexOut.worldNormal);
EXPECT(sgeo.color == vertexOut.color);
EXPECT(sgeo.texcoord == vertexOut.texcoord);
for (int i = 0; i < GFX1993_SHADER_VARYING_COUNT; ++i) {
  EXPECT(sgeo.varying[i] == vertexOut.varying[i]);
}

// WindowCoord and depth are filled in by the
// rasterizer during perspective division.
} // namespace gfx1993

SHOULD("Rasterize lines") {
  VertexOut a;
  a.clipPosition = vec4(0, 0, 0, 1);
  a.worldPosition = vec3(0);
  a.worldNormal = vec3(0);
  a.color = vec4(1, 0, 0, 1);
  a.texcoord = vec2(0, 1);

  fillVaryings(a, 1);

  VertexOut b;
  b.clipPosition = vec4(2, 0, 0, 1);
  b.worldPosition = vec3(2, 0, 0);
  b.worldNormal = vec3(0);
  b.color = vec4(0, 0, 1, 1);
  b.texcoord = vec2(0, 0);
  fillVaryings(b, 3);

  LinePrimitive line(a, b);

  ShadingGeometry endA = line.rasterize(0);
  EXPECT(endA.position == a.worldPosition);

  ShadingGeometry endB = line.rasterize(1);
  EXPECT(endB.position == b.worldPosition);

  ShadingGeometry middle = line.rasterize(0.5);
  EXPECT(middle.position == vec3(1, 0, 0));
  EXPECT(middle.color == vec4(0.5, 0, 0.5, 1));
  EXPECT(middle.texcoord == vec2(0, 0.5));
  for (int i = 0; i < GFX1993_SHADER_VARYING_COUNT; ++i) {
    EXPECT(middle.varying[i] == varyingValue(2, i)); // between 1 and 3
  }
}

SHOULD("Rasterize triangles") {
  VertexOut a;
  a.clipPosition = vec4(0, 0, 0, 1);
  a.worldPosition = vec3(0);
  a.worldNormal = vec3(0);
  a.color = vec4(1, 0, 0, 1);
  a.texcoord = vec2(0, 1);

  fillVaryings(a, 1);

  VertexOut b;
  b.clipPosition = vec4(0, 0, 0, 1);
  b.worldPosition = vec3(0);
  b.worldNormal = vec3(0);
  b.color = vec4(0, 1, 0, 1);
  b.texcoord = vec2(0, 1);

  fillVaryings(b, 3);

  VertexOut c;
  c.clipPosition = vec4(0, 0, 0, 1);
  c.worldPosition = vec3(0);
  c.worldNormal = vec3(0);
  c.color = vec4(0, 0, 1, 1);
  c.texcoord = vec2(0, 1);

  fillVaryings(c, 5);

  TrianglePrimitive tri(a, b, c);

  ShadingGeometry geoPointA = tri.rasterize(vec3(1, 0, 0));
  EXPECT(geoPointA.position == a.worldPosition);

  ShadingGeometry geoPointB = tri.rasterize(vec3(0, 1, 0));
  EXPECT(geoPointB.position == b.worldPosition);

  ShadingGeometry geoPointC = tri.rasterize(vec3(0, 0, 1));
  EXPECT(geoPointC.position == c.worldPosition);

  ShadingGeometry center = tri.rasterize(vec3(0.5));
  EXPECT(center.position ==
         (a.worldPosition + b.worldPosition + c.worldPosition) / vec3(3.f));
  EXPECT(center.color == vec4(1.f / 3, 1.f / 3, 1.f / 3, 1.f));
  for (int i = 0; i < GFX1993_SHADER_VARYING_COUNT; ++i) {
    EXPECT(center.varying[i] == varyingValue(3, i)); // of 1, 3 and 5
  }
}

SHOULD("Interpolate shading geometries") {
  ShadingGeometry a;
  a.position = vec3(1, 0, 0);
  a.color = vec4(1, 0, 0, 1);
  a.texcoord = vec2(0, 0);
  a.depth = 0.25;

  ShadingGeometry b;
  b.position = vec3(0, 1, 0);
  b.color = vec4(1, 0, 0, 1);
  b.texcoord = vec2(1, 0);
  b.depth = 0.75;

  ShadingGeometry c = interpolate(a, b, 0.5);

  EXPECT(c.position == vec3(0.5, 0.5, 0));
  EXPECT(c.color == vec4(1, 0, 0, 1));
  EXPECT(c.texcoord == vec2(0.5, 0));
  EXPECT(c.depth == 0.5f);
}

SHOULD("Start with zeroed varyings") {
  // On top of memory that is not zero.
  alignas(VertexOut) unsigned char vertexMemory[sizeof(VertexOut)];
  std::memset(vertexMemory, 0xff, sizeof(vertexMemory));
  const VertexOut *vertex = new (vertexMemory) VertexOut;

  alignas(ShadingGeometry) unsigned char sgeoMemory[sizeof(ShadingGeometry)];
  std::memset(sgeoMemory, 0xff, sizeof(sgeoMemory));
  const ShadingGeometry *sgeo = new (sgeoMemory) ShadingGeometry;

  for (int i = 0; i < GFX1993_SHADER_VARYING_COUNT; ++i) {
    EXPECT(vertex->varying[i] == vec4(0));
    EXPECT(sgeo->varying[i] == vec4(0));
  }
}
}
;

} // namespace gfx1993